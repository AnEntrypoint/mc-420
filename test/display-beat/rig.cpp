#include "display/canvas.h"
#include "display/display.h"
#include "dsp/audio_thread.h"
#if __has_include("dsp/shown_state.h")
#include "dsp/shown_state.h"
#define RIG_SIGNALS_CHANGES 1
#endif

#include <drm/drm.h>
#include <drm/drm_mode.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <dirent.h>
#include <fcntl.h>
#include <linux/i2c-dev.h>
#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

namespace {

constexpr double kBpm = 127.3;
constexpr double kBeatUs = 60e6 / kBpm;
constexpr int kBeats = 8;
constexpr double kBlockUs = 64.0 * 1e6 / 48000.0;
constexpr double kOutputLatencyUs = 6000.0;
constexpr double kPressEveryUs = 3710000.0;
constexpr double kRecordingUs = 900000.0;
constexpr int kRecordingLooper = 6;
constexpr double kSettleUs = 6e6;

double nowUs() {
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1e6 + (double)ts.tv_nsec * 1e-3;
}

void sleepUntil(double us) {
    timespec ts{(time_t)(us / 1e6), (long)(std::fmod(us, 1e6) * 1000.0)};
    clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, nullptr);
}

struct Seen {
    std::mutex mu;
    std::vector<std::pair<double, int>> beats;
    std::vector<double> recordings;
    int beat = 0;
    bool recording = false;
    void show(double us, int nowBeat, bool nowRecording) {
        std::lock_guard<std::mutex> lock(mu);
        if (nowBeat > 0 && nowBeat != beat) beats.push_back({us, beat = nowBeat});
        if (nowRecording && !recording) recordings.push_back(us);
        recording = nowRecording;
    }
} g_seen;

std::atomic<bool> g_run{true};

enum class Scene { Playing, Stopped, Idle };
Scene g_scene = Scene::Playing;

int beatIn(const std::string& row) {
    return row.size() > 8 && row[7] == '/' && row[8] == '8' && row[6] >= '1' && row[6] <= '8' ? row[6] - '0' : 0;
}

void showText(double us, const std::string& row) { g_seen.show(us, beatIn(row), row.compare(0, 3, "REC") == 0); }

struct I2cPart {
    int address = 0;
    std::function<void(double, const uint8_t*, size_t)> written;
} g_part;
std::atomic<int> g_i2cAddress[1024];

class Hd44780Glass {
public:
    void written(double, const uint8_t* data, size_t n) {
        const double end = nowUs();
        for (size_t i = 0; i < n; i++) {
            if (!(data[i] & 0x04)) continue;
            m_byte = (uint8_t)((m_byte << 4) | (data[i] >> 4));
            if (n < 4 && !m_fourBit) { m_fourBit = (data[i] >> 4) == 0x2; m_half = false; continue; }
            m_half = !m_half;
            if (m_half) continue;
            if (data[i] & 0x01) put(m_byte, end - (double)(n - 1 - i) * 90.0);
            else command(m_byte);
        }
    }

private:
    void command(uint8_t c) {
        if (c & 0x80) { m_at = c & 0x7F; m_glyphs = false; }
        else if (c & 0x40) m_glyphs = true;
        else if (c == 0x01) { m_row.assign(40, ' '); m_at = 0; }
    }
    void put(uint8_t c, double us) {
        if (m_glyphs) return;
        if (m_at < 40) m_row[(size_t)m_at] = (char)c;
        m_at++;
        showText(us, m_row);
    }
    std::string m_row = std::string(40, ' ');
    uint8_t m_byte = 0;
    int m_at = 0;
    bool m_fourBit = false, m_half = false, m_glyphs = false;
};

