#ifndef ALOOP_DISPLAY_HOTPLUG_H
#define ALOOP_DISPLAY_HOTPLUG_H

#include <cstring>

#include <linux/netlink.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <unistd.h>

namespace aloop {

inline bool ueventNames(const char* message, size_t length, const char* field) {
    for (size_t at = 0; at < length; at += strnlen(message + at, length - at) + 1)
        if (std::strcmp(message + at, field) == 0) return true;
    return false;
}

class Hotplug {
public:
    enum class Woken { Timeout, Screen, SerialPort, Stop };

    Hotplug() {
        m_stop = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
        m_uevents = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC | SOCK_NONBLOCK, NETLINK_KOBJECT_UEVENT);
        if (m_uevents < 0) return;
        constexpr unsigned kKernelUevents = 1;
        sockaddr_nl from{};
        from.nl_family = AF_NETLINK;
        from.nl_groups = kKernelUevents;
        if (bind(m_uevents, (sockaddr*)&from, sizeof from) != 0) {
            close(m_uevents);
            m_uevents = -1;
        }
    }

    void stop() {
        const uint64_t one = 1;
        if (m_stop >= 0 && ::write(m_stop, &one, sizeof one) < 0) return;
    }

    void rearm() {
        uint64_t count;
        if (m_stop >= 0 && ::read(m_stop, &count, sizeof count) < 0) return;
    }

    Woken wait(int timeoutMs) {
        pollfd fds[2] = {{m_stop, POLLIN, 0}, {m_uevents, POLLIN, 0}};
        for (;;) {
            if (poll(fds, 2, timeoutMs) <= 0) return Woken::Timeout;
            if (fds[0].revents) return Woken::Stop;
            const Woken plugged = readUevents();
            if (plugged != Woken::Timeout) return plugged;
        }
    }

private:
    Woken readUevents() {
        Woken seen = Woken::Timeout;
        char message[4096];
        for (;;) {
            const ssize_t n = recv(m_uevents, message, sizeof message - 1, 0);
            if (n <= 0) return seen;
            message[n] = 0;
            if (ueventNames(message, (size_t)n, "SUBSYSTEM=drm")) seen = Woken::Screen;
            else if (ueventNames(message, (size_t)n, "SUBSYSTEM=tty") && seen == Woken::Timeout) seen = Woken::SerialPort;
        }
    }

    int m_stop = -1, m_uevents = -1;
};

}

#endif
