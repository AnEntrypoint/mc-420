#ifndef ALOOP_HARDWARE_WATCHDOG_H
#define ALOOP_HARDWARE_WATCHDOG_H

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <thread>

#ifdef __linux__
#include <cerrno>
#include <fcntl.h>
#include <linux/watchdog.h>
#include <csignal>
#include <sys/ioctl.h>
#include <unistd.h>
#endif

namespace aloop {

constexpr int kWatchdogTimeoutSeconds = 15;
constexpr int kWatchdogCleanStopSeconds = 120;
constexpr double kWatchdogStartSeconds = 60.0;
constexpr double kWatchdogStallSeconds = 30.0;
constexpr double kProcessRestartStallSeconds = 2.0;
constexpr double kNeverStartedSeconds = 1e18;
constexpr int kHealthPollMillis = 500;

inline std::atomic<uint64_t>& audioLoopCount() {
    static std::atomic<uint64_t> count{0};
    return count;
}

class ProgressWatch {
public:
    ProgressWatch(double startSeconds, double stallSeconds) : m_start(startSeconds), m_stall(stallSeconds) {}

    bool alive(double now, uint64_t count) {
        if (m_since < 0.0 || count != m_count) {
            m_since = now;
            m_count = count;
        }
        return now - m_since < (count == 0 ? m_start : m_stall);
    }

private:
    double m_start;
    double m_stall;
    double m_since = -1.0;
    uint64_t m_count = 0;
};

class EngineHealth {
public:
    bool alive(double now, uint64_t controlTicks, uint64_t audioLoops) {
        const bool control = m_control.alive(now, controlTicks);
        const bool audio = audioLoops == 0 || m_audio.alive(now, audioLoops);
        return control && audio;
    }

    bool audioStalledPastRestart(double now, uint64_t audioLoops) {
        return audioLoops != 0 && !m_restart.alive(now, audioLoops);
    }

private:
    ProgressWatch m_control{kWatchdogStartSeconds, kWatchdogStallSeconds};
    ProgressWatch m_audio{kWatchdogStallSeconds, kWatchdogStallSeconds};
    ProgressWatch m_restart{kNeverStartedSeconds, kProcessRestartStallSeconds};
};

class HardwareWatchdog {
public:
    ~HardwareWatchdog() { finish(false); }

    void start(const char* path) {
#ifdef __linux__
        m_run.store(true);
        m_thread = std::thread([this, path] { feed(path); });
#else
        (void)path;
#endif
    }

    void controlTick() { m_controlTicks.fetch_add(1, std::memory_order_relaxed); }

    void stopCleanly() { finish(true); }

private:
    void finish(bool clean) {
        {
            const std::lock_guard<std::mutex> hold(m_wakeLock);
            m_run.store(false);
        }
        m_wake.notify_all();
        if (m_thread.joinable()) m_thread.join();
#ifdef __linux__
        if (m_fd < 0) return;
        if (clean) arm(kWatchdogCleanStopSeconds);
        close(m_fd);
        m_fd = -1;
#else
        (void)clean;
#endif
    }

#ifdef __linux__
    void arm(int seconds) {
        ioctl(m_fd, WDIOC_SETTIMEOUT, &seconds);
        ioctl(m_fd, WDIOC_KEEPALIVE, 0);
    }

    void feed(const char* path) {
        EngineHealth health;
        bool refusedOnce = false;
        bool starved = false;
        while (m_run.load()) {
            if (m_fd < 0) {
                m_fd = open(path, O_WRONLY | O_CLOEXEC);
                if (m_fd >= 0) {
                    arm(kWatchdogTimeoutSeconds);
                    fprintf(stderr, "[watchdog] %s armed: %d s without a feed resets the board\n", path, kWatchdogTimeoutSeconds);
                } else if (!refusedOnce) {
                    refusedOnce = true;
                    fprintf(stderr, "[watchdog] %s not opened yet (errno %d), retrying\n", path, errno);
                }
            }
            const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
            const uint64_t audioLoops = audioLoopCount().load(std::memory_order_relaxed);
            if (health.audioStalledPastRestart(now, audioLoops)) {
                fprintf(stderr, "[watchdog] the audio thread has not advanced for %.0f s: the process ends so its supervisor starts it again\n", kProcessRestartStallSeconds);
                fflush(stderr);
                kill(getpid(), SIGKILL);
            }
            const bool alive = health.alive(now, m_controlTicks.load(std::memory_order_relaxed), audioLoops);
            if (!alive && !starved) fprintf(stderr, "[watchdog] the engine stopped advancing, the board resets in %d s\n", kWatchdogTimeoutSeconds);
            starved = !alive;
            if (alive && m_fd >= 0) ioctl(m_fd, WDIOC_KEEPALIVE, 0);
            std::unique_lock<std::mutex> hold(m_wakeLock);
            m_wake.wait_for(hold, std::chrono::milliseconds(kHealthPollMillis), [this] { return !m_run.load(); });
        }
    }
#endif

    std::atomic<bool> m_run{false};
    std::atomic<uint64_t> m_controlTicks{0};
    std::mutex m_wakeLock;
    std::condition_variable m_wake;
    std::thread m_thread;
    int m_fd = -1;
};

}

#endif