class OledGlass {
public:
    OledGlass() {
        for (int k = 1; k <= kBeats; k++) {
            aloop::Canvas c(128, 64);
            const std::string text = std::to_string(k) + "/8";
            c.text(110, 8, text.c_str(), aloop::smallFont(), 1, aloop::kWhite);
            for (int x = 110; x < 128; x++)
                for (int b = 0; b < 8; b++)
                    if (c.at(x, 8 + b) != aloop::kBlack) m_wanted[k][x - 110] |= (uint8_t)(1u << b);
        }
    }
    void written(double, const uint8_t* data, size_t n) {
        const double end = nowUs();
        if (data[0] == 0x00 && n == 4 && (data[1] & 0xF8) == 0xB0) {
            m_page = data[1] & 7;
            m_col = (data[2] & 0x0F) | ((data[3] & 0x0F) << 4);
        } else if (data[0] == 0x40) {
            for (size_t i = 1; i < n && m_col < 128; i++) m_ram[m_page][m_col++] = data[i];
            for (int k = 1; k <= kBeats; k++)
                if (std::memcmp(&m_ram[1][110], m_wanted[k], 18) == 0) g_seen.show(end, k, false);
        }
    }

private:
    uint8_t m_ram[8][128] = {};
    uint8_t m_wanted[kBeats + 1][18] = {};
    int m_page = 0, m_col = 0;
};

class SerialGlass {
public:
    explicit SerialGlass(int baud) : m_baud(baud) {
        m_master = posix_openpt(O_RDWR | O_NOCTTY);
        if (m_master < 0 || grantpt(m_master) != 0 || unlockpt(m_master) != 0) { perror("pty"); std::exit(2); }
        path = ptsname(m_master);
        m_keptOpen = open(path.c_str(), O_RDWR | O_NOCTTY);
        termios raw{};
        tcgetattr(m_keptOpen, &raw);
        cfmakeraw(&raw);
        tcsetattr(m_keptOpen, TCSANOW, &raw);
    }
    std::string path;

    void run() {
        while (g_run) {
            pollfd p{m_master, POLLIN, 0};
            if (poll(&p, 1, 100) <= 0) continue;
            uint8_t in[512];
            const ssize_t n = read(m_master, in, sizeof in);
            const double arrived = nowUs();
            for (ssize_t i = 0; i < n; i++) {
                if (hostBaud() != m_baud) continue;
                m_wireFree = std::max(arrived, m_wireFree) + 1e7 / m_baud;
                take(in[i], m_wireFree);
            }
        }
    }

    virtual ~SerialGlass() = default;

protected:
    virtual void take(uint8_t byte, double us) = 0;
    void answer(const std::vector<uint8_t>& bytes) {
        sleepUntil(m_wireFree + (double)bytes.size() * 1e7 / m_baud);
        if (write(m_master, bytes.data(), bytes.size()) < 0) perror("answer");
    }
    int m_baud;

private:
    int hostBaud() const {
        termios tio{};
        tcgetattr(m_master, &tio);
        switch (cfgetospeed(&tio)) {
            case B9600: return 9600;
            case B19200: return 19200;
            case B38400: return 38400;
            case B57600: return 57600;
            case B115200: return 115200;
            default: return 0;
        }
    }
    int m_master = -1, m_keptOpen = -1;
    double m_wireFree = 0.0;
};

class MatrixGlass : public SerialGlass {
public:
    MatrixGlass() : SerialGlass(19200) {}

private:
    void take(uint8_t b, double us) override {
        if (!m_command.empty()) {
            m_command.push_back(b);
            const uint8_t c = m_command[1];
            const size_t arguments = c == 0x42 || c == 0x39 ? 1 : c == 0x47 ? 2 : c == 0x4E ? 9 : 0;
            if (m_command.size() < 2 + arguments) return;
            if (c == 0x47) { m_col = m_command[2] - 1; m_line = m_command[3] - 1; }
            if (c == 0x58) { m_row.assign(20, ' '); m_col = m_line = 0; }
            if (c == 0x37) answer({0x08});
            if (c == 0x39) m_baud = m_command[2] == 0x08 ? 115200 : m_baud;
            m_command.clear();
            return;
        }
        if (b == 0xFE) { m_command.push_back(b); return; }
        if (m_line == 0 && m_col < 20) m_row[(size_t)m_col] = (char)b;
        m_col++;
        showText(us, m_row);
    }
    std::string m_row = std::string(20, ' ');
    std::vector<uint8_t> m_command;
    int m_col = 0, m_line = 0;
};

uint16_t crcX25(const uint8_t* data, size_t n) {
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < n; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++) crc = (crc & 1) ? (uint16_t)((crc >> 1) ^ 0x8408) : (uint16_t)(crc >> 1);
    }
    return (uint16_t)~crc;
}

