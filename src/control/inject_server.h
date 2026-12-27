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
#include <cstring>
#include <ctime>
#include <string>
#include <utility>

namespace aloop {

class InjectServer {
public:
    static constexpr int kQuietSecondsBeforeAsking = 1;
    static constexpr int kSecondsBetweenQuestions = 1;
    static constexpr int kUnansweredQuestions = 2;
    static constexpr int kSecondsBetweenRefusalLines = 10;

    using NeedsToken = bool (*)(int);
    static bool byTheInterfaceItCameOn(int fd) { return connectionNeedsToken(fd); }

    explicit InjectServer(NeedsToken needsToken = byTheInterfaceItCameOn) : needsToken_(needsToken) {}
    InjectServer(const InjectServer&) = delete;
    InjectServer& operator=(const InjectServer&) = delete;
    ~InjectServer() {
        hangUp();
        turnAwayTheNewcomer();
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
    int newcomer() const { return newcomer_; }

    template <class Token, class Opened, class Gone, class Pass>
    void service(short listenerEvents, short clientEvents, short newcomerEvents, Token&& currentToken, Opened&& opened, Gone&& gone, Pass&& pass) {
        const int clientBefore = client_, newcomerBefore = newcomer_;
        if (listenerEvents & POLLIN) takeTheNewest(currentToken, opened, gone);
        if (client_ >= 0 && client_ == clientBefore && (clientEvents & (POLLIN | POLLHUP | POLLERR))) hear(gone, pass);
        if (newcomer_ >= 0 && newcomer_ == newcomerBefore && (newcomerEvents & (POLLIN | POLLHUP | POLLERR))) hearTheNewcomer(opened, gone, pass);
    }

private:
    template <class Token, class Opened, class Gone>
    void takeTheNewest(Token&& currentToken, Opened&& opened, Gone&& gone) {
        const int fd = accept4(listener_, nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC);
        if (fd < 0) return;
        InjectGate gate;
        gate.reset(needsToken_(fd), currentToken());
        if (gate.verdict() == InjectGate::Verdict::Refused) {
            refused("no [remote] token is configured");
            close(fd);
            return;
        }
        noticeWhenItVanishes(fd);
        if (client_ >= 0 && gate_.verdict() == InjectGate::Verdict::Open && gate.verdict() == InjectGate::Verdict::Waiting) {
            turnAwayTheNewcomer();
            newcomer_ = fd;
            newcomerGate_ = gate;
            return;
        }
        replaceTheClient(fd, gate, opened, gone);
    }

    template <class Opened, class Gone>
    void replaceTheClient(int fd, const InjectGate& gate, Opened&& opened, Gone&& gone) {
        if (client_ >= 0) {
            hangUp();
            gone();
        }
        client_ = fd;
        gate_ = gate;
        opened();
    }

    template <class Opened, class Gone, class Pass>
    void hearTheNewcomer(Opened&& opened, Gone&& gone, Pass&& pass) {
        uint8_t bytes[64], after[sizeof bytes];
        size_t kept = 0;
        const ssize_t got = read(newcomer_, bytes, sizeof bytes);
        if (got < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) return;
        if (got > 0) {
            const InjectGate::Verdict verdict = newcomerGate_.feed(bytes, (size_t)got, [&](const uint8_t* rest, size_t n) {
                std::memcpy(after, rest, n);
                kept = n;
            });
            if (verdict == InjectGate::Verdict::Waiting) return;
            if (verdict == InjectGate::Verdict::Open) {
                replaceTheClient(std::exchange(newcomer_, -1), newcomerGate_, opened, gone);
                if (kept) pass(after, kept);
                return;
            }
            refused("wrong [remote] token");
        }
        turnAwayTheNewcomer();
    }

    void refused(const char* why) {
        timespec now{};
        clock_gettime(CLOCK_MONOTONIC, &now);
        if (saidAt_ && now.tv_sec - saidAt_ < kSecondsBetweenRefusalLines) {
            unsaid_++;
            return;
        }
        fprintf(stderr, "[midi] tcp/9401 connection over Wi-Fi refused: %s (%u more since the last such line)\n", why, unsaid_);
        saidAt_ = now.tv_sec ? now.tv_sec : 1;
        unsaid_ = 0;
    }

    template <class Gone, class Pass>
    void hear(Gone&& gone, Pass&& pass) {
        uint8_t bytes[64];
        const ssize_t got = read(client_, bytes, sizeof bytes);
        if (got < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) return;
        if (got > 0) {
            if (gate_.feed(bytes, (size_t)got, pass) != InjectGate::Verdict::Refused) return;
            refused("wrong [remote] token");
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

    void turnAwayTheNewcomer() {
        if (newcomer_ >= 0) close(newcomer_);
        newcomer_ = -1;
    }

    NeedsToken needsToken_;
    int listener_ = -1;
    int client_ = -1;
    int newcomer_ = -1;
    InjectGate gate_, newcomerGate_;
    time_t saidAt_ = 0;
    unsigned unsaid_ = 0;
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
