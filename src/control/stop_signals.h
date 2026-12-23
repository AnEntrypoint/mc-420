#ifndef ALOOP_STOP_SIGNALS_H
#define ALOOP_STOP_SIGNALS_H

#include <csignal>
#include <pthread.h>
#include <sys/signalfd.h>
#include <unistd.h>

namespace aloop {

class StopSignals {
public:
    explicit StopSignals(void (*whenNoDescriptor)(int)) {
        signal(SIGINT, whenNoDescriptor);
        signal(SIGTERM, whenNoDescriptor);
        sigset_t stops;
        sigemptyset(&stops);
        sigaddset(&stops, SIGINT);
        sigaddset(&stops, SIGTERM);
        fd_ = signalfd(-1, &stops, SFD_NONBLOCK | SFD_CLOEXEC);
        if (fd_ >= 0) pthread_sigmask(SIG_BLOCK, &stops, nullptr);
    }
    ~StopSignals() { if (fd_ >= 0) close(fd_); }
    StopSignals(const StopSignals&) = delete;
    StopSignals& operator=(const StopSignals&) = delete;

    int fd() const { return fd_; }
    void takeIn() const {
        signalfd_siginfo heard;
        while (read(fd_, &heard, sizeof heard) == (ssize_t)sizeof heard) {}
    }

private:
    int fd_ = -1;
};

}

#endif
