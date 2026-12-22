#include "display.h"
#include "beat_line.h"
#include "drivers.h"
#include "fb_blit.h"
#include "gui.h"
#include "hotplug.h"
#include "kms_screen.h"
#include "status.h"
#include "vblank_clock.h"
#include "text_layout.h"
#include "../dsp/audio_thread.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <functional>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#include <dirent.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/futex.h>
#include <linux/i2c-dev.h>
#include <linux/kd.h>
#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <termios.h>
#include <unistd.h>

namespace aloop {

namespace {

constexpr int kScanMs = 3000;
constexpr int kSettledScanMs = 10000;
constexpr int kEagerScans = 20;
constexpr double kScreenLetGoUs = 300000.0;
constexpr double kHdmiRecheckUs = 2e6;
constexpr int kScreenLookVblanks = 2;
constexpr double kFbDrawAheadUs = 2000.0;
constexpr double kPanelLookUs = 50000.0;
constexpr double kPanelBarUs = 125000.0;
constexpr double kPanelWakeSlackUs = 300.0;
constexpr int kStandardI2cHz = 100000;
constexpr double kI2cBitsPerByte = 9.0;
constexpr double kSerialBitsPerByte = 10.0;
constexpr size_t kThreadStack = 256 * 1024;
constexpr int kNice = 10;
constexpr int kOnTimePriority = 5;
constexpr const char* kCrystalfontzVid = "223b";
constexpr const char* kConsoleFramebuffer = "/dev/fb0";
const uint8_t kOledAddrs[] = {0x3C, 0x3D};
const uint8_t kLcdAddrs[] = {0x27, 0x3F};

constexpr uint32_t kStopped = 0;
constexpr uint32_t kRunning = 1;
std::atomic<uint32_t> g_run{kStopped};
DisplayConfig g_cfg;
const AudioThread* g_audio = nullptr;
std::mutex g_mu;
std::set<std::string> g_active;
Hotplug g_hotplug;
std::atomic<uint32_t> g_screenPlugs{0};

double nowUs() {
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1e6 + (double)ts.tv_nsec * 1e-3;
}

void sleepMs(int ms) { usleep((useconds_t)ms * 1000); }

bool running() { return g_run.load(std::memory_order_relaxed) == kRunning; }

static_assert(sizeof(std::atomic<uint32_t>) == sizeof(uint32_t) && std::atomic<uint32_t>::is_always_lock_free,
              "g_run doubles as a futex word");

void sleepUntil(double us) {
    const int64_t ns = (int64_t)(us * 1000.0);
    const timespec until{(time_t)(ns / 1000000000), (long)(ns % 1000000000)};
    syscall(SYS_futex, reinterpret_cast<uint32_t*>(&g_run), FUTEX_WAIT_BITSET_PRIVATE, kRunning, &until, nullptr, FUTEX_BITSET_MATCH_ANY);
}

void wakeRunSleepers() {
    syscall(SYS_futex, reinterpret_cast<uint32_t*>(&g_run), FUTEX_WAKE_PRIVATE, INT32_MAX, nullptr, nullptr, 0);
}

class FdLink : public ByteLink {
public:
    FdLink(int fd, double usPerByte) : m_fd(fd), m_usPerByte(usPerByte) {}
    ~FdLink() override { if (m_fd >= 0) close(m_fd); }
    bool write(const uint8_t* data, size_t n) override {
        while (n) {
            const ssize_t w = ::write(m_fd, data, n);
            if (w <= 0) return false;
            data += w;
            n -= (size_t)w;
        }
        return true;
    }
    int read(uint8_t* data, size_t n, int timeoutMs) override {
        pollfd p{m_fd, POLLIN, 0};
        const int r = poll(&p, 1, timeoutMs);
        if (r < 0) return -1;
        if (r == 0) return 0;
        if (p.revents & (POLLERR | POLLHUP | POLLNVAL)) return -1;
        const ssize_t got = ::read(m_fd, data, n);
        return got < 0 ? -1 : (int)got;
    }
    void sleepUs(int us) override { usleep((useconds_t)us); }
    double usPerByte() const override { return m_usPerByte; }

protected:
    int m_fd;
    double m_usPerByte;
};

speed_t speedOf(int baud) {
    switch (baud) {
        case 9600: return B9600;
        case 38400: return B38400;
        case 57600: return B57600;
        case 115200: return B115200;
        default: return B19200;
    }
}

class SerialLink : public FdLink {
public:
    SerialLink(int fd, int baud) : FdLink(fd, kSerialBitsPerByte * 1e6 / baud) {}
    bool setBaud(int baud) override {
        termios tio{};
        if (tcgetattr(m_fd, &tio) != 0) return false;
        cfsetispeed(&tio, speedOf(baud));
        cfsetospeed(&tio, speedOf(baud));
        if (tcsetattr(m_fd, TCSADRAIN, &tio) != 0) return false;
        m_usPerByte = kSerialBitsPerByte * 1e6 / baud;
        return true;
    }
};

int openI2c(const std::string& bus, uint8_t addr) {
    const int fd = open(bus.c_str(), O_RDWR | O_CLOEXEC);
    if (fd < 0) return -1;
    if (ioctl(fd, I2C_SLAVE, addr) < 0) { close(fd); return -1; }
    return fd;
}

bool probeI2c(const std::string& bus, uint8_t addr) {
    const int fd = openI2c(bus, addr);
    if (fd < 0) return false;
    uint8_t b;
    const bool ok = ::read(fd, &b, 1) == 1;
    close(fd);
    return ok;
}

double i2cUsPerByte(const std::string& bus) {
    const size_t slash = bus.rfind('/');
    const std::string node = "/sys/class/i2c-adapter/" + bus.substr(slash == std::string::npos ? 0 : slash + 1) + "/of_node/clock-frequency";
    int hz = kStandardI2cHz;
    if (FILE* f = fopen(node.c_str(), "rb")) {
        uint8_t be[4];
        if (fread(be, 1, 4, f) == 4) hz = (be[0] << 24) | (be[1] << 16) | (be[2] << 8) | be[3];
        fclose(f);
    }
    return kI2cBitsPerByte * 1e6 / (double)(hz > 0 ? hz : kStandardI2cHz);
}

int openSerial(const std::string& path, speed_t baud) {
    const int fd = open(path.c_str(), O_RDWR | O_NOCTTY | O_CLOEXEC);
    if (fd < 0) return -1;
    termios tio{};
    if (tcgetattr(fd, &tio) != 0) { close(fd); return -1; }
    cfmakeraw(&tio);
    tio.c_cflag |= CLOCAL | CREAD;
    tio.c_cflag &= ~CRTSCTS;
    tio.c_cc[VMIN] = 0;
    tio.c_cc[VTIME] = 0;
    cfsetispeed(&tio, baud);
    cfsetospeed(&tio, baud);
    if (tcsetattr(fd, TCSANOW, &tio) != 0) { close(fd); return -1; }
    tcflush(fd, TCIOFLUSH);
    return fd;
}

std::string readSmall(const std::string& path) {
    FILE* f = fopen(path.c_str(), "r");
    if (!f) return "";
    char buf[64] = {};
    const size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    std::string s(buf, n);
    while (!s.empty() && (s.back() == '\n' || s.back() == ' ')) s.pop_back();
    return s;
}

std::string usbVendorOfTty(const std::string& name) {
    std::string dir = "/sys/class/tty/" + name + "/device";
    for (int up = 0; up < 4; up++) {
        const std::string vid = readSmall(dir + "/idVendor");
        if (!vid.empty()) return vid;
        dir += "/..";
    }
    return "";
}

std::vector<std::string> drmConnectorStatusFiles() {
    std::vector<std::string> files;
    DIR* d = opendir("/sys/class/drm");
    if (!d) return files;
    while (dirent* e = readdir(d)) {
        if (!strchr(e->d_name, '-')) continue;
        files.push_back(std::string("/sys/class/drm/") + e->d_name + "/status");
    }
    closedir(d);
    return files;
}

bool hdmiConnectedAmong(const std::vector<std::string>& statusFiles) {
    bool sawConnector = false, connected = false;
    for (const std::string& file : statusFiles) {
        const std::string status = readSmall(file);
        if (status.empty()) continue;
        sawConnector = true;
        if (status == "connected") connected = true;
    }
    return !sawConnector || connected;
}

bool hdmiConnected() { return hdmiConnectedAmong(drmConnectorStatusFiles()); }

class HdmiStillConnected {
public:
    HdmiStillConnected() : m_files(drmConnectorStatusFiles()), m_plugs(g_screenPlugs.load()), m_checkedUs(nowUs()) {}
    bool operator()() {
        if (g_screenPlugs.load(std::memory_order_relaxed) != m_plugs) return false;
        const double now = nowUs();
        if (now - m_checkedUs < kHdmiRecheckUs) return true;
        m_checkedUs = now;
        return hdmiConnectedAmong(m_files);
    }

private:
    std::vector<std::string> m_files;
    uint32_t m_plugs;
    double m_checkedUs;
};

bool claim(const std::string& key) {
    std::lock_guard<std::mutex> lock(g_mu);
    return g_active.insert(key).second;
}

bool claimed(const std::string& key) {
    std::lock_guard<std::mutex> lock(g_mu);
    return g_active.count(key) != 0;
}

void release(const std::string& key) {
    std::lock_guard<std::mutex> lock(g_mu);
    g_active.erase(key);
}

void keepThisThreadOnTime() {
    sched_param param{};
    param.sched_priority = kOnTimePriority;
    if (sched_setscheduler(0, SCHED_FIFO | SCHED_RESET_ON_FORK, &param) != 0)
        setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), 0);
}

