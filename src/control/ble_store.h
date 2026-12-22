#ifndef ALOOP_BLE_STORE_H
#define ALOOP_BLE_STORE_H

#include "ble_mgmt.h"
#include "ble_midi_status.h"

#include <fcntl.h>
#include <sched.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>

extern char** environ;

namespace aloop {

constexpr uint16_t kBleFastestIntervalUnits = 6;
constexpr uint16_t kBleSlowestMidiIntervalUnits = 12;
constexpr uint16_t kBleSupervisionTimeoutUnits = 100;
constexpr const char* kBleStoreFileName = "aloop-ble-midi.conf";
constexpr const char* kBleRuntimeStore = "/run/aloop/aloop-ble-midi.conf";
constexpr const char* kBleBootMediaDirs[] = { "/media/mmcblk0p1", "/media/mmcblk1p1", "/media/sda1" };

struct BleBond {
    BleAddress address;
    char name[48] = {};
    uint16_t intervalUnits = kBleFastestIntervalUnits;
    uint16_t latency = 0;
    uint16_t timeoutUnits = kBleSupervisionTimeoutUnits;
    uint32_t lastUsed = 0;
    uint8_t earlyDrops = 0;
    uint8_t keyRefusals = 0;
    bool hasLtk = false;
    uint8_t ltk[kMgmtLtkRecordBytes - 7] = {};
    bool hasIrk = false;
    uint8_t irk[kMgmtIrkBytes] = {};
};

class BleBondBook {
public:
    int size() const { return count_; }
    BleBond& at(int i) { return bonds_[(size_t)i]; }
    const BleBond& at(int i) const { return bonds_[(size_t)i]; }

    int find(const BleAddress& a) const {
        for (int i = 0; i < count_; i++) if (bonds_[(size_t)i].address == a) return i;
        return -1;
    }

    BleBond& remember(const BleAddress& a) {
        const int known = find(a);
        if (known >= 0) return bonds_[(size_t)known];
        int slot = count_;
        if (count_ == kMaxBleBonds) {
            slot = 0;
            for (int i = 1; i < count_; i++) if (bonds_[(size_t)i].lastUsed < bonds_[(size_t)slot].lastUsed) slot = i;
            evicted_ = bonds_[(size_t)slot].address;
            hasEvicted_ = true;
        } else {
            count_++;
        }
        bonds_[(size_t)slot] = BleBond{};
        bonds_[(size_t)slot].address = a;
        bonds_[(size_t)slot].lastUsed = ++clock_;
        return bonds_[(size_t)slot];
    }

    void forget(int i) {
        for (int k = i; k + 1 < count_; k++) bonds_[(size_t)k] = bonds_[(size_t)k + 1];
        count_--;
    }

    void touch(int i) { bonds_[(size_t)i].lastUsed = ++clock_; }

    bool takeEvicted(BleAddress& out) {
        if (!hasEvicted_) return false;
        out = evicted_;
        hasEvicted_ = false;
        return true;
    }

    std::string serialize() const {
        std::string out = "aloop-ble-midi 1\n";
        char line[256];
        for (int i = 0; i < count_; i++) {
            const BleBond& b = bonds_[(size_t)i];
            char addr[18];
            formatBleAddress(b.address, addr, sizeof addr);
            std::snprintf(line, sizeof line, "device %s %u %u %u %u %u %s\n", addr, b.address.type, b.intervalUnits, b.latency, b.timeoutUnits, b.lastUsed, b.name);
            out += line;
            if (b.hasLtk) {
                std::snprintf(line, sizeof line, "ltk %s %u ", addr, b.address.type);
                out += line;
                appendHex(out, b.ltk, sizeof b.ltk);
                out += "\n";
            }
            if (b.hasIrk) {
                std::snprintf(line, sizeof line, "irk %s %u ", addr, b.address.type);
                out += line;
                appendHex(out, b.irk, sizeof b.irk);
                out += "\n";
            }
        }
        return out;
    }

    bool parse(const char* text) {
        count_ = 0;
        clock_ = 0;
        if (std::strncmp(text, "aloop-ble-midi 1\n", 17) != 0) return false;
        const char* p = text + 17;
        while (*p) {
            const char* end = std::strchr(p, '\n');
            const size_t len = end ? (size_t)(end - p) : std::strlen(p);
            char line[256];
            const size_t take = len < sizeof line - 1 ? len : sizeof line - 1;
            std::memcpy(line, p, take);
            line[take] = 0;
            parseLine(line);
            p += len;
            if (*p == '\n') p++;
        }
        return true;
    }

private:
    std::array<BleBond, kMaxBleBonds> bonds_{};
    int count_ = 0;
    uint32_t clock_ = 0;
    BleAddress evicted_;
    bool hasEvicted_ = false;

    static void appendHex(std::string& out, const uint8_t* p, size_t n) {
        static const char digits[] = "0123456789abcdef";
        for (size_t i = 0; i < n; i++) { out += digits[p[i] >> 4]; out += digits[p[i] & 15]; }
    }

    static bool readHex(const char* s, uint8_t* out, size_t n) {
        for (size_t i = 0; i < n; i++) {
            unsigned v = 0;
            if (std::sscanf(s + 2 * i, "%2x", &v) != 1) return false;
            out[i] = (uint8_t)v;
        }
        return true;
    }