class CrystalfontzGlass : public SerialGlass {
public:
    CrystalfontzGlass() : SerialGlass(115200) {}

private:
    void take(uint8_t b, double us) override {
        m_packet.push_back(b);
        if (m_packet.size() < 2 || m_packet.size() < (size_t)m_packet[1] + 4) return;
        const std::vector<uint8_t> p = std::move(m_packet);
        m_packet.clear();
        if (p[0] == 0x1F) {
            if (p[3] == 0)
                for (size_t i = 0; i + 2 < p[1] && p[2] + i < m_row.size(); i++) m_row[p[2] + i] = (char)p[4 + i];
            showText(us, m_row);
        }
        std::vector<uint8_t> reply = {(uint8_t)(0x40 | p[0]), 0};
        const std::string version = "CFA633:h1.4,k1.9";
        if (p[0] == 0x01) reply.insert(reply.end(), version.begin(), version.end());
        if (p[0] == 0x00) reply.insert(reply.end(), p.begin() + 2, p.begin() + 2 + p[1]);
        reply[1] = (uint8_t)(reply.size() - 2);
        const uint16_t crc = crcX25(reply.data(), reply.size());
        reply.push_back((uint8_t)crc);
        reply.push_back((uint8_t)(crc >> 8));
        answer(reply);
    }
    std::vector<uint8_t> m_packet;
    std::string m_row = std::string(16, ' ');
};

class Scanout {
public:
    void run() {
        sleepUntil(nowUs() + 4e6);
        for (int card = 0; card < 8 && m_fd < 0; card++) {
            m_fd = open(("/dev/dri/card" + std::to_string(card)).c_str(), O_RDWR | O_CLOEXEC);
            if (m_fd >= 0) ioctl(m_fd, DRM_IOCTL_DROP_MASTER, 0);
        }
        if (m_fd < 0) { perror("no DRM card"); std::exit(2); }
        while (g_run) {
            drm_wait_vblank wait{};
            wait.request.type = _DRM_VBLANK_RELATIVE;
            wait.request.sequence = 1;
            if (ioctl(m_fd, DRM_IOCTL_WAIT_VBLANK, &wait) != 0) { usleep(1000); continue; }
            look((double)wait.reply.tval_sec * 1e6 + (double)wait.reply.tval_usec);
        }
    }

private:
    struct Fb { const uint8_t* pixels = nullptr; int w = 0, h = 0, pitch = 0, bytes = 0; };

    void look(double vblankUs) {
        uint32_t crtcs[8] = {};
        drm_mode_card_res res{};
        res.crtc_id_ptr = (uint64_t)(uintptr_t)crtcs;
        res.count_crtcs = 8;
        if (ioctl(m_fd, DRM_IOCTL_MODE_GETRESOURCES, &res) != 0) return;
        drm_mode_crtc crtc{};
        crtc.crtc_id = crtcs[0];
        if (ioctl(m_fd, DRM_IOCTL_MODE_GETCRTC, &crtc) != 0 || !crtc.fb_id) return;
        if (!m_fbs.count(crtc.fb_id)) m_fbs[crtc.fb_id] = map(crtc.fb_id, crtc.mode);
        const Fb& fb = m_fbs[crtc.fb_id];
        if (!fb.pixels) return;
        const double period = (double)crtc.mode.htotal * crtc.mode.vtotal * 1000.0 / crtc.mode.clock;
        const int scale = std::min(fb.w / 320, fb.h / 180), left = (fb.w - 320 * scale) / 2, top = (fb.h - 180 * scale) / 2;
        const auto rgb = [&](int x, int y) {
            const uint8_t* p = fb.pixels + (top + y * scale + scale / 2) * fb.pitch + (left + x * scale + scale / 2) * fb.bytes;
            if (fb.bytes == 2) {
                const int v = p[0] | (p[1] << 8);
                return std::array<int, 3>{(v >> 11) << 3, ((v >> 5) & 63) << 2, (v & 31) << 3};
            }
            return std::array<int, 3>{p[2], p[1], p[0]};
        };
        int beat = 0;
        for (int i = 0; i < kBeats; i++) {
            int bright = 0;
            for (int q = 1; q <= 3; q++) {
                const auto c = rgb(6 + (i * 4 + q) * 308 / (kBeats * 4), 38);
                bright += std::max({c[0], c[1], c[2]}) >= 0xA0;
            }
            if (bright >= 2) beat = i + 1;
        }
        const auto header = rgb(2, 1);
        g_seen.show(vblankUs + 0.21 * period, beat, header[0] > 0x48 && header[1] < 0x30);
    }