struct Look {
    AudioThread::Telemetry t;
    BeatLine line;
    DisplayStatus status;
    int sampleRate = 48000;

    DisplayStatus heardAt(double us) const {
        DisplayStatus s = status;
        placeOnBeatLine(s, t, line, sampleRate, us);
        return s;
    }
};

class Watcher {
public:
    Look look(double now) {
        Look l;
        if (g_audio) {
            l.t = g_audio->snapshotTelemetryWithoutBeatMark();
            if (l.t.recordedBeats < 1.0f && l.t.linkPeers > 0) l.t = g_audio->snapshotTelemetry();
        }
        const int sr = activeSampleRate();
        if (sr > 0) l.sampleRate = sr;
        l.line = beatLineOf(l.t, l.sampleRate, now);
        l.status = m_tracker.update(l.t, l.sampleRate, (int64_t)(now * 1e-3));
        return l;
    }

private:
    StatusTracker m_tracker;
};

template <typename Screen, typename Attached>
void runScreen(Screen& screen, Attached attached) {
    Watcher watcher;
    GuiPainter painter;
    Canvas canvas(kGuiWidth, kGuiHeight);
    VblankClock& clock = screen.clock();
    bool painted = false;
    double target = clock.atOrAfter(nowUs() + screen.leadUs());
    while (running() && attached()) {
        const double now = nowUs();
        const double period = clock.period();
        if (now > target - screen.leadUs() * 0.5) target = clock.atOrAfter(now + screen.leadUs());
        const Look l = watcher.look(now);
        const double heardWhileShown = target + screen.lightAfterVblankUs() + g_cfg.screenLagMs * 1e3 + period * 0.5;
        if (painter.paint(l.heardAt(heardWhileShown), canvas) && !screen.present(canvas, target)) return;
        if (!painted) {
            painted = true;
            keepThisThreadOnTime();
        }
        const double untilEdge = l.line.nextEdgeAfter(heardWhileShown + kEdgeRoundingUs) - heardWhileShown;
        const double edgeVblanks = untilEdge < period * kScreenLookVblanks ? std::max(1.0, std::ceil(untilEdge / period)) : (double)kScreenLookVblanks;
        target = clock.atOrAfter(target + (edgeVblanks - 0.5) * period);
        sleepUntil(target - screen.leadUs());
    }
}

