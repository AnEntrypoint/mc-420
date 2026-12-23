#pragma once

#include "bytes.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/epoll.h>
#include <sys/sendfile.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <utility>

namespace portal {

struct Segment {
    std::string bytes;
    size_t sent = 0;
    int file = -1;
    off_t at = 0;
    size_t left = 0;
};

struct Request {
    std::string method, target, path;
    std::map<std::string, std::string> query, headers;
    const std::string& header(const std::string& name) const {
        static const std::string none;
        const auto it = headers.find(name);
        return it == headers.end() ? none : it->second;
    }
    const std::string& param(const std::string& name) const {
        static const std::string none;
        const auto it = query.find(name);
        return it == query.end() ? none : it->second;
    }
};

inline std::string percentDecoded(std::string_view s) {
    std::string out;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '%' && i + 2 < s.size() && isxdigit((unsigned char)s[i + 1]) && isxdigit((unsigned char)s[i + 2])) {
            out += (char)strtol(std::string(s.substr(i + 1, 2)).c_str(), nullptr, 16);
            i += 2;
        } else out += s[i] == '+' ? ' ' : s[i];
    }
    return out;
}

inline bool parseRequest(std::string_view head, Request& r) {
    const size_t lineEnd = head.find("\r\n");
    const std::string_view line = head.substr(0, lineEnd);
    const size_t a = line.find(' '), b = line.rfind(' ');
    if (a == std::string_view::npos || b <= a || line.substr(b + 1).substr(0, 7) != "HTTP/1.") return false;
    r.method = line.substr(0, a);
    r.target = line.substr(a + 1, b - a - 1);
    if (r.target.rfind("http://", 0) == 0) {
        const size_t slash = r.target.find('/', 7);
        r.target = slash == std::string::npos ? "/" : r.target.substr(slash);
    }
    const size_t q = r.target.find('?');
    r.path = percentDecoded(std::string_view(r.target).substr(0, q));
    if (r.path.empty() || r.path[0] != '/' || r.path.find('\0') != std::string::npos) return false;
    if (q != std::string::npos) {
        std::string_view rest = std::string_view(r.target).substr(q + 1);
        while (!rest.empty()) {
            const size_t amp = rest.find('&');
            const std::string_view one = rest.substr(0, amp);
            const size_t eq = one.find('=');
            r.query[percentDecoded(one.substr(0, eq))] = eq == std::string_view::npos ? "" : percentDecoded(one.substr(eq + 1));
            if (amp == std::string_view::npos) break;
            rest.remove_prefix(amp + 1);
        }
    }
    size_t at = lineEnd == std::string_view::npos ? head.size() : lineEnd + 2;
    while (at < head.size()) {
        size_t end = head.find("\r\n", at);
        if (end == std::string_view::npos) end = head.size();
        const std::string_view one = head.substr(at, end - at);
        const size_t colon = one.find(':');
        if (colon != std::string_view::npos) {
            std::string name(one.substr(0, colon));
            std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return (char)tolower(c); });
            r.headers[name] = trimmed(one.substr(colon + 1));
        }
        at = end + 2;
    }
    return true;
}

class Connection {
public:
    enum class Mode : uint8_t { Http, Upload, WebSocket };
    static constexpr size_t kMaxQueued = 1u << 20;

    Connection(int fd, uint32_t peer, uint32_t local) : fd_(fd), peer_(peer), local_(local), lastUsedUs(monotonicUs()) {
        const int on = 1;
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof on);
        setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &on, sizeof on);
        waitForAnswers(kWhileWatching);
    }
    ~Connection() {
        for (Segment& s : out_) if (s.file >= 0) close(s.file);
        close(fd_);
    }
    Connection(const Connection&) = delete;
    Connection& operator=(const Connection&) = delete;

    void somethingIsHeld(bool held) {
        if (held == held_) return;
        held_ = held;
        waitForAnswers(held ? kWhileHolding : kWhileWatching);
    }

    int fd() const { return fd_; }
    uint32_t peer() const { return peer_; }
    uint32_t local() const { return local_; }
    bool sending() const { return !out_.empty(); }
    size_t queued() const { return queued_; }

    void send(std::string bytes) {
        if (bytes.empty()) return;
        queued_ += bytes.size();
        Segment s;
        s.bytes = std::move(bytes);
        out_.push_back(std::move(s));
    }
    void sendFile(int file, off_t at, size_t length) {
        if (!length) { close(file); return; }
        Segment s;
        s.file = file; s.at = at; s.left = length;
        out_.push_back(std::move(s));
    }

    bool flush() {
        while (!out_.empty()) {
            Segment& s = out_.front();
            if (s.file >= 0) {
                const ssize_t put = sendfile(fd_, s.file, &s.at, std::min<size_t>(s.left, 1u << 18));
                if (put < 0) return errno == EAGAIN || errno == EINTR;
                if (put == 0) return false;
                s.left -= (size_t)put;
                if (s.left) continue;
                close(s.file);
            } else {
                const ssize_t put = ::send(fd_, s.bytes.data() + s.sent, s.bytes.size() - s.sent, MSG_NOSIGNAL | (out_.size() > 1 ? MSG_MORE : 0));
                if (put < 0) return errno == EAGAIN || errno == EINTR;
                s.sent += (size_t)put;
                queued_ -= (size_t)put;
                if (s.sent < s.bytes.size()) continue;
            }
            out_.pop_front();
        }
        return owesReply || !closeAfterSend;
    }

    std::string in;
    Mode mode = Mode::Http;
    bool closeAfterSend = false;
    bool peerFinished = false;
    bool owesReply = false;
    uint32_t awaited = EPOLLIN | EPOLLRDHUP;

    int uploadFile = -1;
    size_t uploadLeft = 0;
    std::function<void(Connection&, bool)> uploadDone;