    void parseLine(const char* line) {
        char kind[8] = {}, addr[18] = {};
        unsigned type = 0;
        int used = 0;
        if (std::sscanf(line, "%7s %17s %u%n", kind, addr, &type, &used) != 3) return;
        BleAddress a;
        if (!parseBleAddress(addr, (uint8_t)type, a)) return;
        const char* rest = line + used;
        while (*rest == ' ') rest++;
        if (!std::strcmp(kind, "device") && count_ < kMaxBleBonds) {
            unsigned interval = 0, latency = 0, timeout = 0, last = 0;
            int nameAt = 0;
            if (std::sscanf(rest, "%u %u %u %u %n", &interval, &latency, &timeout, &last, &nameAt) < 4) return;
            BleBond& b = bonds_[(size_t)count_++];
            b = BleBond{};
            b.address = a;
            b.intervalUnits = (uint16_t)(interval < kBleFastestIntervalUnits ? kBleFastestIntervalUnits : interval > kBleSlowestMidiIntervalUnits ? kBleSlowestMidiIntervalUnits : interval);
            b.latency = (uint16_t)(latency > 30 ? 30 : latency);
            b.timeoutUnits = (uint16_t)(timeout < 10 || timeout > 3200 ? kBleSupervisionTimeoutUnits : timeout);
            b.lastUsed = last;
            if (last > clock_) clock_ = last;
            if (nameAt > 0) std::snprintf(b.name, sizeof b.name, "%s", rest + nameAt);
            return;
        }
        const int i = find(a);
        if (i < 0) return;
        BleBond& b = bonds_[(size_t)i];
        if (!std::strcmp(kind, "ltk") && std::strlen(rest) >= 2 * sizeof b.ltk) b.hasLtk = readHex(rest, b.ltk, sizeof b.ltk);
        if (!std::strcmp(kind, "irk") && std::strlen(rest) >= 2 * sizeof b.irk) b.hasIrk = readHex(rest, b.irk, sizeof b.irk);
    }
};

inline bool readWholeFile(const char* path, std::string& out) {
    FILE* f = std::fopen(path, "r");
    if (!f) return false;
    char buf[1024];
    size_t got;
    out.clear();
    while ((got = std::fread(buf, 1, sizeof buf, f)) > 0 && out.size() < 65536) out.append(buf, got);
    std::fclose(f);
    return true;
}

inline bool writeFileDurably(const std::string& path, const std::string& text) {
    const std::string temp = path + ".new";
    const int fd = ::open(temp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) return false;
    const bool written = ::write(fd, text.data(), text.size()) == (ssize_t)text.size() && ::fsync(fd) == 0;
    ::close(fd);
    if (!written || ::rename(temp.c_str(), path.c_str()) != 0) { ::unlink(temp.c_str()); return false; }
    return true;
}

inline bool runMount(const char* dir, const char* options) {
    pid_t pid = 0;
    char* const argv[] = { (char*)"mount", (char*)"-o", (char*)options, (char*)dir, nullptr };
    if (posix_spawnp(&pid, "mount", nullptr, nullptr, argv, environ) != 0) return false;
    int status = 0;
    return waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

inline bool saveToBootMedia(const char* dir, const std::string& text) {
    struct stat st{};
    if (::stat(dir, &st) != 0 || !S_ISDIR(st.st_mode)) return false;
    const bool remount = ::access(dir, W_OK) != 0;
    if (remount && !runMount(dir, "remount,rw")) return false;
    const bool ok = writeFileDurably(std::string(dir) + "/" + kBleStoreFileName, text);
    if (remount) runMount(dir, "remount,ro");
    return ok;
}

inline bool loadBleBonds(BleBondBook& book, const char** from = nullptr) {
    std::string text;
    static std::string source;
    for (const char* dir : kBleBootMediaDirs) {
        const std::string path = std::string(dir) + "/" + kBleStoreFileName;
        if (readWholeFile(path.c_str(), text) && book.parse(text.c_str())) {
            source = path;
            if (from) *from = source.c_str();
            return true;
        }
    }
    if (readWholeFile(kBleRuntimeStore, text) && book.parse(text.c_str())) {
        if (from) *from = kBleRuntimeStore;
        return true;
    }
    return false;
}

class BleBondWriter {
public:
    BleBondWriter() = default;
    BleBondWriter(const BleBondWriter&) = delete;
    BleBondWriter& operator=(const BleBondWriter&) = delete;

    ~BleBondWriter() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stopping_ = true;
        }
        wake_.notify_one();
        if (worker_.joinable()) worker_.join();
    }

    void save(std::string text) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            pending_ = std::move(text);
            owed_ = true;
            if (!worker_.joinable()) worker_ = std::thread([this] { run(); });
        }
        wake_.notify_one();
    }

    unsigned saved() const { return saved_.load(std::memory_order_relaxed); }

private:
    std::mutex mutex_;
    std::condition_variable wake_;
    std::thread worker_;
    std::string pending_;
    bool owed_ = false;
    bool stopping_ = false;
    std::atomic<unsigned> saved_{0};

    void run() {
        sched_param normal{};
        sched_setscheduler(0, SCHED_OTHER, &normal);
        for (;;) {
            std::string text;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                wake_.wait(lock, [this] { return owed_ || stopping_; });
                if (!owed_ && stopping_) return;
                text.swap(pending_);
                owed_ = false;
            }
            ::mkdir("/run/aloop", 0755);
            bool persisted = writeFileDurably(kBleRuntimeStore, text);
            for (const char* dir : kBleBootMediaDirs) if (saveToBootMedia(dir, text)) { persisted = true; break; }
            if (persisted) saved_.fetch_add(1, std::memory_order_relaxed);
            std::fprintf(stderr, "[ble-midi] %s the Bluetooth MIDI pairings\n", persisted ? "saved" : "could not save");
        }
    }
};

}

#endif