struct Panel {
    std::function<double(const DisplayStatus&)> beatUs;
    std::function<double(const DisplayStatus&)> allUs;
    std::function<bool(const DisplayStatus&)> show;
};

void runPanel(const Panel& panel) {
    Watcher watcher;
    double wireFreeUs = 0.0, edgeUs = BeatLine::kNever, barUs = 0.0, lookUs = 0.0;
    float bar = 0.0f;
    bool shownOnce = false;
    while (running()) {
        const double now = nowUs();
        const Look l = watcher.look(now);
        const auto edgeLead = [&](double edge) { return panel.beatUs(l.heardAt(edge)); };
        double edge = l.line.nextEdgeAfter(std::max(now, edgeUs < now + kPanelLookUs ? edgeUs - 1.0 : now));
        const bool onEdge = edge < BeatLine::kNever && now + kPanelWakeSlackUs >= edge - edgeLead(edge);
        DisplayStatus s = l.heardAt(onEdge ? edge : now);
        if (onEdge || now - barUs >= kPanelBarUs) {
            barUs = now;
            bar = s.phrase01;
        }
        s.phrase01 = bar;
        const double cost = panel.allUs(s);
        const bool clearOfEdge = onEdge || edge >= BeatLine::kNever || std::max(now, wireFreeUs) + cost < edge - edgeLead(edge);
        if (cost > 0.0 && (clearOfEdge || !shownOnce)) {
            if (!panel.show(s)) return;
            wireFreeUs = std::max(now, wireFreeUs) + cost;
        }
        if (!shownOnce) {
            shownOnce = true;
            keepThisThreadOnTime();
        }
        if (onEdge) edge = l.line.nextEdgeAfter(edge + kEdgeRoundingUs);
        edgeUs = edge;
        lookUs = std::max(now + kPanelLookUs, wireFreeUs);
        const double sendEdgeUs = edge < BeatLine::kNever ? edge - edgeLead(edge) : BeatLine::kNever;
        sleepUntil(std::min(lookUs, sendEdgeUs));
    }
}

