#ifndef ALOOP_DISPLAY_KMS_SCREEN_H
#define ALOOP_DISPLAY_KMS_SCREEN_H

#include "fb_blit.h"
#include "gui.h"
#include "kms_uapi.h"
#include "vblank_clock.h"

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include <fcntl.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

namespace aloop {

inline double kmsModePeriodUs(const kms::ModeInfo& m) {
    if (m.clock == 0 || m.htotal == 0 || m.vtotal == 0) return VblankClock::kFallbackPeriodUs;
    return (double)m.htotal * (double)m.vtotal * 1000.0 / (double)m.clock;
}

inline const kms::ModeInfo* chooseKmsMode(const std::vector<kms::ModeInfo>& modes) {
    constexpr int kWidestScanout = 1920, kTallestScanout = 1200;
    const kms::ModeInfo* best = nullptr;
    auto rank = [](const kms::ModeInfo& m) {
        const bool holdsGui = m.hdisplay >= kGuiWidth && m.vdisplay >= kGuiHeight;
        const bool affordable = m.hdisplay <= kWidestScanout && m.vdisplay <= kTallestScanout;
        const bool progressive = !(m.flags & kms::kModeFlagInterlace);
        const bool preferred = m.type & kms::kModeTypePreferred;
        const long area = (long)m.hdisplay * (long)m.vdisplay;
        return (holdsGui ? 1e12 : 0.0) + (affordable ? 1e11 : 0.0) + (progressive ? 1e10 : 0.0) + (preferred ? 1e9 : 0.0) +
               (affordable ? (double)area : -(double)area) * 100.0 + 1e6 / kmsModePeriodUs(m);
    };
    for (const kms::ModeInfo& m : modes)
        if (!best || rank(m) > rank(*best)) best = &m;
    return best && best->hdisplay >= kGuiWidth && best->vdisplay >= kGuiHeight ? best : nullptr;
}

class KmsScreen {
public:
    static constexpr double kStripCentreShareOfFrame = 38.0 / 180.0;

    KmsScreen() = default;
    KmsScreen(const KmsScreen&) = delete;
    KmsScreen& operator=(const KmsScreen&) = delete;

    ~KmsScreen() {
        if (m_flipPending) awaitFlip();
        for (Buffer& b : m_buffers) release(b);
        if (m_fd >= 0) close(m_fd);
    }

    bool open(double nowUs) {
        for (int card = 0; card < 8; card++) {
            const std::string path = "/dev/dri/card" + std::to_string(card);
            m_fd = ::open(path.c_str(), O_RDWR | O_CLOEXEC | O_NONBLOCK);
            if (m_fd < 0) continue;
            if (configure(nowUs)) {
                m_path = path;
                return true;
            }
            for (Buffer& b : m_buffers) release(b);
            close(m_fd);
            m_fd = -1;
        }
        return false;
    }

    VblankClock& clock() { return m_clock; }
    double leadUs() const { return m_lead.us(m_clock.period()); }
    double lightAfterVblankUs() const { return kStripCentreShareOfFrame * m_clock.period(); }

    bool present(const Canvas& c, double targetVblankUs) {
        drainEvents();
        if (m_flipPending && !awaitFlip()) return false;
        Buffer& back = m_buffers[m_front ^ 1];
        back.blit.show(c);
        if (!m_modeSet) return setMode(back);
        kms::PageFlip flip{m_crtc, back.fb, kms::kPageFlipEvent, 0, 0};
        if (control(kms::kPageFlip, &flip) != 0) return false;
        m_front ^= 1;
        m_flipPending = true;
        m_target = targetVblankUs;
        return true;
    }

    std::string describe() const {
        char text[96];
        snprintf(text, sizeof text, "%s %dx%d at %.2f Hz (x%d, %d-bit, page flips)", m_path.c_str(), (int)m_mode.hdisplay, (int)m_mode.vdisplay,
                 1e6 / kmsModePeriodUs(m_mode), m_scale, m_bytes * 8);
        return text;
    }

private:
    struct Buffer {
        uint32_t handle = 0, fb = 0;
        void* map = nullptr;
        size_t size = 0;
        ScaledBlit blit;
    };