    Fb map(uint32_t id, const drm_mode_modeinfo& mode) const {
        Fb fb;
        drm_mode_fb_cmd cmd{};
        cmd.fb_id = id;
        if (ioctl(m_fd, DRM_IOCTL_MODE_GETFB, &cmd) != 0 || !cmd.handle) return fb;
        drm_mode_map_dumb where{};
        where.handle = cmd.handle;
        if (ioctl(m_fd, DRM_IOCTL_MODE_MAP_DUMB, &where) != 0) { perror("map scanout"); return fb; }
        void* p = mmap(nullptr, (size_t)cmd.pitch * cmd.height, PROT_READ, MAP_SHARED, m_fd, (off_t)where.offset);
        if (p == MAP_FAILED) { perror("mmap scanout"); return fb; }
        fb = {(const uint8_t*)p, mode.hdisplay, mode.vdisplay, (int)cmd.pitch, (int)cmd.bpp / 8};
        fprintf(stderr, "[rig] scanout fb %u is %ux%u, %u bpp\n", id, cmd.width, cmd.height, cmd.bpp);
        return fb;
    }

    int m_fd = -1;
    std::map<uint32_t, Fb> m_fbs;
};

double at(std::vector<double> v, double share) {
    if (v.empty()) return NAN;
    std::sort(v.begin(), v.end());
    return v[(size_t)std::min((double)v.size() - 1.0, share * (double)v.size())];
}

class BareSleeper {
public:
    void run() {
        sched_param param{};
        param.sched_priority = 5;
        pthread_setschedparam(pthread_self(), SCHED_FIFO, &param);
        for (double k = std::ceil(nowUs() / kBeatUs); g_run; k += 1.0) {
            const double wanted = (k + 0.5) * kBeatUs;
            sleepUntil(wanted);
            m_lateMs.push_back((nowUs() - wanted) * 1e-3);
        }
    }
    double lateMs(double share) const { return at(m_lateMs, share); }

private:
    std::vector<double> m_lateMs;
};

void keepCpusFromHalting(std::vector<std::thread>& spinners) {
    for (unsigned cpu = 0; cpu < std::thread::hardware_concurrency(); cpu++)
        spinners.emplace_back([cpu] {
            cpu_set_t one;
            CPU_ZERO(&one);
            CPU_SET(cpu, &one);
            pthread_setaffinity_np(pthread_self(), sizeof one, &one);
            const sched_param param{};
            if (sched_setscheduler(0, SCHED_IDLE, &param) != 0) return;
            while (g_run.load(std::memory_order_relaxed)) {}
        });
}

struct Cost { double cpuUs = 0.0; long wakeups = 0; };

Cost displayThreadCost() {
    Cost total;
    DIR* d = opendir("/proc/self/task");
    while (dirent* e = readdir(d)) {
        const std::string dir = std::string("/proc/self/task/") + e->d_name;
        char text[128] = {};
        FILE* f = fopen((dir + "/comm").c_str(), "r");
        if (!f) continue;
        const bool ours = fgets(text, sizeof text, f) && std::strncmp(text, "aloop-display", 13) == 0;
        fclose(f);
        if (!ours) continue;
        if ((f = fopen((dir + "/schedstat").c_str(), "r"))) {
            double ns = 0.0;
            if (fscanf(f, "%lf", &ns) == 1) total.cpuUs += ns * 1e-3;
            fclose(f);
        }
        if ((f = fopen((dir + "/status").c_str(), "r"))) {
            long n = 0;
            while (fgets(text, sizeof text, f))
                if (sscanf(text, "voluntary_ctxt_switches: %ld", &n) == 1) total.wakeups += n;
            fclose(f);
        }
    }
    closedir(d);
    return total;
}

}

extern "C" int ioctl(int fd, unsigned long request, ...) noexcept {
    va_list args;
    va_start(args, request);
    void* arg = va_arg(args, void*);
    va_end(args);
    if (request == I2C_SLAVE && fd < 1024) {
        g_i2cAddress[fd] = (int)(intptr_t)arg;
        return 0;
    }
    return (int)syscall(SYS_ioctl, fd, request, arg);
}