void runTextPanel(TextDisplay& d) {
    const auto rows = [&](const DisplayStatus& s) { return layoutText(s, d.cols(), d.rows()); };
    runPanel({[&](const DisplayStatus& s) { return d.pendingUs(rows(s), 1); },
              [&](const DisplayStatus& s) { return d.pendingUs(rows(s)); },
              [&](const DisplayStatus& s) { return d.show(rows(s)); }});
}

void lcdSink(uint8_t addr) {
    const int fd = openI2c(g_cfg.i2cBus, addr);
    if (fd < 0) return;
    FdLink link(fd, i2cUsPerByte(g_cfg.i2cBus));
    Hd44780Pcf8574 lcd(link, g_cfg.lcdCols, g_cfg.lcdRows);
    if (!lcd.begin()) return;
    fprintf(stderr, "[display] HD44780 %dx%d on %s 0x%02x\n", g_cfg.lcdCols, g_cfg.lcdRows, g_cfg.i2cBus.c_str(), addr);
    runTextPanel(lcd);
}

void oledSink(uint8_t addr) {
    const int fd = openI2c(g_cfg.i2cBus, addr);
    if (fd < 0) return;
    FdLink link(fd, i2cUsPerByte(g_cfg.i2cBus));
    MonoOled oled(link, g_cfg.sh1106, g_cfg.oledHeight);
    if (!oled.begin()) return;
    fprintf(stderr, "[display] %s 128x%d on %s 0x%02x\n", g_cfg.sh1106 ? "SH1106" : "SSD1306", g_cfg.oledHeight, g_cfg.i2cBus.c_str(), addr);
    constexpr int kPagesWithTheBeat = 2;
    Canvas canvas(oled.width(), oled.height());
    const auto drawn = [&](const DisplayStatus& s) -> const Canvas& {
        drawCompact(s, canvas);
        return canvas;
    };
    runPanel({[&](const DisplayStatus& s) { return oled.pendingUs(drawn(s), kPagesWithTheBeat); },
              [&](const DisplayStatus& s) { return oled.pendingUs(drawn(s)); },
              [&](const DisplayStatus& s) { return oled.show(drawn(s)); }});
}