    int control(unsigned long request, void* arg) const {
        int r;
        do r = ioctl(m_fd, request, arg);
        while (r != 0 && (errno == EINTR || errno == EAGAIN));
        return r;
    }

    bool configure(double nowUs) {
        kms::GetCap dumb{kms::kCapDumbBuffer, 0}, monotonic{kms::kCapTimestampMonotonic, 0};
        if (control(kms::kGetCap, &dumb) != 0 || !dumb.value) return false;
        if (control(kms::kGetCap, &monotonic) != 0 || !monotonic.value) return false;
        control(kms::kSetMaster, nullptr);
        if (!pickOutput()) return false;
        if (!allocateBoth(kms::kFormatRgb565, 2) && !allocateBoth(kms::kFormatXrgb8888, 4)) return false;
        m_clock.start(kmsModePeriodUs(m_mode), nowUs);
        return true;
    }

    bool pickOutput() {
        kms::CardResources res{};
        if (control(kms::kGetResources, &res) != 0 || res.countCrtcs == 0 || res.countConnectors == 0) return false;
        std::vector<uint32_t> crtcs(res.countCrtcs), connectors(res.countConnectors);
        kms::CardResources ids{};
        ids.crtcIds = (uint64_t)(uintptr_t)crtcs.data();
        ids.connectorIds = (uint64_t)(uintptr_t)connectors.data();
        ids.countCrtcs = res.countCrtcs;
        ids.countConnectors = res.countConnectors;
        if (control(kms::kGetResources, &ids) != 0) return false;
        for (uint32_t id : connectors) {
            kms::GetConnector probe{};
            probe.connectorId = id;
            if (control(kms::kGetConnector, &probe) != 0 || probe.connection != kms::kConnected || probe.countModes == 0) continue;
            std::vector<kms::ModeInfo> modes(probe.countModes);
            std::vector<uint32_t> encoders(probe.countEncoders);
            kms::GetConnector full{};
            full.connectorId = id;
            full.modes = (uint64_t)(uintptr_t)modes.data();
            full.countModes = probe.countModes;
            full.encoders = (uint64_t)(uintptr_t)encoders.data();
            full.countEncoders = probe.countEncoders;
            if (control(kms::kGetConnector, &full) != 0) continue;
            if (full.countModes < modes.size()) modes.resize(full.countModes);
            const kms::ModeInfo* mode = chooseKmsMode(modes);
            const uint32_t crtc = mode ? crtcFor(full.encoderId, encoders, crtcs) : 0;
            if (!crtc) continue;
            m_mode = *mode;
            m_connector = id;
            m_crtc = crtc;
            return true;
        }
        return false;
    }

    uint32_t crtcFor(uint32_t currentEncoder, const std::vector<uint32_t>& encoders, const std::vector<uint32_t>& crtcs) const {
        kms::GetEncoder current{};
        current.encoderId = currentEncoder;
        if (currentEncoder && control(kms::kGetEncoder, &current) == 0 && current.crtcId) return current.crtcId;
        for (uint32_t id : encoders) {
            kms::GetEncoder e{};
            e.encoderId = id;
            if (control(kms::kGetEncoder, &e) != 0) continue;
            for (size_t i = 0; i < crtcs.size(); i++)
                if (e.possibleCrtcs & (1u << i)) return crtcs[i];
        }
        return 0;
    }

    bool allocateBoth(uint32_t format, int bytes) {
        m_bytes = bytes;
        for (Buffer& b : m_buffers)
            if (!allocate(b, format)) {
                for (Buffer& made : m_buffers) release(made);
                return false;
            }
        return true;
    }

