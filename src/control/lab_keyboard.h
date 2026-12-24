#ifndef ALOOP_LAB_KEYBOARD_H
#define ALOOP_LAB_KEYBOARD_H

#include "../storage/remote_token.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace aloop {

constexpr const char* kLabKeyboardSwitch = "/run/aloop/lab-keyboard";
constexpr uint16_t kLabKeyboardPort = 9402;

struct LabKeyboardOffer {
    int intervalUnits = 0;
    int mtu = 0;
    std::string name;

    static bool parse(const std::string& line, LabKeyboardOffer& out) {
        LabKeyboardOffer o;
        int nameAt = 0;
        if (std::sscanf(line.c_str(), "link %d %d %n", &o.intervalUnits, &o.mtu, &nameAt) != 2 || nameAt <= 0) return false;
        o.name = line.substr((size_t)nameAt, kLongestName);
        const bool printable = std::all_of(o.name.begin(), o.name.end(), [](char c) { return c >= 32 && c < 127; });
        if (o.intervalUnits < 6 || o.intervalUnits > 40 || o.mtu < 23 || o.mtu > 517 || o.name.empty() || !printable) return false;
        out = std::move(o);
        return true;
    }

private:
    static constexpr size_t kLongestName = 40;
};

class LabKeyboardDoor {
public:
    static constexpr int64_t kAnswersWithinMicros = 5000000;

    explicit LabKeyboardDoor(std::string switchPath = kLabKeyboardSwitch, uint16_t port = kLabKeyboardPort) : m_switch(std::move(switchPath)), m_port(port) {}
    ~LabKeyboardDoor() { shut(); }
    LabKeyboardDoor(const LabKeyboardDoor&) = delete;
    LabKeyboardDoor& operator=(const LabKeyboardDoor&) = delete;

    bool isOpen() const { return m_listenFd >= 0; }

    bool followSwitch() {
        const bool wanted = access(m_switch.c_str(), F_OK) == 0;
        if (wanted == isOpen()) return isOpen();
        if (wanted) open();
        else shut();
        return isOpen();
    }

    uint16_t port() const {
        sockaddr_in at{};
        socklen_t n = sizeof at;
        return m_listenFd >= 0 && getsockname(m_listenFd, reinterpret_cast<sockaddr*>(&at), &n) == 0 ? ntohs(at.sin_port) : 0;
    }

    void appendPollFds(std::vector<pollfd>& fds) const {
        for (const int fd : { m_listenFd, m_callerFd }) if (fd >= 0) fds.push_back(pollfd{ fd, POLLIN, 0 });
    }

    template <class Admit>
    void service(int64_t nowMicros, const std::string& token, Admit&& admit) {
        if (!isOpen()) return;
        const int fresh = accept4(m_listenFd, nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC);
        if (fresh >= 0) {
            turnAway();
            m_callerFd = fresh;
            m_callerSince = nowMicros;
        }
        if (m_callerFd < 0) return;
        if (nowMicros - m_callerSince > kAnswersWithinMicros) { turnAway(); return; }
        std::string line;
        while (readLine(line)) {
            if (!m_knowsToken) {
                if (token.empty() || !sameSecret(line, token)) { refuse("the token is wrong or none is set"); return; }
                m_knowsToken = true;
                continue;
            }
            LabKeyboardOffer offer;
            if (!LabKeyboardOffer::parse(line, offer)) { refuse("its link line makes no sense"); return; }
            const int noDelay = 1, fewPacketsAhead = 4096;
            setsockopt(m_callerFd, IPPROTO_TCP, TCP_NODELAY, &noDelay, sizeof noDelay);
            setsockopt(m_callerFd, SOL_SOCKET, SO_SNDBUF, &fewPacketsAhead, sizeof fewPacketsAhead);
            const int fd = std::exchange(m_callerFd, -1);
            forgetCaller();
            admit(fd, offer);
            return;
        }
    }

private:
    static constexpr size_t kLongestLine = 256;

    void open() {
        const int fd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
        if (fd < 0) return;
        const int yes = 1;
        setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
        sockaddr_in here{};
        here.sin_family = AF_INET;
        here.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        here.sin_port = htons(m_port);
        if (bind(fd, reinterpret_cast<const sockaddr*>(&here), sizeof here) != 0 || listen(fd, 1) != 0) {
            close(fd);
            return;
        }
        m_listenFd = fd;
        std::fprintf(stderr, "[lab-keyboard] open on 127.0.0.1:%u until %s is removed\n", port(), m_switch.c_str());
    }

    void shut() {
        turnAway();
        if (m_listenFd < 0) return;
        close(m_listenFd);
        m_listenFd = -1;
        std::fprintf(stderr, "[lab-keyboard] closed\n");
    }

    void refuse(const char* why) {
        std::fprintf(stderr, "[lab-keyboard] refused: %s\n", why);
        turnAway();
    }

    void turnAway() {
        if (m_callerFd >= 0) close(m_callerFd);
        m_callerFd = -1;
        forgetCaller();
    }

    void forgetCaller() {
        m_line.clear();
        m_knowsToken = false;
    }

    bool readLine(std::string& out) {
        char c = 0;
        for (;;) {
            const ssize_t got = recv(m_callerFd, &c, 1, MSG_DONTWAIT);
            if (got < 0) return false;
            if (got == 0 || m_line.size() >= kLongestLine) { turnAway(); return false; }
            if (c == '\n') break;
            m_line.push_back(c);
        }
        if (!m_line.empty() && m_line.back() == '\r') m_line.pop_back();
        out = std::exchange(m_line, {});
        return true;
    }

    std::string m_switch;
    uint16_t m_port;
    int m_listenFd = -1;
    int m_callerFd = -1;
    int64_t m_callerSince = 0;
    bool m_knowsToken = false;
    std::string m_line;
};

}

#endif
