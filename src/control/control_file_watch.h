#ifndef ALOOP_CONTROL_FILE_WATCH_H
#define ALOOP_CONTROL_FILE_WATCH_H

#include <sys/inotify.h>
#include <unistd.h>

#include <cstdint>
#include <cstring>
#include <string>
#include <utility>

namespace aloop {

struct ControlFileChanges {
    bool soundDevices = false;
    bool latencyTrim = false;
};

struct ControlFilePaths {
    std::string devDir = "/dev";
    std::string soundDir = "/dev/snd";
    std::string runtimeDir = "/run/aloop";
    std::string latencyTrimName = "latency_trim";
    std::string soundDirName = "snd";
};

class ControlFileWatch {
public:
    explicit ControlFileWatch(ControlFilePaths paths = ControlFilePaths{})
        : paths_(std::move(paths)), fd_(inotify_init1(IN_NONBLOCK | IN_CLOEXEC)) {
        if (fd_ < 0) return;
        armSoundDevices();
        runtimeWd_ = inotify_add_watch(fd_, paths_.runtimeDir.c_str(), IN_CLOSE_WRITE | IN_MOVED_TO | IN_CREATE | IN_DELETE | IN_ONLYDIR);
    }

    ~ControlFileWatch() {
        if (fd_ >= 0) close(fd_);
    }

    ControlFileWatch(const ControlFileWatch&) = delete;
    ControlFileWatch& operator=(const ControlFileWatch&) = delete;

    int fd() const { return fd_; }
    bool soundDevicesWatched() const { return soundWd_ >= 0 || devWd_ >= 0; }
    bool runtimeDirWatched() const { return runtimeWd_ >= 0; }

    ControlFileChanges drain() {
        ControlFileChanges changes;
        if (fd_ < 0) return changes;
        alignas(inotify_event) char buf[4096];
        for (;;) {
            const ssize_t got = read(fd_, buf, sizeof buf);
            if (got <= 0) break;
            for (ssize_t at = 0; at + (ssize_t)sizeof(inotify_event) <= got; ) {
                const inotify_event* ev = reinterpret_cast<const inotify_event*>(buf + at);
                note(*ev, changes);
                at += (ssize_t)(sizeof(inotify_event) + ev->len);
            }
        }
        return changes;
    }

private:
    static constexpr uint32_t kSoundNodeEvents = IN_CREATE | IN_DELETE | IN_MOVED_TO | IN_MOVED_FROM;

    void note(const inotify_event& ev, ControlFileChanges& changes) {
        if (ev.mask & IN_Q_OVERFLOW) {
            changes.soundDevices = true;
            changes.latencyTrim = true;
            return;
        }
        if (ev.wd == soundWd_) {
            changes.soundDevices = true;
            if (ev.mask & (IN_IGNORED | IN_DELETE_SELF | IN_MOVE_SELF)) {
                if (!(ev.mask & IN_IGNORED)) inotify_rm_watch(fd_, soundWd_);
                soundWd_ = -1;
                armSoundDevices();
            }
            return;
        }
        if (ev.wd == devWd_) {
            if (ev.mask & IN_IGNORED) devWd_ = -1;
            if (ev.len && paths_.soundDirName == ev.name) {
                changes.soundDevices = true;
                armSoundDevices();
            }
            return;
        }
        if (ev.wd == runtimeWd_) {
            if (ev.mask & IN_IGNORED) {
                runtimeWd_ = -1;
                changes.latencyTrim = true;
                return;
            }
            if (ev.len && paths_.latencyTrimName == ev.name) changes.latencyTrim = true;
        }
    }

    bool watchSoundDir() {
        soundWd_ = inotify_add_watch(fd_, paths_.soundDir.c_str(), kSoundNodeEvents | IN_DELETE_SELF | IN_MOVE_SELF | IN_ONLYDIR);
        if (soundWd_ < 0) return false;
        if (devWd_ >= 0) {
            inotify_rm_watch(fd_, devWd_);
            devWd_ = -1;
        }
        return true;
    }

    void armSoundDevices() {
        if (watchSoundDir()) return;
        if (devWd_ < 0) devWd_ = inotify_add_watch(fd_, paths_.devDir.c_str(), IN_CREATE | IN_MOVED_TO | IN_ONLYDIR);
        watchSoundDir();
    }

    ControlFilePaths paths_;
    int fd_ = -1;
    int soundWd_ = -1;
    int devWd_ = -1;
    int runtimeWd_ = -1;
};

}

#endif
