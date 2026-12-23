#ifndef ALOOP_INJECT_SERVER_H
#define ALOOP_INJECT_SERVER_H

#include "inject_gate.h"

#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <string>

namespace aloop {

class InjectServer {
public:
    static constexpr int kQuietSecondsBeforeAsking = 1;
    static constexpr int kSecondsBetweenQuestions = 1;
    static constexpr int kUnansweredQuestions = 2;

    InjectServer() = default;
    InjectServer(const InjectServer&) = delete;
    InjectServer& operator=(const InjectServer&) = delete;
    ~InjectServer() {
        hangUp();
        if (listener_ >= 0) close(listener_);
    }

    bool listenOn(uint16_t port) {
        const int fd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
        if (fd < 0) return false;
        const int yes = 1;
        setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
        sockaddr_in at{};
        at.sin_family = AF_INET;
        at.sin_addr.s_addr = htonl(INADDR_ANY);
        at.sin_port = htons(port);
        if (bind(fd, (sockaddr*)&at, sizeof at) != 0 || listen(fd, 1) != 0) {
            close(fd);
            return false;
        }
        listener_ = fd;
        return true;
    }

    int listener() const { return listener_; }
    int client() const { return client_; }

    template <class Token, class Opened, class Gone, class Pass>
    void service(short listenerEvents, short clientEvents, Token&& currentToken, Opened&& opened, Gone&& gone, Pass&& pass) {
        const bool replaced = (listenerEvents & POLLIN) && takeTheNewest(currentToken, opened, gone);
        if (!replaced && client_ >= 0 && (clientEvents & (POLLIN | POLLHUP | POLLERR))) hear(gone, pass);
    }

private:
    template <class Token, class Opened, class Gone>
    bool takeTheNewest(Token&& currentToken, Opened&& opened, Gone&& gone) {
        const int fd = accept4(listener_, nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC);
        if (fd < 0) return false;
        if (client_ >= 0) {
            hangUp();
            gone();
        }
        noticeWhenItVanishes(fd);
        client_ = fd;
        gate_.reset(connectionNeedsToken(fd), currentToken());
        if (gate_.verdict() == InjectGate::Verdict::Refused) {
            fprintf(stderr, "[midi] tcp/9401 connection over Wi-Fi refused: no [remote] token is configured\n");
            hangUp();
            return true;
        }
        opened();
        return true;
    }

    template <class Gone, class Pass>
    void hear(Gone&& gone, Pass&& pass) {
        uint8_t bytes[64];
        const ssize_t got = read(client_, bytes, sizeof bytes);
        if (got < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) return;
        if (got > 0) {
            if (gate_.feed(bytes, (size_t)got, pass) != InjectGate::Verdict::Refused) return;
            fprintf(stderr, "[midi] tcp/9401 connection over Wi-Fi refused: wrong [remote] token\n");
        } else if (got < 0) {
            fprintf(stderr, "[midi] tcp/9401 client vanished (%s): what it held is let go\n", strerror(errno));
        }
        hangUp();
        gone();
    }

    static void noticeWhenItVanishes(int fd) {
        const int yes = 1;
        setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &yes, sizeof yes);
        setsockopt(fd, IPPROTO_TCP, TCP_KEEPIDLE, &kQuietSecondsBeforeAsking, sizeof kQuietSecondsBeforeAsking);
        setsockopt(fd, IPPROTO_TCP, TCP_KEEPINTVL, &kSecondsBetweenQuestions, sizeof kSecondsBetweenQuestions);
        setsockopt(fd, IPPROTO_TCP, TCP_KEEPCNT, &kUnansweredQuestions, sizeof kUnansweredQuestions);
    }

    void hangUp() {
        if (client_ >= 0) close(client_);
        client_ = -1;
    }

    int listener_ = -1;
    int client_ = -1;
    InjectGate gate_;
};

class HoldsOfASilentSender {
public:
    static constexpr unsigned kLetsGoAfterMs = 2000;

    void heard(unsigned nowMs) { heardAtMs_ = nowMs; }
    unsigned msUntilTheyEnd(unsigned nowMs) const {
        const unsigned silent = nowMs - heardAtMs_;
        return silent >= kLetsGoAfterMs ? 0 : kLetsGoAfterMs - silent;
    }

private:
    unsigned heardAtMs_ = 0;
};

}

#endif