extern "C" ssize_t read(int fd, void* data, size_t n) {
    if (fd >= 0 && fd < 1024 && g_i2cAddress[fd]) return g_i2cAddress[fd] == g_part.address ? (ssize_t)n : -1;
    return syscall(SYS_read, fd, data, n);
}

extern "C" ssize_t write(int fd, const void* data, size_t n) {
    if (fd >= 0 && fd < 1024 && g_i2cAddress[fd]) {
        const double start = nowUs();
        sleepUntil(start + (double)(n + 1) * 90.0);
        g_part.written(start, (const uint8_t*)data, n);
        return (ssize_t)n;
    }
    return syscall(SYS_write, fd, data, n);
}

extern "C" int close(int fd) {
    if (fd >= 0 && fd < 1024) g_i2cAddress[fd] = 0;
    return (int)syscall(SYS_close, fd);
}

namespace aloop {

int activeSampleRate() { return 48000; }

AudioThread::Telemetry AudioThread::snapshotTelemetryWithoutBeatMark() const {
    Telemetry t;
    const double block = std::floor(nowUs() / kBlockUs);
    const double heard = block * kBlockUs + kOutputLatencyUs;
    t.audioSampleCount = (uint64_t)(block * 64.0);
    t.blockOutputUs = heard;
    t.outputLatencyUs = kOutputLatencyUs;
    t.sustainGate = 1.0f;
    t.poolChunks = 1000;
    t.poolFreeChunks = 900;
    t.inPeak = 0.002f;
    t.coreBusyPct[3] = 30.0f + 2.0f * (float)std::sin(heard * 1e-6);
    if (g_scene == Scene::Idle) return t;
    t.bpm = kBpm;
    t.recordedBeats = (float)kBeats;
    t.masterLenSamples = (float)(kBeats * kBeatUs * 0.048);
    t.masterPhaseBeats = (float)std::fmod(heard / kBeatUs, (double)kBeats);
    t.masterPhaseSamples = (double)t.masterPhaseBeats * kBeatUs * 0.048;
    if (g_scene == Scene::Stopped) {
        for (int i = 0; i < 4; i++) {
            t.looperHasContent[i] = true;
            t.looperWrapLen[i] = t.masterLenSamples;
        }
        return t;
    }
    t.inPeak = 0.1f + 0.1f * (float)std::fabs(std::sin(heard * 3e-6));
    t.outPeak = 0.3f + 0.2f * (float)std::fabs(std::sin(heard * 5e-6));
    for (int i = 0; i < 4; i++) {
        t.looperHasContent[i] = t.looperPlay[i] = true;
        t.looperWrapLen[i] = t.masterLenSamples;
        t.looperReadPos[i] = (float)t.masterPhaseSamples;
        t.looperLevel[i] = t.outPeak * 0.5f;
    }
    t.looperRec[kRecordingLooper] = std::fmod(nowUs(), kPressEveryUs) < kRecordingUs;
    return t;
}

AudioThread::Telemetry AudioThread::snapshotTelemetry() const { return snapshotTelemetryWithoutBeatMark(); }

}