private:
    struct Patience { int idleS, everyS, tries; unsigned unansweredMs; };
    static constexpr Patience kWhileWatching{ 20, 5, 3, 15000 };
    static constexpr Patience kWhileHolding{ 1, 1, 2, 3000 };

    void waitForAnswers(const Patience& p) {
        setsockopt(fd_, IPPROTO_TCP, TCP_KEEPIDLE, &p.idleS, sizeof p.idleS);
        setsockopt(fd_, IPPROTO_TCP, TCP_KEEPINTVL, &p.everyS, sizeof p.everyS);
        setsockopt(fd_, IPPROTO_TCP, TCP_KEEPCNT, &p.tries, sizeof p.tries);
        setsockopt(fd_, IPPROTO_TCP, TCP_USER_TIMEOUT, &p.unansweredMs, sizeof p.unansweredMs);
    }

    int fd_;
    uint32_t peer_, local_;
    bool held_ = false;

public:
    int64_t lastUsedUs;

private:
    size_t queued_ = 0;
    std::deque<Segment> out_;
};

inline const char* reasonOf(int status) {
    switch (status) {
        case 200: return "OK";
        case 204: return "No Content";
        case 206: return "Partial Content";
        case 302: return "Found";
        case 304: return "Not Modified";
        case 400: return "Bad Request";
        case 401: return "Unauthorized";
        case 403: return "Forbidden";
        case 404: return "Not Found";
        case 405: return "Method Not Allowed";
        case 413: return "Content Too Large";
        case 503: return "Service Unavailable";
        case 507: return "Insufficient Storage";
        default: return "Error";
    }
}

inline std::string headOf(int status, const std::string& type, size_t length, const std::string& extra = "") {
    std::string head = "HTTP/1.1 " + std::to_string(status) + " " + reasonOf(status) + "\r\n";
    if (!type.empty()) head += "Content-Type: " + type + "\r\n";
    if (status != 204 && status != 304) head += "Content-Length: " + std::to_string(length) + "\r\n";
    return head + "X-Content-Type-Options: nosniff\r\n" + extra + "\r\n";
}

inline void reply(Connection& c, int status, const std::string& type, const std::string& body, const std::string& extra = "") {
    std::string whole = headOf(status, type, body.size(), extra);
    if (status != 204 && status != 304) whole += body;
    c.send(std::move(whole));
}

inline std::string wsFrame(std::string_view payload, bool binary, uint8_t opcode = 0) {
    std::string f;
    f.reserve(payload.size() + 10);
    f += (char)(0x80 | (opcode ? opcode : binary ? 2 : 1));
    if (payload.size() < 126) f += (char)payload.size();
    else if (payload.size() < 65536) { f += (char)126; f += (char)(payload.size() >> 8); f += (char)payload.size(); }
    else { f += (char)127; for (int s = 56; s >= 0; s -= 8) f += (char)((uint64_t)payload.size() >> s); }
    f.append(payload);
    return f;
}

struct WsMessage { uint8_t opcode = 0; std::string payload; };

enum class WsParse : uint8_t { NeedMore, Message, Broken };

inline WsParse takeWsMessage(std::string& in, WsMessage& out, size_t cap) {
    if (in.size() < 2) return WsParse::NeedMore;
    const unsigned char* b = (const unsigned char*)in.data();
    const bool fin = b[0] & 0x80, masked = b[1] & 0x80;
    if (!fin || !masked || (b[0] & 0x70)) return WsParse::Broken;
    uint64_t length = b[1] & 0x7F;
    size_t at = 2;
    if (length == 126) { if (in.size() < 4) return WsParse::NeedMore; length = (uint64_t)b[2] << 8 | b[3]; at = 4; }
    else if (length == 127) { if (in.size() < 10) return WsParse::NeedMore; length = 0; for (int i = 2; i < 10; i++) length = length << 8 | b[i]; at = 10; }
    if (length > cap) return WsParse::Broken;
    if (in.size() < at + 4 + length) return WsParse::NeedMore;
    const unsigned char* mask = b + at;
    out.opcode = b[0] & 0x0F;
    out.payload.assign(in, at + 4, (size_t)length);
    for (size_t i = 0; i < out.payload.size(); i++) out.payload[i] ^= (char)mask[i & 3];
    in.erase(0, at + 4 + (size_t)length);
    return WsParse::Message;
}

}