    bool allocate(Buffer& b, uint32_t format) {
        kms::CreateDumb create{};
        create.width = m_mode.hdisplay;
        create.height = m_mode.vdisplay;
        create.bpp = (uint32_t)m_bytes * 8;
        if (control(kms::kCreateDumb, &create) != 0) return false;
        b.handle = create.handle;
        b.size = (size_t)create.size;
        kms::AddFb2 add{};
        add.width = create.width;
        add.height = create.height;
        add.pixelFormat = format;
        add.handles[0] = create.handle;
        add.pitches[0] = create.pitch;
        if (control(kms::kAddFb2, &add) != 0) return false;
        b.fb = add.fbId;
        kms::MapDumb where{};
        where.handle = create.handle;
        if (control(kms::kMapDumb, &where) != 0) return false;
        void* map = mmap(nullptr, b.size, PROT_READ | PROT_WRITE, MAP_SHARED, m_fd, (off_t)where.offset);
        if (map == MAP_FAILED) return false;
        b.map = map;
        std::memset(b.map, 0, b.size);
        const int sx = m_mode.hdisplay / kGuiWidth, sy = m_mode.vdisplay / kGuiHeight;
        m_scale = sx < sy ? sx : sy;
        const size_t left = (size_t)(m_mode.hdisplay - kGuiWidth * m_scale) / 2, top = (size_t)(m_mode.vdisplay - kGuiHeight * m_scale) / 2;
        uint32_t px[kColorCount];
        for (int i = 0; i < kColorCount; i++) px[i] = m_bytes == 2 ? rgb565(kPaletteRgb[i]) : kPaletteRgb[i];
        b.blit.configure((uint8_t*)b.map + top * create.pitch + left * (size_t)m_bytes, create.pitch, m_bytes, m_scale, kGuiWidth, kGuiHeight, px);
        return true;
    }

    static uint32_t rgb565(uint32_t rgb) { return ((rgb >> 8) & 0xF800) | ((rgb >> 5) & 0x07E0) | ((rgb >> 3) & 0x001F); }

    void release(Buffer& b) {
        if (b.map) munmap(b.map, b.size);
        if (b.fb) control(kms::kRemoveFb, &b.fb);
        if (b.handle) {
            kms::DestroyDumb destroy{b.handle};
            control(kms::kDestroyDumb, &destroy);
        }
        b = Buffer{};
    }

    bool setMode(const Buffer& b) {
        kms::Crtc set{};
        set.setConnectors = (uint64_t)(uintptr_t)&m_connector;
        set.countConnectors = 1;
        set.crtcId = m_crtc;
        set.fbId = b.fb;
        set.modeValid = 1;
        set.mode = m_mode;
        if (control(kms::kSetCrtc, &set) != 0) return false;
        m_front ^= 1;
        m_modeSet = true;
        kms::PageFlip lockOn{m_crtc, b.fb, kms::kPageFlipEvent, 0, 0};
        m_flipPending = control(kms::kPageFlip, &lockOn) == 0;
        return true;
    }

    void drainEvents() {
        alignas(8) uint8_t raw[256];
        for (;;) {
            const ssize_t got = ::read(m_fd, raw, sizeof raw);
            if (got <= 0) return;
            for (size_t at = 0; at + sizeof(kms::Event) <= (size_t)got;) {
                kms::Event e;
                std::memcpy(&e, raw + at, sizeof e);
                if (e.length < sizeof e) return;
                if (e.type == kms::kEventFlipComplete && at + sizeof(kms::VblankEvent) <= (size_t)got) {
                    kms::VblankEvent flip;
                    std::memcpy(&flip, raw + at, sizeof flip);
                    shown((double)flip.seconds * 1e6 + (double)flip.micros);
                }
                at += e.length;
            }
        }
    }

    void shown(double vblankUs) {
        m_flipPending = false;
        if (!m_locked) {
            m_clock.start(m_clock.period(), vblankUs);
            m_locked = true;
            return;
        }
        m_lead.landed(vblankUs < m_target + m_clock.period() * 0.5);
        m_clock.observe(vblankUs);
    }

    bool awaitFlip() {
        constexpr int kFlipTimeoutMs = 250;
        pollfd p{m_fd, POLLIN, 0};
        if (poll(&p, 1, kFlipTimeoutMs) <= 0) return false;
        drainEvents();
        return !m_flipPending;
    }

    int m_fd = -1;
    std::string m_path;
    kms::ModeInfo m_mode{};
    uint32_t m_connector = 0, m_crtc = 0;
    int m_bytes = 2, m_scale = 1;
    Buffer m_buffers[2];
    int m_front = 0;
    bool m_modeSet = false, m_flipPending = false, m_locked = false;
    double m_target = 0.0;
    VblankClock m_clock;
    CommitLead m_lead;
};

}

#endif