int main(int argc, char** argv) {
    if (argc < 3) { fprintf(stderr, "usage: rig <kms|matrix|crystalfontz|hd44780|oled> <seconds> [playing|stopped|idle] [aloop.conf line]\n"); return 2; }
    const std::string kind = argv[1];
    const double seconds = std::atof(argv[2]);
    aloop::DisplayConfig cfg;
    cfg.framebuffer = kind == "kms" ? "/dev/fb0" : "off";
    cfg.i2cBus = "/dev/no-i2c";
    cfg.core = -1;
    const std::string scene = argc > 3 ? argv[3] : "playing";
    g_scene = scene == "idle" ? Scene::Idle : scene == "stopped" ? Scene::Stopped : Scene::Playing;
    if (argc > 4 && !aloop::parseDisplayConfigLine(argv[4], cfg)) { fprintf(stderr, "not a display setting: %s\n", argv[4]); return 2; }
    Hd44780Glass lcd;
    OledGlass oled;
    std::thread glass;
    if (kind == "kms") {
        glass = std::thread([] { Scanout().run(); });
    } else if (kind == "matrix") {
        auto* m = new MatrixGlass;
        cfg.matrixOrbital = m->path;
        glass = std::thread([m] { m->run(); });
    } else if (kind == "crystalfontz") {
        auto* m = new CrystalfontzGlass;
        unlink("/dev/ttyUSB9");
        if (symlink(m->path.c_str(), "/dev/ttyUSB9") != 0) { perror("/dev/ttyUSB9"); return 2; }
        glass = std::thread([m] { m->run(); });
    } else if (kind == "hd44780") {
        cfg.i2cBus = "/dev/null";
        g_part = {0x27, [&](double us, const uint8_t* d, size_t n) { lcd.written(us, d, n); }};
    } else if (kind == "oled") {
        cfg.i2cBus = "/dev/null";
        g_part = {0x3C, [&](double us, const uint8_t* d, size_t n) { oled.written(us, d, n); }};
    } else {
        return 2;
    }
    aloop::AudioThread audio;
    std::vector<std::thread> spinners;
    const char* awake = std::getenv("RIG_CPUS_AWAKE");
    if (awake && *awake) keepCpusFromHalting(spinners);
    BareSleeper bare;
    std::thread sleeper([&] { bare.run(); });
#ifdef RIG_SIGNALS_CHANGES
    std::atomic<int> signals{0};
    std::thread blocks([&] {
        for (double k = std::ceil(nowUs() / kBlockUs); g_run; k += 1.0) {
            sleepUntil(k * kBlockUs);
            signals += aloop::g_shownState.publish(audio.snapshotTelemetryWithoutBeatMark(), 48000);
        }
    });
#endif
    aloop::Displays displays;
    displays.start(cfg, &audio);
    const double from = nowUs() + kSettleUs;
    sleepUntil(from);
    const Cost before = displayThreadCost();
    const double to = from + seconds * 1e6;
    sleepUntil(to);
    const Cost after = displayThreadCost();
    g_run = false;
    displays.stop();
    if (glass.joinable()) glass.join();
    sleeper.join();
    for (std::thread& s : spinners) s.join();
#ifdef RIG_SIGNALS_CHANGES
    blocks.join();
    fprintf(stderr, "[rig] %d change signals\n", signals.load());
#endif

    std::vector<double> errors, sizes, presses;
    int missed = 0;
    for (double k = std::ceil(from / kBeatUs); g_scene == Scene::Playing && (k + 1.0) * kBeatUs < to; k += 1.0) {
        const double heard = k * kBeatUs;
        const int digit = (int)std::fmod(k, (double)kBeats) + 1;
        const auto hit = std::find_if(g_seen.beats.begin(), g_seen.beats.end(), [&](const std::pair<double, int>& b) {
            return b.second == digit && b.first > heard - 200000.0 && b.first < heard + kBeatUs;
        });
        if (hit == g_seen.beats.end()) { missed++; continue; }
        errors.push_back((hit->first - heard) * 1e-3);
        sizes.push_back(std::fabs(errors.back()));
        if (sizes.back() > 2.0 && kind != "kms") {
            const double sincePress = std::fmod(hit->first, kPressEveryUs) * 1e-3;
            fprintf(stderr, "[rig] beat %d shown %.2f ms off, %.1f ms after the last press, recording lasts %.0f\n", digit, errors.back(), sincePress, kRecordingUs * 1e-3);
        }
    }
    for (double us : g_seen.recordings)
        if (us > from) presses.push_back(std::fmod(us, kPressEveryUs) * 1e-3);
    printf("{\"path\":\"%s\",\"scene\":\"%s\",\"beats\":%zu,\"missed\":%d,\"median_ms\":%.2f,\"min_ms\":%.2f,\"max_ms\":%.2f,\"p95_abs_ms\":%.2f,"
           "\"press_to_screen_median_ms\":%.1f,\"press_to_screen_max_ms\":%.1f,\"cpu_us_per_s\":%.0f,\"wakeups_per_s\":%.1f,"
           "\"bare_sleep_p95_ms\":%.2f,\"bare_sleep_max_ms\":%.2f}\n",
           kind.c_str(), scene.c_str(), errors.size(), missed, at(errors, 0.5), at(errors, 0.0), at(errors, 1.0), at(sizes, 0.95), at(presses, 0.5), at(presses, 1.0),
           (after.cpuUs - before.cpuUs) / seconds, (double)(after.wakeups - before.wakeups) / seconds,
           bare.lateMs(0.95), bare.lateMs(1.0));
    return 0;
}