void crystalfontzSink(const std::string& path) {
    for (int baud : {115200, 19200}) {
        const int fd = openSerial(path, speedOf(baud));
        if (fd < 0) return;
        SerialLink link(fd, baud);
        Crystalfontz cfa(link);
        if (!cfa.begin()) continue;
        fprintf(stderr, "[display] Crystalfontz %dx%d on %s at %d baud\n", cfa.cols(), cfa.rows(), path.c_str(), baud);
        runTextPanel(cfa);
        return;
    }
    fprintf(stderr, "[display] Crystalfontz on %s did not answer\n", path.c_str());
}

void matrixOrbitalSink(const std::string& path) {
    const int fd = openSerial(path, speedOf(MatrixOrbital::kFactoryBaud));
    if (fd < 0) return;
    SerialLink link(fd, MatrixOrbital::kFactoryBaud);
    MatrixOrbital mo(link, g_cfg.lcdCols, g_cfg.lcdRows);
    const int baud = g_cfg.matrixOrbitalBaud > 0 ? mo.raiseBaud(g_cfg.matrixOrbitalBaud) : MatrixOrbital::kFactoryBaud;
    if (!mo.begin()) return;
    fprintf(stderr, "[display] Matrix Orbital %dx%d on %s at %d baud\n", g_cfg.lcdCols, g_cfg.lcdRows, path.c_str(), baud);
    runTextPanel(mo);
}

class Framebuffer {
public:
    ~Framebuffer() {
        if (m_map && m_map != MAP_FAILED) munmap(m_map, m_size);
        if (m_fd >= 0) close(m_fd);
        if (m_tty >= 0) { ioctl(m_tty, KDSETMODE, KD_TEXT); close(m_tty); }
    }

    bool open(const std::string& path) {
        m_fd = ::open(path.c_str(), O_RDWR | O_CLOEXEC);
        if (m_fd < 0) return false;
        fb_var_screeninfo var{};
        fb_fix_screeninfo fix{};
        if (ioctl(m_fd, FBIOGET_VSCREENINFO, &var) < 0 || ioctl(m_fd, FBIOGET_FSCREENINFO, &fix) < 0) return false;
        if (var.bits_per_pixel != 16 && var.bits_per_pixel != 32) return false;
        m_bytes = (int)var.bits_per_pixel / 8;
        m_stride = fix.line_length;
        m_w = (int)var.xres;
        m_h = (int)var.yres;
        m_size = (size_t)fix.line_length * var.yres_virtual;
        m_map = mmap(nullptr, m_size, PROT_READ | PROT_WRITE, MAP_SHARED, m_fd, 0);
        if (m_map == MAP_FAILED) return false;
        m_base = (uint8_t*)m_map + (size_t)var.yoffset * m_stride + (size_t)var.xoffset * (size_t)m_bytes;
        const int sx = m_w / kGuiWidth, sy = m_h / kGuiHeight;
        m_scale = sx < sy ? sx : sy;
        if (m_scale < 1) return false;
        m_ox = (m_w - kGuiWidth * m_scale) / 2;
        m_oy = (m_h - kGuiHeight * m_scale) / 2;
        for (int i = 0; i < kColorCount; i++) {
            const uint32_t rgb = kPaletteRgb[i];
            m_px[i] = channel((rgb >> 16) & 0xFF, var.red) | channel((rgb >> 8) & 0xFF, var.green) | channel(rgb & 0xFF, var.blue);
        }
        m_tty = ::open("/dev/tty0", O_RDWR | O_CLOEXEC);
        if (m_tty >= 0) ioctl(m_tty, KDSETMODE, KD_GRAPHICS);
        ioctl(m_fd, FBIOBLANK, FB_BLANK_UNBLANK);
        for (int y = 0; y < m_h; y++) memset(m_base + (size_t)y * m_stride, 0, (size_t)m_w * (size_t)m_bytes);
        uint8_t* origin = m_base + (size_t)m_oy * m_stride + (size_t)m_ox * (size_t)m_bytes;
        m_blit.configure(origin, m_stride, m_bytes, m_scale, kGuiWidth, kGuiHeight, m_px);
        m_clock.start(VblankClock::kFallbackPeriodUs, nowUs());
        return true;
    }

    bool present(const Canvas& c, double) {
        m_blit.show(c);
        return true;
    }

    VblankClock& clock() { return m_clock; }
    double leadUs() const { return kFbDrawAheadUs; }
    double lightAfterVblankUs() const { return m_clock.period() * 0.5 - kFbDrawAheadUs; }

    int width() const { return m_w; }
    int height() const { return m_h; }
    int scale() const { return m_scale; }

private:
    static uint32_t channel(uint32_t v8, const fb_bitfield& f) {
        if (f.length == 0) return 0;
        return (f.length >= 8 ? v8 << (f.length - 8) : v8 >> (8 - f.length)) << f.offset;
    }
    int m_fd = -1, m_tty = -1;
    void* m_map = nullptr;
    size_t m_size = 0;
    uint8_t* m_base = nullptr;
    size_t m_stride = 0;
    int m_bytes = 4, m_w = 0, m_h = 0, m_scale = 1, m_ox = 0, m_oy = 0;
    uint32_t m_px[kColorCount] = {};
    ScaledBlit m_blit;
    VblankClock m_clock;
};

void framebufferSink(const std::string& path) {
    const HdmiStillConnected attached;
    if (path == kConsoleFramebuffer) {
        KmsScreen kms;
        if (kms.open(nowUs())) {
            fprintf(stderr, "[display] GUI on %s\n", kms.describe().c_str());
            runScreen(kms, attached);
            if (running()) fprintf(stderr, "[display] GUI on HDMI stopped: the connector changed or a page flip failed\n");
            return;
        }
    }
    Framebuffer fb;
    if (!fb.open(path)) return;
    fprintf(stderr, "[display] GUI on %s %dx%d (x%d, no vblank)\n", path.c_str(), fb.width(), fb.height(), fb.scale());
    runScreen(fb, attached);
    if (running()) fprintf(stderr, "[display] GUI on %s stopped: HDMI disconnected\n", path.c_str());
}

struct Job {
    std::string key;
    void (*fn)(const std::string&);
    std::string arg;
};

void lowerThisThread() {
    setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), kNice);
    if (g_cfg.core >= 0) {
        cpu_set_t set;
        CPU_ZERO(&set);
        CPU_SET(g_cfg.core, &set);
        pthread_setaffinity_np(pthread_self(), sizeof set, &set);
    }
}

void* jobMain(void* p) {
    std::unique_ptr<Job> job(static_cast<Job*>(p));
    pthread_setname_np(pthread_self(), "aloop-display");
    lowerThisThread();
    job->fn(job->arg);
    release(job->key);
    return nullptr;
}

void spawn(const std::string& key, void (*fn)(const std::string&), const std::string& arg) {
    if (!claim(key)) return;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, kThreadStack);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_t th;
    Job* job = new Job{key, fn, arg};
    if (pthread_create(&th, &attr, jobMain, job) != 0) {
        delete job;
        release(key);
    }
    pthread_attr_destroy(&attr);
}

bool screenDevicePresent() {
    if (access(g_cfg.framebuffer.c_str(), W_OK) == 0) return true;
    return g_cfg.framebuffer == kConsoleFramebuffer && access("/dev/dri", X_OK) == 0;
}

void scanOnce() {
    const std::string fbKey = "fb:" + g_cfg.framebuffer;
    if (!g_cfg.framebuffer.empty() && g_cfg.framebuffer != "off" && !claimed(fbKey) && screenDevicePresent() && hdmiConnected())
        spawn(fbKey, framebufferSink, g_cfg.framebuffer);
    if (access(g_cfg.i2cBus.c_str(), R_OK | W_OK) == 0) {
        for (uint8_t a : kOledAddrs) {
            const std::string key = "i2c:" + std::to_string(a);
            if (!claimed(key) && probeI2c(g_cfg.i2cBus, a)) spawn(key, [](const std::string& s) { oledSink((uint8_t)std::stoi(s)); }, std::to_string(a));
        }
        for (uint8_t a : kLcdAddrs) {
            const std::string key = "i2c:" + std::to_string(a);
            if (!claimed(key) && probeI2c(g_cfg.i2cBus, a)) spawn(key, [](const std::string& s) { lcdSink((uint8_t)std::stoi(s)); }, std::to_string(a));
        }
    }
    if (DIR* d = opendir("/sys/class/tty")) {
        while (dirent* e = readdir(d)) {
            if (strncmp(e->d_name, "ttyACM", 6) != 0 && strncmp(e->d_name, "ttyUSB", 6) != 0) continue;
            const std::string dev = std::string("/dev/") + e->d_name;
            if (dev == g_cfg.matrixOrbital) continue;
            if (usbVendorOfTty(e->d_name) == kCrystalfontzVid) spawn("tty:" + dev, crystalfontzSink, dev);
        }
        closedir(d);
    }
    if (!g_cfg.matrixOrbital.empty() && access(g_cfg.matrixOrbital.c_str(), R_OK | W_OK) == 0)
        spawn("tty:" + g_cfg.matrixOrbital, matrixOrbitalSink, g_cfg.matrixOrbital);
}

void scanLoop(const std::string&) {
    for (int scans = 0; running(); scans++) {
        scanOnce();
        const Hotplug::Woken woken = g_hotplug.wait(scans < kEagerScans ? kScanMs : kSettledScanMs);
        if (woken == Hotplug::Woken::Screen) {
            g_screenPlugs.fetch_add(1);
            sleepUntil(nowUs() + kScreenLetGoUs);
        }
    }
}

bool parseSize(const char* s, int& cols, int& rows) {
    int c = 0, r = 0;
    if (sscanf(s, "%dx%d", &c, &r) != 2 || c < 8 || c > 40 || r < 1 || r > 4 || c * r > 80) return false;
    cols = c;
    rows = r;
    return true;
}

}

bool parseDisplayConfigLine(const char* line, DisplayConfig& cfg) {
    char s[200];
    int v;
    double lag;
    if (sscanf(line, " display = %199s", s) == 1) { cfg.enabled = strcmp(s, "off") != 0 && strcmp(s, "0") != 0; return true; }
    if (sscanf(line, " display_i2c_bus = %199s", s) == 1) { cfg.i2cBus = s; return true; }
    if (sscanf(line, " display_fb = %199s", s) == 1) { cfg.framebuffer = s; return true; }
    if (sscanf(line, " lcd_size = %199s", s) == 1) { parseSize(s, cfg.lcdCols, cfg.lcdRows); return true; }
    if (sscanf(line, " oled = %199s", s) == 1) { cfg.sh1106 = strcmp(s, "sh1106") == 0; return true; }
    if (sscanf(line, " oled_height = %d", &v) == 1) { cfg.oledHeight = v == 32 ? 32 : 64; return true; }
    if (sscanf(line, " matrix_orbital = %199s", s) == 1) { cfg.matrixOrbital = s; return true; }
    if (sscanf(line, " matrix_orbital_baud = %d", &v) == 1) { cfg.matrixOrbitalBaud = v; return true; }
    if (sscanf(line, " display_lag_ms = %lf", &lag) == 1) { cfg.screenLagMs = lag; return true; }
    return false;
}

void Displays::start(const DisplayConfig& cfg, const AudioThread* audio) {
    if (!cfg.enabled || g_run.exchange(kRunning) == kRunning) return;
    g_cfg = cfg;
    g_audio = audio;
    g_hotplug.rearm();
    spawn("scan", scanLoop, "");
}

void Displays::stop() {
    if (g_run.exchange(kStopped) == kStopped) return;
    wakeRunSleepers();
    g_hotplug.stop();
    for (int i = 0; i < 50; i++) {
        {
            std::lock_guard<std::mutex> lock(g_mu);
            if (g_active.empty()) return;
        }
        sleepMs(100);
    }
}

}
