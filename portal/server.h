#pragma once

#include "drive.h"
#include "http.h"
#include "portal/keys_take.h"
#include "portal/portal_frame.h"
#include "sealed.h"
#include "store.h"

#include <netinet/in.h>
#include <sys/epoll.h>
#include <sys/socket.h>
#include <sys/timerfd.h>
#include <sys/un.h>

#include <algorithm>
#include <bitset>
#include <cmath>
#include <cstdio>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace portal {

using aloop::JsonValue;
using aloop::PortalApproval;
using aloop::PortalApprover;
using aloop::PortalFrame;
using aloop::PortalOp;

using aloop::isKeysTakeKey;

constexpr size_t kMidiKeys = 16 * 128;

struct Options {
    Places places;
    int port = 80;
    int statusPort = 4445;
    std::string restartSound = "rc-service aloop restart";
    std::string reboot = "reboot";
};

struct Asset { std::string type, file, tag; bool immutable = false; };

struct SettingRule { std::string section, type, apply; double low = -1e12, high = 1e12; std::vector<std::string> choices; };

struct Session {
    Connection* link = nullptr;
    std::string nonce = randomHex(16);
    std::string browser;
    std::unique_ptr<SealedBox> passwordBox;
    bool visible = false;
    bool monitor = false;
    bool haveMirror = false;
    PortalFrame mirror{};
    std::bitset<kMidiKeys> held;
    bool sustain = false;
};

struct Ticket { std::string kind, name, kit, browser; int slot = 0; int64_t untilUs = 0; };

class Server {
public:
    explicit Server(Options options) : options_(std::move(options)), documents_(options_.places, jobs_), drive_(options_.places) {
        loadAssets();
        loadRules();
        std::string text;
        aloop::readTextFile(options_.places.etc + "/aloop-board", text);
        board_ = trimmed(text);
        text.clear();
        aloop::readTextFile(options_.places.etc + "/hostname", text);
        name_ = trimmed(text);
        playingConf_ = documents_.confText();
    }

    bool start() {
        epoll_ = epoll_create1(EPOLL_CLOEXEC);
        listener_ = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
        const int on = 1;
        setsockopt(listener_, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
        sockaddr_in at{};
        at.sin_family = AF_INET;
        at.sin_port = htons((uint16_t)options_.port);
        if (bind(listener_, (sockaddr*)&at, sizeof at) != 0 || listen(listener_, 32) != 0) {
            fprintf(stderr, "[portal] cannot listen on tcp/%d: %s\n", options_.port, strerror(errno));
            return false;
        }
        timer_ = timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC);
        aloop_ = socket(AF_UNIX, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
        sockaddr_un self{};
        self.sun_family = AF_UNIX;
        bind(aloop_, (sockaddr*)&self, sizeof self.sun_family);
        status_ = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
        sockaddr_in instrument{};
        instrument.sin_family = AF_INET;
        instrument.sin_port = htons((uint16_t)options_.statusPort);
        instrument.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        connect(status_, (sockaddr*)&instrument, sizeof instrument);
        for (int fd : { listener_, timer_, aloop_, status_, jobs_.fd() }) watchFd(fd, EPOLLIN, EPOLL_CTL_ADD);
        mounts_ = open("/proc/self/mounts", O_RDONLY | O_CLOEXEC);
        if (mounts_ >= 0) watchFd(mounts_, EPOLLPRI, EPOLL_CTL_ADD);
        ask({ (uint8_t)PortalOp::ReleaseAll });
        followDrive();
        fprintf(stderr, "[portal] serving %zu files on tcp/%d, asleep until a browser connects\n", assets_.size(), options_.port);
        return true;
    }

    void run(const volatile bool& keep) {
        epoll_event ready[32];
        while (keep) {
            const int n = epoll_wait(epoll_, ready, 32, -1);
            for (int i = 0; i < n; i++) dispatch(ready[i].data.fd, ready[i].events);
            sweep();
        }
        ask({ (uint8_t)PortalOp::ReleaseAll });
    }

private:
    static constexpr size_t kMaxConnections = 64;
    static constexpr size_t kMaxRequestBytes = 16384;
    static constexpr size_t kMaxMessageBytes = 512 * 1024;
    static constexpr size_t kMaxSampleBytes = 12u << 20;
    static constexpr int64_t kFastTickNs = 33000000;
    static constexpr int64_t kSlowTickNs = 100000000;
    static constexpr int64_t kQuietAfterUs = 3000000;
    static constexpr int64_t kApprovalMs = 60000;
    static constexpr int64_t kTicketUs = 60000000;
    static constexpr int64_t kFirstAskWaitUs = 10000000;
    static constexpr int64_t kLongestAskWaitUs = 600000000;
    static constexpr int64_t kForgetRefusalsUs = 3600000000;
    static constexpr size_t kMostRefusals = 256;
    static constexpr int64_t kFreshFrameUs = 1000000;
    static constexpr int64_t kLongestGuessWaitS = 300;
    static constexpr const char* kTakeRuns = "a take is being recorded. Change the password when it has ended";
    static constexpr double kSteadyAnchorUs = 250.0;
    static constexpr const char* kSilent = "the instrument is not answering";

    void watchFd(int fd, uint32_t events, int op) {
        epoll_event e{};
        e.events = events;
        e.data.fd = fd;
        epoll_ctl(epoll_, op, fd, &e);
    }

    void dispatch(int fd, uint32_t events) {
        if (fd == listener_) return acceptAll();
        if (fd == timer_) return tick();
        if (fd == aloop_) return readAloop();
        if (fd == status_) return readStatus();
        if (fd == jobs_.fd()) return jobs_.collect();
        if (fd == mounts_) return followDrive();
        const auto it = connections_.find(fd);
        if (it == connections_.end()) return;
        Connection& c = *it->second;
        bool alive = !(events & (EPOLLERR | EPOLLHUP));
        if (alive && (events & (EPOLLIN | EPOLLRDHUP))) alive = readFrom(c);
        if (alive) alive = c.flush();
        if (alive && c.mode == Connection::Mode::Http && !c.sending() && (!c.in.empty() || c.peerFinished)) alive = takeRequests(c) && c.flush();
        if (!alive) return drop(fd);
        settleWrites(c);
    }

    void settleWrites(Connection& c) {
        const uint32_t awaited = (c.peerFinished ? 0u : (uint32_t)(EPOLLIN | EPOLLRDHUP)) | (c.sending() ? (uint32_t)EPOLLOUT : 0u);
        if (awaited == c.awaited) return;
        c.awaited = awaited;
        watchFd(c.fd(), awaited, EPOLL_CTL_MOD);
    }

    void push(Connection& c, std::string bytes) {
        c.send(std::move(bytes));
        if (!c.flush() || c.queued() > Connection::kMaxQueued) { dead_.insert(c.fd()); return; }
        settleWrites(c);
    }

    void sweep() {
        while (!dead_.empty()) {
            const std::set<int> gone = std::move(dead_);
            dead_.clear();
            for (int fd : gone) drop(fd);
        }
    }

    void drop(int fd) {
        const auto it = connections_.find(fd);
        if (it == connections_.end()) return;
        Connection& c = *it->second;
        if (c.mode == Connection::Mode::Upload && c.uploadFile >= 0) {
            close(c.uploadFile);
            c.uploadFile = -1;
            if (c.uploadDone) c.uploadDone(c, false);
        }
        const auto s = sessions_.find(fd);
        if (s != sessions_.end()) {
            releaseHeld(s->second);
            if (pairing_.session == fd) giveUpPairing();
            sessions_.erase(s);
            waitingStatus_.erase(std::remove_if(waitingStatus_.begin(), waitingStatus_.end(), [fd](const auto& w) { return w.first == fd; }), waitingStatus_.end());
        }
        epoll_ctl(epoll_, EPOLL_CTL_DEL, fd, nullptr);
        connections_.erase(it);
        armTimer();
    }

    void acceptAll() {
        for (;;) {
            sockaddr_in peer{}, local{};
            socklen_t peerLen = sizeof peer, localLen = sizeof local;
            const int fd = accept4(listener_, (sockaddr*)&peer, &peerLen, SOCK_NONBLOCK | SOCK_CLOEXEC);
            if (fd < 0) return;
            getsockname(fd, (sockaddr*)&local, &localLen);
            if (connections_.size() >= kMaxConnections && !evictOldest()) { close(fd); continue; }
            connections_[fd] = std::make_unique<Connection>(fd, peer.sin_addr.s_addr, local.sin_addr.s_addr);
            watchFd(fd, EPOLLIN | EPOLLRDHUP, EPOLL_CTL_ADD);
        }
    }

    bool isStranger(const Connection& c) const {
        if (c.mode == Connection::Mode::Upload || c.owesReply || c.fd() == pairing_.session) return false;
        const auto s = sessions_.find(c.fd());
        return s == sessions_.end() || s->second.browser.empty();
    }

    bool evictOldest() {
        int idle = -1, any = -1;
        for (const auto& [fd, c] : connections_) {
            if (!isStranger(*c)) continue;
            if (any < 0 || c->lastUsedUs < connections_[any]->lastUsedUs) any = fd;
            if (!c->sending() && (idle < 0 || c->lastUsedUs < connections_[idle]->lastUsedUs)) idle = fd;
        }
        const int oldest = idle < 0 ? any : idle;
        if (oldest < 0) return false;
        drop(oldest);
        return true;
    }

    bool readFrom(Connection& c) {
        char chunk[16384];
        bool ended = false;
        for (int round = 0; round < 16; round++) {
            const ssize_t got = recv(c.fd(), chunk, sizeof chunk, 0);
            if (got < 0) { if (errno == EAGAIN || errno == EINTR) break; return false; }
            if (got == 0) { ended = true; break; }
            c.lastUsedUs = monotonicUs();
            if (c.mode == Connection::Mode::Upload) { if (!takeUpload(c, chunk, (size_t)got)) return false; }
            else c.in.append(chunk, (size_t)got);
            if (c.in.size() > kMaxMessageBytes + kMaxRequestBytes) return false;
            if (got < (ssize_t)sizeof chunk) break;
        }
        if (ended) c.peerFinished = true;
        const bool understood = c.mode == Connection::Mode::WebSocket ? takeMessages(c) : takeRequests(c);
        if (!understood) return false;
        if (ended && c.mode == Connection::Mode::Upload) return false;
        if (ended && c.mode == Connection::Mode::WebSocket) c.closeAfterSend = true;
        return !ended || c.sending() || c.owesReply;
    }

    bool takeRequests(Connection& c) {
        while (c.mode == Connection::Mode::Http && !c.closeAfterSend) {
            if (c.sending() && !c.flush()) return false;
            if (c.sending()) return true;
            const size_t end = c.in.find("\r\n\r\n");
            if (end == std::string::npos) {
                if (c.peerFinished) c.closeAfterSend = true;
                return c.in.size() <= kMaxRequestBytes;
            }
            Request r;
            const bool good = parseRequest(std::string_view(c.in).substr(0, end), r);
            c.in.erase(0, end + 4);
            if (!good) { c.closeAfterSend = true; reply(c, 400, "text/plain", "bad request\n"); return true; }
            if (r.header("connection") == "close") c.closeAfterSend = true;
            handle(c, r);
        }
        if (c.mode == Connection::Mode::Upload && !c.in.empty()) {
            const std::string early = std::move(c.in);
            c.in.clear();
            return takeUpload(c, early.data(), early.size());
        }
        if (c.mode == Connection::Mode::WebSocket) return takeMessages(c);
        return true;
    }

    static std::string addressText(uint32_t address) {
        char text[INET_ADDRSTRLEN] = {};
        inet_ntop(AF_INET, &address, text, sizeof text);
        return text;
    }

    std::string homeOf(const Connection& c) const {
        return "http://" + addressText(c.local()) + (options_.port == 80 ? "" : ":" + std::to_string(options_.port)) + "/";
    }

    bool hostIsOurs(const Connection& c, const std::string& host) const {
        const std::string bare = host.substr(0, host.find(':'));
        return bare.empty() || bare == addressText(c.local()) || bare == "localhost" || bare == "mc420.lan" || bare == "mc420.local" || (!name_.empty() && (bare == name_ || bare == name_ + ".local" || bare == name_ + ".lan"));
    }

    struct Probe { const char* path; int status; const char* type; const char* body; };
    static const Probe* probeFor(const std::string& path) {
        static constexpr Probe kProbes[] = {
            { "/generate_204", 204, "", "" },
            { "/gen_204", 204, "", "" },
            { "/hotspot-detect.html", 200, "text/html", "<HTML><HEAD><TITLE>Success</TITLE></HEAD><BODY>Success</BODY></HTML>" },
            { "/library/test/success.html", 200, "text/html", "<HTML><HEAD><TITLE>Success</TITLE></HEAD><BODY>Success</BODY></HTML>" },
            { "/connecttest.txt", 200, "text/plain", "Microsoft Connect Test" },
            { "/ncsi.txt", 200, "text/plain", "Microsoft NCSI" },
            { "/success.txt", 200, "text/plain", "success\n" },
            { "/canonical.html", 200, "text/html", "<meta http-equiv=\"refresh\" content=\"0;url=https://support.mozilla.org/kb/captive-portal\"/>" },
            { "/check_network_status.txt", 200, "text/plain", "NetworkManager is online\n" },
        };
        for (const Probe& p : kProbes) if (path == p.path) return &p;
        return nullptr;
    }

    void handle(Connection& c, const Request& r) {
        const std::string noStore = "Cache-Control: no-store\r\n";
        const bool ours = hostIsOurs(c, r.header("host"));
        if (!ours) {
            const Probe* probe = probeFor(r.path);
            if (probe && accepted_.count(c.peer())) return reply(c, probe->status, probe->type, probe->body, noStore);
            return reply(c, 302, "text/html", "<a href=\"" + homeOf(c) + "\">MC-420</a>", "Location: " + homeOf(c) + "welcome\r\n" + noStore);
        }
        if (r.path == "/ws") return upgrade(c, r);
        if (r.method == "POST") {
            if (r.path == "/captive/continue") { accepted_.insert(c.peer()); return reply(c, 204, "", ""); }
            if (r.path == "/upload") return beginUpload(c, r);
            c.closeAfterSend = true;
            return reply(c, 404, "text/plain", "not found\n");
        }
        if (r.method != "GET" && r.method != "HEAD") { c.closeAfterSend = true; return reply(c, 405, "text/plain", "method not allowed\n"); }
        if (r.path == "/captive/state") return reply(c, 200, "application/json", accepted_.count(c.peer()) ? "{\"accepted\":true}" : "{\"accepted\":false}", noStore);
        if (r.path == "/download") return download(c, r);
        serveAsset(c, r);
    }

    void serveAsset(Connection& c, const Request& r) {
        auto it = assets_.find(r.path);
        if (it == assets_.end() && r.path.find('.') == std::string::npos) it = assets_.find("/");
        if (it == assets_.end()) return reply(c, 404, "text/plain", "not found\n");
        const Asset& a = it->second;
        std::string extra = std::string("Cache-Control: ") + (a.immutable ? "public, max-age=31536000, immutable" : "no-cache") + "\r\nETag: \"" + a.tag + "\"\r\nVary: Accept-Encoding\r\n";
        if (a.type.rfind("text/html", 0) == 0)
            extra += "Content-Security-Policy: default-src 'self'; script-src 'self' 'wasm-unsafe-eval'; style-src 'self' 'unsafe-inline'; img-src 'self' data: blob:; media-src 'self' data: blob:; connect-src 'self' ws:; frame-ancestors 'none'\r\nReferrer-Policy: no-referrer\r\n";
        if (r.header("if-none-match").find(a.tag) != std::string::npos) return reply(c, 304, a.type, "", extra);
        const std::string& accepts = r.header("accept-encoding");
        std::string path = options_.places.web + "/" + a.file, encoding;
        for (const auto& [name, suffix] : { std::pair<const char*, const char*>{ "br", ".br" }, { "gzip", ".gz" } }) {
            if (accepts.find(name) == std::string::npos || access((path + suffix).c_str(), R_OK) != 0) continue;
            path += suffix;
            encoding = name;
            break;
        }
        const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
        struct stat st{};
        if (fd < 0 || fstat(fd, &st) != 0) { if (fd >= 0) close(fd); return reply(c, 404, "text/plain", "not found\n"); }
        if (!encoding.empty()) extra += "Content-Encoding: " + encoding + "\r\n";
        c.send(headOf(200, a.type, (size_t)st.st_size, extra));
        if (r.method == "HEAD") close(fd); else c.sendFile(fd, 0, (size_t)st.st_size);
    }

    void upgrade(Connection& c, const Request& r) {
        const std::string& key = r.header("sec-websocket-key");
        const std::string& origin = r.header("origin");
        if (key.empty() || origin != "http://" + r.header("host")) { c.closeAfterSend = true; return reply(c, 403, "text/plain", "wrong origin\n"); }
        c.send("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: "
               + base64(sha1Raw(key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11")) + "\r\n\r\n");
        c.mode = Connection::Mode::WebSocket;
        Session& s = sessions_[c.fd()];
        s.link = &c;
        c.send(wsFrame("{\"ev\":\"hello\",\"nonce\":" + jsonText(s.nonce) + ",\"name\":" + jsonText(name_) + ",\"board\":" + jsonText(board_)
                       + ",\"build\":" + jsonText(buildTag_) + ",\"keeps\":" + (documents_.keepsAcrossPower() ? "true" : "false") + "}", false));
    }

    bool takeMessages(Connection& c) {
        for (;;) {
            if (c.queued() > Connection::kMaxQueued && (!c.flush() || c.queued() > Connection::kMaxQueued)) return false;
            WsMessage m;
            const WsParse got = takeWsMessage(c.in, m, kMaxMessageBytes);
            if (got == WsParse::NeedMore) return true;
            if (got == WsParse::Broken || m.opcode == 8) return false;
            if (m.opcode == 9) { c.send(wsFrame(m.payload, true, 10)); continue; }
            const auto it = sessions_.find(c.fd());
            if (it == sessions_.end()) return false;
            if (m.opcode == 2) takeBinary(it->second, m.payload);
            else if (m.opcode == 1) takeCall(it->second, m.payload);
        }
    }

    enum : uint8_t { kFullFrame = 0, kFrameDelta = 1, kClock = 2, kMidi = 3, kDial = 4, kMidiEvents = 5 };

    void takeBinary(Session& s, const std::string& m) {
        if (m.empty()) return;
        const uint8_t kind = (uint8_t)m[0];
        if (kind == kClock && m.size() == 9) {
            const int64_t now = monotonicUs();
            std::string back = m;
            back.append((const char*)&now, sizeof now);
            s.link->send(wsFrame(back, true));
            return;
        }
        if (s.browser.empty()) return;
        lastTouchUs_ = monotonicUs();
        if (kind == kMidi) {
            std::string out(1, (char)PortalOp::Midi);
            for (size_t i = 1; i + 3 <= m.size() && out.size() < 480; i += 3) passMidi(s, m.data() + i, out);
            if (out.size() > 1) askRaw(out);
            s.link->somethingIsHeld(s.sustain || s.held.any());
        } else if (kind == kDial && m.size() == 4) {
            std::string out = m;
            out[0] = (char)PortalOp::Dial;
            askRaw(out);
        }
        if (slowTick_) armTimer();
    }

    void passMidi(Session& s, const char* bytes, std::string& out) {
        const uint8_t type = (uint8_t)bytes[0] & 0xF0, channel = (uint8_t)bytes[0] & 0x0F, number = (uint8_t)bytes[1] & 0x7F, value = (uint8_t)bytes[2] & 0x7F;
        if (channel > 1 && !isKeysTakeKey(channel, number)) return;
        if (type == 0xB0) {
            if (number == 64) {
                const bool down = value >= 64;
                if (down == s.sustain) return;
                s.sustain = down;
                sustainHolders_ += down ? 1 : -1;
                if (sustainHolders_ != (down ? 1 : 0)) return;
            }
            out.append(bytes, 3);
            return;
        }
        if (type != 0x90 && type != 0x80) return;
        const bool on = type == 0x90 && value > 0;
        const size_t key = (size_t)channel << 7 | number;
        if (on == s.held.test(key)) return;
        s.held.set(key, on);
        holders_[key] = (uint8_t)(holders_[key] + (on ? 1 : -1));
        if (holders_[key] == (on ? 1 : 0)) out.append(bytes, 3);
    }

    void releaseHeld(Session& s) {
        std::string out(1, (char)PortalOp::Midi);
        for (size_t key = 0; key < kMidiKeys; key++) {
            if (!s.held.test(key)) continue;
            const char off[3] = { (char)(0x80 | key >> 7), (char)(key & 127), 0 };
            passMidi(s, off, out);
        }
        if (s.sustain) { const char up[3] = { (char)0xB0, 64, 0 }; passMidi(s, up, out); }
        if (out.size() > 1) askRaw(out);
        s.link->somethingIsHeld(false);
    }

    void ask(std::vector<uint8_t> bytes) { askRaw(std::string(bytes.begin(), bytes.end())); }
    bool askRaw(const std::string& bytes) {
        sockaddr_un at{};
        at.sun_family = AF_UNIX;
        const std::string path = options_.places.run + "/portal.sock";
        if (path.size() >= sizeof at.sun_path) return false;
        memcpy(at.sun_path, path.c_str(), path.size() + 1);
        return sendto(aloop_, bytes.data(), bytes.size(), 0, (sockaddr*)&at, sizeof at) == (ssize_t)bytes.size();
    }

    void armTimer() {
        bool wanted = false;
        for (const auto& [fd, s] : sessions_) wanted = wanted || s.visible;
        const bool slow = monotonicUs() - std::max(lastTouchUs_, lastChangeUs_) > kQuietAfterUs;
        if (wanted == ticking_ && (!wanted || slow == slowTick_)) return;
        ticking_ = wanted;
        slowTick_ = slow;
        itimerspec every{};
        if (wanted) every.it_interval.tv_nsec = every.it_value.tv_nsec = slow ? kSlowTickNs : kFastTickNs;
        timerfd_settime(timer_, 0, &every, nullptr);
    }

    void tick() {
        uint64_t expirations = 0;
        const ssize_t got = read(timer_, &expirations, sizeof expirations);
        (void)got;
        const bool sent = askFrame();
        unanswered_ = sent && unanswered_ < 5 ? unanswered_ + 1 : sent ? unanswered_ : 5;
        if (unanswered_ >= 5 && online_) {
            online_ = false;
            cancelPairing();
            for (Waiting* w : { &waitingSelfTest_, &waitingCounters_ }) tellWaiting(*w, false, kSilent);
            tellAll("{\"ev\":\"sound\",\"online\":false}");
        }
        armTimer();
    }

    bool askFrame() {
        bool monitor = false;
        for (const auto& [fd, s] : sessions_) monitor = monitor || (s.visible && s.monitor);
        return askRaw(std::string{ (char)PortalOp::Frame, (char)(monitor ? 1 : 0) });
    }

    void readAloop() {
        char datagram[aloop::kPortalDatagramMax];
        for (;;) {
            const ssize_t got = recv(aloop_, datagram, sizeof datagram, 0);
            if (got < 0) return;
            if (got > 0 && datagram[0] == (char)PortalOp::Keyboards) { takeKeyboards(waitingKeyboards_, datagram + 1, (size_t)got - 1); continue; }
            if (got > 0 && datagram[0] == (char)PortalOp::Nearby) { takeKeyboards(waitingNearby_, datagram + 1, (size_t)got - 1); continue; }
            if (got > 0 && datagram[0] == (char)PortalOp::SelfTest) { tellWaiting(waitingSelfTest_, true, std::string(datagram + 1, (size_t)got - 1)); continue; }
            if (got > 0 && datagram[0] == (char)PortalOp::Counters) { tellWaiting(waitingCounters_, true, std::string(datagram + 1, (size_t)got - 1)); continue; }
            PortalFrame f;
            if ((size_t)got < sizeof f + 1) continue;
            memcpy(&f, datagram, sizeof f);
            if (f.magic != aloop::kPortalMagic || f.version != aloop::kPortalVersion || f.size != sizeof f) continue;
            unanswered_ = 0;
            lastFrameUs_ = monotonicUs();
            if (!online_) { online_ = true; tellAll("{\"ev\":\"sound\",\"online\":true}"); }
            steady(f);
            watchApproval(f);
            sendFrames(f);
            if (datagram[sizeof f]) sendEvents(std::string_view(datagram + sizeof f + 1, (size_t)got - sizeof f - 1));
        }
    }

    void steady(PortalFrame& f) {
        const PortalFrame& was = last_;
        const uint32_t valid = aloop::kPortalTimelineValid;
        if ((f.flags & valid) && (was.flags & valid) && std::fabs(f.bpm - was.bpm) < 1e-4) {
            const double expected = was.anchorBeat + (double)(f.anchorUs - was.anchorUs) * was.bpm / 60e6;
            if (std::fabs(expected - f.anchorBeat) * 60e6 / f.bpm < kSteadyAnchorUs) {
                f.anchorUs = was.anchorUs;
                f.anchorBeat = was.anchorBeat;
                f.bpm = was.bpm;
            }
        }
        if (f.phraseBeats > 0 && f.phraseBeats == was.phraseBeats) {
            const double apart = std::fabs(std::remainder(f.phraseStartBeat - was.phraseStartBeat, (double)f.phraseBeats));
            if (apart < 0.004) f.phraseStartBeat = was.phraseStartBeat;
        }
        for (int i = 0; i < aloop::kPortalLoopers; i++) {
            const int length = f.looper[i].beatsX64;
            if (length && length == was.looper[i].beatsX64 && std::abs(std::remainder((double)f.looper[i].phaseStartX64 - was.looper[i].phaseStartX64, (double)length)) <= 1.0)
                f.looper[i].phaseStartX64 = was.looper[i].phaseStartX64;
        }
        if (std::fabs(f.outputLatencyUs - was.outputLatencyUs) < 300.0f) f.outputLatencyUs = was.outputLatencyUs;
        if (std::abs((int)f.roundTripSamples - (int)was.roundTripSamples) < 16) f.roundTripSamples = was.roundTripSamples;
        if (f.nowUs - slowFieldsUs_ < 500000) {
            memcpy(f.coreBusy, was.coreBusy, sizeof f.coreBusy);
            f.synthLoad = was.synthLoad;
            f.poolFree = was.poolFree;
        } else slowFieldsUs_ = f.nowUs;
        if (memcmp((const char*)&f + kDeltaFrom, (const char*)&was + kDeltaFrom, sizeof f - kDeltaFrom) != 0) lastChangeUs_ = monotonicUs();
        last_ = f;
    }

    static constexpr size_t kDeltaFrom = offsetof(PortalFrame, anchorUs);

    static std::string deltaBetween(const PortalFrame& was, const PortalFrame& now) {
        const char* a = (const char*)&was;
        const char* b = (const char*)&now;
        std::string out(1, (char)kFrameDelta);
        size_t at = kDeltaFrom;
        while (at < sizeof now) {
            if (a[at] == b[at]) { at++; continue; }
            size_t end = at + 1, last = at;
            while (end < sizeof now && end - last <= 3 && end - at < 255) { if (a[end] != b[end]) last = end; end++; }
            const size_t length = last - at + 1;
            out += (char)(at & 255);
            out += (char)(at >> 8);
            out += (char)length;
            out.append(b + at, length);
            at = last + 1;
        }
        return out;
    }

    void sendFrames(const PortalFrame& f) {
        for (auto& [fd, s] : sessions_) {
            if (!s.visible || s.link->queued() > 0) continue;
            if (!s.haveMirror) {
                push(*s.link, wsFrame(std::string(1, (char)kFullFrame) + std::string((const char*)&f, sizeof f), true));
                s.haveMirror = true;
            } else {
                const std::string delta = deltaBetween(s.mirror, f);
                if (delta.size() == 1) continue;
                push(*s.link, wsFrame(delta, true));
            }
            s.mirror = f;
        }
    }

    void sendEvents(std::string_view events) {
        const std::string message = wsFrame(std::string(1, (char)kMidiEvents) + std::string(events), true);
        for (auto& [fd, s] : sessions_) if (s.visible && s.monitor && !s.browser.empty()) push(*s.link, message);
    }

    void tell(Session& s, const std::string& json) { push(*s.link, wsFrame(json, false)); }
    void tellAll(const std::string& json) { for (auto& [fd, s] : sessions_) tell(s, json); }
    void tellPaired(const std::string& json) { for (auto& [fd, s] : sessions_) if (!s.browser.empty()) tell(s, json); }

    void takeCall(Session& s, const std::string& text) {
        JsonValue call;
        if (!JsonValue::parse(text, call) || call["m"].kind != JsonValue::Kind::String) return;
        const int fd = s.link->fd();
        const double id = call["id"].number(0);
        const std::string& method = call["m"].str;
        const JsonValue& p = call["p"];
        auto answer = [this, fd, id](bool ok, const std::string& json) {
            const auto it = sessions_.find(fd);
            if (it != sessions_.end()) tell(it->second, "{\"id\":" + aloop::jsonNumber(id) + (ok ? ",\"r\":" + (json.empty() ? std::string("null") : json) : ",\"e\":" + jsonText(json)) + "}");
        };
        using Handler = void (Server::*)(Session&, const JsonValue&, const Answer&);
        struct Entry { const char* name; bool open; Handler run; };
        static constexpr Entry kCalls[] = {
            { "auth", true, &Server::callAuth },
            { "pair", true, &Server::callPair },
            { "pair.cancel", true, &Server::callPairCancel },
            { "view", true, &Server::callView },
            { "status", true, &Server::callStatus },
            { "access.list", false, &Server::callAccessList },
            { "access.token.new", false, &Server::callAccessNewToken },
            { "access.revoke", false, &Server::callAccessRevoke },
            { "password.begin", false, &Server::callPasswordBegin },
            { "password.set", false, &Server::callPasswordSet },
            { "password.reset", false, &Server::callPasswordReset },
            { "settings.get", false, &Server::callSettingsGet },
            { "settings.set", false, &Server::callSettingsSet },
            { "sound.restart", false, &Server::callSoundRestart },
            { "device.reboot", false, &Server::callReboot },
            { "audio.list", false, &Server::callAudioList },
            { "audio.set", false, &Server::callAudioSet },
            { "map.get", false, &Server::callMapGet },
            { "map.set", false, &Server::callMapSet },
            { "layouts.get", false, &Server::callLayoutsGet },
            { "layouts.set", false, &Server::callLayoutsSet },
            { "drive.list", false, &Server::callDriveList },
            { "drive.title", false, &Server::callDriveTitle },
            { "drive.delete", false, &Server::callDriveDelete },
            { "kits.list", false, &Server::callKitsList },
            { "kits.title", false, &Server::callKitTitle },
            { "kits.reset", false, &Server::callKitReset },
            { "ticket", false, &Server::callTicket },
            { "history", false, &Server::callHistory },
            { "undo", false, &Server::callUndo },
            { "backup.get", false, &Server::callBackupGet },
            { "backup.set", false, &Server::callBackupSet },
            { "bluetooth", false, &Server::callBluetooth },
            { "bluetooth.list", false, &Server::callKeyboards },
            { "bluetooth.nearby", false, &Server::callNearby },
            { "selftest.get", true, &Server::callSelfTest },
            { "selftest.start", false, &Server::callSelfTestStart },
            { "selftest.stop", false, &Server::callSelfTestStop },
            { "selftest.answer", false, &Server::callSelfTestAnswer },
            { "counters.get", true, &Server::callCounters },
        };
        for (const Entry& e : kCalls) {
            if (method != e.name) continue;
            if (!e.open && s.browser.empty()) return answer(false, "pair this browser first");
            return (this->*e.run)(s, p, answer);
        }
        answer(false, "unknown call " + method);
    }

    using Answer = std::function<void(bool, const std::string&)>;
    using Waiting = std::vector<std::pair<int, Answer>>;

    std::map<std::string, std::vector<std::string>> browsers() const {
        std::map<std::string, std::vector<std::string>> rows;
        for (const std::string& line : linesOf(documents_.access())) {
            const size_t a = line.find('\t'), b = a == std::string::npos ? a : line.find('\t', a + 1);
            if (b != std::string::npos) rows[line.substr(0, a)] = { line.substr(a + 1, b - a - 1), line.substr(b + 1) };
        }
        return rows;
    }

    void callAuth(Session& s, const JsonValue& p, const Answer& answer) {
        const auto rows = browsers();
        const auto row = rows.find(p["id"].str);
        const bool good = row != rows.end() && sameBytes(hmacHex(row->second[0], s.nonce), p["mac"].str);
        s.nonce = randomHex(16);
        if (!good) return answer(false, s.nonce);
        s.browser = row->first;
        answer(true, "{\"name\":" + jsonText(row->second[1]) + ",\"stale\":" + (soundIsStale() ? "true" : "false") + "}");
    }

    struct Pairing { int session = -1; uint8_t serial = 0; std::function<void(Session&)> approved; Answer answer; uint32_t asker = 0; };
    struct Unapproved { int times = 0; int64_t notBeforeUs = 0; };

    void cancelPairing() {
        if (pairing_.session < 0) return;
        pairing_ = Pairing{ -1, pairing_.serial, {}, {} };
        ask({ (uint8_t)PortalOp::CancelApproval });
    }

    void callPair(Session& s, const JsonValue& p, const Answer& answer) {
        if (approvalIsBusy(s, answer)) return;
        std::string name = clipped(trimmed(p["name"].str), 60);
        std::replace_if(name.begin(), name.end(), [](unsigned char c) { return c < 0x20; }, ' ');
        if (name.empty()) name = "Browser";
        if (documents_.access().empty()) {
            if (!controllersJustCounted()) { askFrame(); return answer(false, "the instrument is still looking for controllers. Try again"); }
            if (last_.controllers == 0) return admit(s, name, answer);
        }
        if (pairing_.session == s.link->fd()) giveUpPairing();
        const uint32_t peer = s.link->peer();
        const auto before = unapproved_.find(peer);
        const int64_t wait = before == unapproved_.end() ? 0 : before->second.notBeforeUs - monotonicUs();
        if (wait > 0) return answer(false, "nobody approved the last requests from here. Ask again in " + std::to_string((wait + 999999) / 1000000) + " s");
        askForApproval(s, PortalApprover::PageOrHand, [this, name, peer, answer](Session& approved) { unapproved_.erase(peer); admit(approved, name, answer); }, answer);
        pairing_.asker = peer;
    }

    bool controllersJustCounted() const { return (last_.flags & aloop::kPortalControllersCounted) && monotonicUs() - lastFrameUs_ < kFreshFrameUs; }

    bool approvalIsBusy(const Session& s, const Answer& answer) const {
        if (!online_) { answer(false, "the instrument is not answering yet"); return true; }
        if (pairing_.session < 0 || pairing_.session == s.link->fd()) return false;
        answer(false, "another browser is asking right now");
        return true;
    }

    void askForApproval(Session& s, PortalApprover approver, std::function<void(Session&)> approved, const Answer& answer) {
        const std::string raw = rawOfHex(randomHex(1));
        uint8_t notes[3] = {};
        for (int i = 0; i < 3; i++) notes[i] = (uint8_t)(((unsigned char)raw[0] + i) % 12);
        const uint8_t serial = (uint8_t)(pairing_.serial + 1);
        pairing_ = Pairing{ s.link->fd(), serial, std::move(approved), answer };
        std::string request{ (char)PortalOp::AskApproval, (char)serial, (char)notes[0], (char)notes[1], (char)notes[2] };
        const uint32_t forMs = (uint32_t)kApprovalMs;
        request.append((const char*)&forMs, sizeof forMs);
        request += (char)approver;
        askRaw(request);
        tell(s, "{\"ev\":\"approve\",\"notes\":[" + std::to_string(notes[0]) + "," + std::to_string(notes[1]) + "," + std::to_string(notes[2]) + "],\"seconds\":" + std::to_string(kApprovalMs / 1000) + "}");
    }

    void callPairCancel(Session& s, const JsonValue&, const Answer& answer) {
        if (pairing_.session == s.link->fd()) giveUpPairing();
        answer(true, "");
    }

    void giveUpPairing() {
        if (pairing_.asker) countUnapproved(pairing_.asker);
        cancelPairing();
    }

    void countUnapproved(uint32_t peer) {
        const int64_t now = monotonicUs();
        for (auto it = unapproved_.begin(); it != unapproved_.end();)
            if (now - it->second.notBeforeUs > kForgetRefusalsUs) it = unapproved_.erase(it);
            else ++it;
        if (unapproved_.size() >= kMostRefusals && !unapproved_.count(peer)) unapproved_.erase(unapproved_.begin());
        Unapproved& u = unapproved_[peer];
        u.times = std::min(u.times + 1, 16);
        u.notBeforeUs = now + (u.times < 2 ? 0 : std::min(kLongestAskWaitUs, kFirstAskWaitUs << (u.times - 2)));
    }

    void admit(Session& s, const std::string& name, const Answer& answer) {
        const std::string id = randomHex(6), token = randomHex(32);
        documents_.putAccess(documents_.access() + id + "\t" + token + "\t" + name + "\n");
        s.browser = id;
        fprintf(stderr, "[portal] paired \"%s\"\n", name.c_str());
        answer(true, "{\"id\":" + jsonText(id) + ",\"token\":" + jsonText(token) + ",\"name\":" + jsonText(name) + "}");
    }

    void watchApproval(const PortalFrame& f) {
        if (pairing_.session < 0 || f.approvalSerial != pairing_.serial) return;
        const PortalApproval state = (PortalApproval)f.approval;
        if (state != PortalApproval::Approved && state != PortalApproval::Expired) return;
        const Pairing done = pairing_;
        if (state == PortalApproval::Expired) giveUpPairing();
        else cancelPairing();
        const auto it = sessions_.find(done.session);
        if (it == sessions_.end()) return;
        if (state == PortalApproval::Approved) done.approved(it->second);
        else done.answer(false, "nobody approved it in time");
    }

    void callView(Session& s, const JsonValue& p, const Answer& answer) {
        s.visible = p["visible"].boolean();
        s.monitor = p["monitor"].boolean();
        if (!s.visible) { s.haveMirror = false; releaseHeld(s); }
        lastTouchUs_ = monotonicUs();
        armTimer();
        if (s.visible) askFrame();
        answer(true, online_ ? "{\"online\":true}" : "{\"online\":false}");
    }

    void callStatus(Session& s, const JsonValue&, const Answer& answer) {
        if (waitingStatus_.size() < 32) waitingStatus_.push_back({ s.link->fd(), answer });
        send(status_, "status", 6, 0);
    }

    void readStatus() {
        std::string json(16384, '\0');
        const ssize_t got = recv(status_, json.data(), json.size(), 0);
        const auto waiting = std::move(waitingStatus_);
        waitingStatus_.clear();
        if (got <= 0) { for (const auto& [fd, answer] : waiting) answer(false, "the instrument is not answering"); return; }
        json.resize((size_t)got);
        while (recv(status_, chunk_, sizeof chunk_, 0) > 0) {}
        for (const auto& [fd, answer] : waiting) answer(true, json);
    }

    void callAccessList(Session& s, const JsonValue&, const Answer& answer) {
        std::string out;
        for (const auto& [id, row] : browsers())
            out += (out.empty() ? "" : ",") + std::string("{\"id\":") + jsonText(id) + ",\"name\":" + jsonText(row[1]) + ",\"me\":" + (id == s.browser ? "true" : "false") + "}";
        static constexpr const char* kSetBy[] = { "device", "owner", "off" };
        answer(true, "{\"browsers\":[" + out + "],\"remoteToken\":" + jsonText(documents_.remoteToken()) + ",\"remoteTokenSetBy\":\"" + kSetBy[(int)documents_.remoteTokenChoice().kind] + "\",\"password\":{\"isDefault\":"
                     + (documents_.rootHash() == aloop::kPublishedRootHash ? "true" : "false") + ",\"lasts\":" + (documents_.passwordLasts() ? "true" : "false") + "}}");
    }

    bool takeRuns() const {
        return online_ && std::any_of(std::begin(last_.looper), std::end(last_.looper), [](const aloop::PortalLooper& l) { return l.state & aloop::kPortalLoopRecording; });
    }

    bool passwordMustWait(const Answer& answer) {
        const int64_t waitUs = guessAgainUs_ - monotonicUs();
        if (passwordBusy_) answer(false, "the password is being changed right now");
        else if (waitUs > 0) answer(false, "too many wrong passwords. Try again in " + std::to_string((waitUs + 999999) / 1000000) + " s");
        else return false;
        return true;
    }

    void callPasswordBegin(Session& s, const JsonValue&, const Answer& answer) {
        s.passwordBox = std::make_unique<SealedBox>();
        answer(true, "{\"key\":" + jsonText(s.passwordBox->shown()) + "}");
    }

    void callPasswordSet(Session& s, const JsonValue& p, const Answer& answer) {
        const std::unique_ptr<SealedBox> box = std::move(s.passwordBox);
        if (passwordMustWait(answer)) return;
        const auto rows = browsers();
        const auto row = rows.find(s.browser);
        std::string text;
        if (!box || row == rows.end() || !box->open(row->second[0], p["key"].str, p["box"].str, text)) return answer(false, "the password did not arrive whole. Try again");
        const size_t split = text.find('\n');
        if (split == std::string::npos) return answer(false, "the current password is missing");
        const std::string current = text.substr(0, split), next = text.substr(split + 1), reason = aloop::whyNotAPassword(next);
        if (!reason.empty()) return answer(false, reason);
        askFrame();
        passwordBusy_ = true;
        const auto hash = std::make_shared<std::string>();
        jobs_.run([current, next, before = documents_.rootHash(), hash] {
            if (current.size() <= aloop::kMostPasswordBytes && aloop::opensRootHash(current, before)) *hash = aloop::rootHashOf(next, randomHex(8));
        }, [this, hash, answer] {
            passwordBusy_ = false;
            if (hash->empty()) return refuseGuess(answer);
            wrongGuesses_ = 0;
            if (takeRuns()) return answer(false, kTakeRuns);
            passwordBusy_ = true;
            documents_.putPassword(*hash, [this, answer](bool good) { passwordChanged(good, answer); });
        });
    }

    void refuseGuess(const Answer& answer) {
        const int64_t seconds = std::min<int64_t>(int64_t{1} << std::min(wrongGuesses_++, 20), kLongestGuessWaitS);
        guessAgainUs_ = monotonicUs() + seconds * 1000000;
        answer(false, "that is not the current password. Try again in " + std::to_string(seconds) + " s");
    }

    void passwordChanged(bool good, const Answer& answer) {
        passwordBusy_ = false;
        if (!good) return answer(false, "the card could not be written, so the password is the same as before");
        answer(true, "");
        tellPaired("{\"ev\":\"access\"}");
    }

    void callPasswordReset(Session& s, const JsonValue&, const Answer& answer) {
        if (approvalIsBusy(s, answer)) return;
        if (last_.controllers == 0) return answer(false, "connect a controller to the MC-420 first: the reset is approved there by hand");
        if (passwordBusy_) return answer(false, "the password is being changed right now");
        askForApproval(s, PortalApprover::Hand, [this, answer](Session&) {
            if (passwordBusy_) return answer(false, "the password is being changed right now");
            if (takeRuns()) return answer(false, kTakeRuns);
            wrongGuesses_ = 0;
            guessAgainUs_ = 0;
            passwordBusy_ = true;
            documents_.resetPassword([this, answer](bool good) { passwordChanged(good, answer); });
        }, answer);
    }

    void callAccessNewToken(Session&, const JsonValue&, const Answer& answer) {
        if (documents_.remoteTokenChoice().kind != aloop::RemoteTokenChoice::Kind::Device) return answer(false, "the token is set in aloop.conf");
        if (!documents_.makeRemoteToken([answer](bool kept) { answer(true, kept ? "{\"kept\":true}" : "{\"kept\":false}"); })) answer(false, "the new token could not be written");
    }

    void callAccessRevoke(Session&, const JsonValue& p, const Answer& answer) {
        std::string kept;
        for (const auto& [id, row] : browsers()) if (id != p["id"].str) kept += id + "\t" + row[0] + "\t" + row[1] + "\n";
        documents_.putAccess(kept);
        answer(true, "");
        for (auto& [fd, other] : sessions_) if (other.browser == p["id"].str) { releaseHeld(other); other.browser.clear(); tell(other, "{\"ev\":\"revoked\"}"); }
    }

    bool soundIsStale() const {
        if (kitsStale_) return true;
        const Conf playing(playingConf_), wanted(documents_.confText());
        for (const auto& [key, rule] : rules_)
            if (rule.apply == "sound" && (playing.has(key) != wanted.has(key) || playing.get(key) != wanted.get(key))) return true;
        return false;
    }

    void callSettingsGet(Session&, const JsonValue&, const Answer& answer) {
        const Conf conf(documents_.confText());
        const auto changed = Documents::overrides(documents_.settings());
        std::string out;
        for (const auto& [key, rule] : rules_)
            out += (out.empty() ? "" : ",") + jsonText(key) + ":{\"value\":" + (conf.has(key) ? jsonText(conf.get(key)) : "null") + ",\"changed\":" + (changed.count(key) ? "true" : "false") + "}";
        answer(true, "{\"values\":{" + out + "},\"stale\":" + (soundIsStale() ? "true" : "false") + "}");
    }

    bool settingFits(const std::string& key, const std::string& value, std::string& why) const {
        const auto it = rules_.find(key);
        if (it == rules_.end()) { why = key + " is not a setting"; return false; }
        if (value.empty()) return true;
        const SettingRule& r = it->second;
        if (value.size() > 180 || value.find_first_of("\n\r\t") != std::string::npos) { why = key + " is too long"; return false; }
        if (r.type == "int" || r.type == "float") {
            char* end = nullptr;
            const double v = strtod(value.c_str(), &end);
            if (*end || !std::isfinite(v) || (r.type == "int" && v != std::floor(v))) { why = key + " needs a number"; return false; }
            if (v < r.low || v > r.high) { why = key + " must be between " + aloop::jsonNumber(r.low) + " and " + aloop::jsonNumber(r.high); return false; }
        } else if (!r.choices.empty() && std::find(r.choices.begin(), r.choices.end(), value) == r.choices.end()) { why = value + " is not a choice for " + key; return false; }
        return true;
    }

    bool storeSettings(const std::map<std::string, std::string>& values) {
        std::map<std::string, std::string> sections;
        for (const auto& [key, rule] : rules_) sections[key] = rule.section;
        if (!documents_.putSettings(values, sections)) return false;
        putInUse(values);
        return true;
    }

    template <class Settings> void putInUse(const Settings& changed) {
        const Conf conf(documents_.confText());
        for (const auto& [key, value] : changed) {
            const std::string& apply = rules_[key].apply;
            if (key == "midi_clock_lead_us") {
                const int32_t us = atoi(conf.get(key).c_str());
                askRaw(std::string(1, (char)PortalOp::ClockLead) + std::string((const char*)&us, sizeof us));
            }
            if (apply == "radio") jobs_.run([] { runTool({ "rc-service", "net-idle", "restart" }); });
        }
        tellPaired("{\"ev\":\"settings\",\"stale\":" + std::string(soundIsStale() ? "true" : "false") + "}");
    }

    void followDrive() {
        const Documents::FromDrive news = documents_.followDrive();
        if (!news.settings.empty()) putInUse(news.settings);
        if (!news.midimap) return;
        ask({ (uint8_t)PortalOp::ReloadMap });
        tellPaired("{\"ev\":\"map\"}");
    }

    void callSettingsSet(Session& s, const JsonValue& p, const Answer& answer) {
        std::map<std::string, std::string> values, before;
        const auto changed = Documents::overrides(documents_.settings());
        std::string why, label;
        for (const auto& [key, v] : p["values"].fields) {
            values[key] = v.kind == JsonValue::Kind::String ? trimmed(v.str) : "";
            if (!settingFits(key, values[key], why)) return answer(false, why);
            const auto was = changed.find(key);
            before[key] = was == changed.end() ? "" : was->second[1];
            label += (label.empty() ? "" : ", ") + key;
        }
        if (!p["label"].str.empty()) label = clipped(p["label"].str, 80);
        else label = "Changed " + label;
        if (values.empty() || !storeSettings(values)) return answer(false, "the settings could not be written");
        const int id = remember(s, label, [this, before] { return storeSettings(before); });
        answer(true, "{\"change\":" + std::to_string(id) + ",\"stale\":" + (soundIsStale() ? "true" : "false") + "}");
    }

    int remember(Session& s, const std::string& label, std::function<bool()> undo) {
        const auto rows = browsers();
        const auto row = rows.find(s.browser);
        const int id = documents_.remember(label, row == rows.end() ? "" : row->second[1], std::move(undo));
        tellPaired("{\"ev\":\"history\"}");
        return id;
    }

    void callSoundRestart(Session&, const JsonValue&, const Answer& answer) {
        kitsStale_ = false;
        playingConf_ = documents_.confText();
        const std::string command = options_.restartSound;
        jobs_.run([command] { runTool({ "sh", "-c", command }); }, [answer] { answer(true, ""); });
    }
    void callReboot(Session&, const JsonValue&, const Answer& answer) {
        const std::string command = options_.reboot;
        answer(true, "");
        jobs_.run([command] { sync(); runTool({ "sh", "-c", command }); });
    }

    void callAudioList(Session&, const JsonValue&, const Answer& answer) {
        std::string table, out;
        aloop::readTextFile(options_.places.etc + "/aloop-audio-setups.conf", table);
        for (const std::string& line : linesOf(table)) {
            std::vector<std::string> cell;
            size_t at = 0;
            for (;;) {
                const size_t bar = line.find('|', at);
                cell.push_back(line.substr(at, bar == std::string::npos ? bar : bar - at));
                if (bar == std::string::npos) break;
                at = bar + 1;
            }
            if (cell.size() < 10 || cell[0] == "name" || ("," + cell[1] + ",").find("," + board_ + ",") == std::string::npos) continue;
            out += (out.empty() ? "" : ",") + std::string("{\"name\":") + jsonText(cell[0]) + ",\"card\":" + jsonText(cell[4]) + ",\"hat\":" + jsonText(cell[5]) + ",\"capture\":" + jsonText(cell[6]) + ",\"playback\":" + jsonText(cell[7]) + ",\"rates\":" + jsonText(cell[9]) + "}";
        }
        std::string cards;
        aloop::readTextFile("/proc/asound/cards", cards);
        answer(true, "{\"chosen\":" + jsonText(documents_.audioSetup()) + ",\"cards\":" + jsonText(cards) + ",\"setups\":[" + out + "]}");
    }
    void callAudioSet(Session& s, const JsonValue& p, const Answer& answer) {
        const std::string name = p["name"].str, before = documents_.audioSetup();
        std::string table;
        aloop::readTextFile(options_.places.etc + "/aloop-audio-setups.conf", table);
        if (name.empty() || name.find_first_of("|\n") != std::string::npos || ("\n" + table).find("\n" + name + "|") == std::string::npos) return answer(false, "no such audio setup");
        documents_.putAudioSetup(name);
        remember(s, "Audio setup " + name, [this, before] { documents_.putAudioSetup(before); return true; });
        answer(true, "");
    }

    void callMapGet(Session&, const JsonValue&, const Answer& answer) { answer(true, jsonText(documents_.midimap())); }
    bool storeMap(const std::string& text) {
        if (!documents_.putMidimap(text)) return false;
        ask({ (uint8_t)PortalOp::ReloadMap });
        tellPaired("{\"ev\":\"map\"}");
        return true;
    }
    void callMapSet(Session& s, const JsonValue& p, const Answer& answer) {
        const std::string before = documents_.midimap(), text = p["text"].str;
        if (text.size() > 200000 || !storeMap(text)) return answer(false, "the map could not be written");
        const std::string label = p["label"].str.empty() ? "Controller map" : clipped(p["label"].str, 80);
        remember(s, label, [this, before] { return storeMap(before); });
        answer(true, "");
    }

    void callLayoutsGet(Session&, const JsonValue&, const Answer& answer) { answer(true, documents_.layouts().empty() ? "null" : jsonText(documents_.layouts())); }
    void callLayoutsSet(Session&, const JsonValue& p, const Answer& answer) {
        if (p["text"].str.size() > 200000) return answer(false, "too many layouts");
        documents_.putLayouts(p["text"].str);
        answer(true, "");
    }

    void callDriveList(Session&, const JsonValue&, const Answer& answer) { later([this] { return drive_.list(); }, answer); }
    void callKitsList(Session&, const JsonValue&, const Answer& answer) { later([this] { drive_.dropLegacyClaps(); return drive_.kits(); }, answer); }
    void later(std::function<std::string()> work, const Answer& answer) {
        auto result = std::make_shared<std::string>();
        jobs_.run([work = std::move(work), result] { *result = work(); }, [answer, result] { answer(!result->empty(), result->empty() ? "that did not work" : *result); });
    }
    void changeLater(Session& s, const std::string& label, std::function<bool()> work, std::function<bool()> undo, const Answer& answer) {
        auto ok = std::make_shared<bool>(false);
        const int fd = s.link->fd();
        jobs_.run([work = std::move(work), ok] { *ok = work(); }, [=, this] {
            const auto it = sessions_.find(fd);
            if (*ok && it != sessions_.end()) remember(it->second, label, undo);
            answer(*ok, *ok ? "" : "that did not work");
            if (*ok) tellPaired("{\"ev\":\"drive\"}");
        });
    }
    std::function<bool()> undoLater(std::function<bool()> work) {
        return [this, work = std::move(work)] { jobs_.run([work] { work(); }, [this] { tellPaired("{\"ev\":\"drive\"}"); }); return true; };
    }
    void callDriveTitle(Session& s, const JsonValue& p, const Answer& answer) {
        const std::string name = p["name"].str, title = clipped(trimmed(p["title"].str), 80);
        auto before = std::make_shared<std::string>();
        changeLater(s, "Renamed " + name + " to " + title, [=, this] { return drive_.retitle(name, title, *before); },
                    undoLater([=, this] { std::string unused; return drive_.retitle(name, *before, unused); }), answer);
    }
    void callDriveDelete(Session& s, const JsonValue& p, const Answer& answer) {
        const std::string name = p["name"].str;
        changeLater(s, "Deleted " + name, [=, this] { return drive_.discard(name); }, undoLater([=, this] { return drive_.bringBack(name); }), answer);
    }

    std::function<bool()> undoKit(const std::string& kit, std::shared_ptr<std::string> before) {
        return undoLater([=, this] { return drive_.putKitText(kit, *before); });
    }
    void callKitTitle(Session& s, const JsonValue& p, const Answer& answer) {
        const std::string kit = p["kit"].str, title = clipped(trimmed(p["title"].str), 40);
        auto before = std::make_shared<std::string>();
        changeLater(s, "Renamed the kit " + kit + " to " + title, [=, this] { return drive_.retitleKit(kit, title, *before); }, undoKit(kit, before), answer);
    }
    void callKitReset(Session& s, const JsonValue& p, const Answer& answer) {
        const std::string kit = p["kit"].str;
        auto before = std::make_shared<std::string>();
        changeLater(s, "Factory sounds in " + kit, [=, this] { const bool ok = drive_.resetKit(kit, *before); if (ok) kitsStale_ = true; return ok; }, undoKit(kit, before), [=, this](bool ok, const std::string& json) {
            answer(ok, json);
            if (ok) tellPaired("{\"ev\":\"settings\",\"stale\":true}");
        });
    }

    void callTicket(Session& s, const JsonValue& p, const Answer& answer) {
        const int64_t now = monotonicUs();
        for (auto it = tickets_.begin(); it != tickets_.end();) it = it->second.untilUs < now ? tickets_.erase(it) : std::next(it);
        if (tickets_.size() > 64) return answer(false, "too many transfers waiting");
        Ticket t{ p["kind"].str, p["name"].str, p["kit"].str, s.browser, (int)p["slot"].number(-1), now + kTicketUs };
        const std::string id = randomHex(16);
        tickets_[id] = t;
        answer(true, jsonText((t.kind == "sample" ? "/upload?t=" : "/download?t=") + id));
    }
    bool redeem(const std::string& id, Ticket& t) {
        const auto it = tickets_.find(id);
        if (it == tickets_.end() || it->second.untilUs < monotonicUs()) return false;
        t = it->second;
        tickets_.erase(it);
        return true;
    }

    void download(Connection& c, const Request& r) {
        Ticket t;
        if (!redeem(r.param("t"), t)) return reply(c, 401, "text/plain", "this link was used or is too old\n");
        const std::string path = drive_.downloadPath(t.kind, t.name);
        struct stat st{};
        if (path.empty() || stat(path.c_str(), &st) != 0) return reply(c, 404, "text/plain", "not found\n");
        std::string name = path.substr(path.rfind('/') + 1);
        std::replace_if(name.begin(), name.end(), [](unsigned char ch) { return ch < 0x20 || ch == '"' || ch == '\\'; }, '_');
        if (S_ISDIR(st.st_mode)) return replyTar(c, path, name);
        const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
        if (fd < 0) return reply(c, 404, "text/plain", "not found\n");
        c.send(headOf(200, "audio/wav", (size_t)st.st_size, "Content-Disposition: attachment; filename=\"" + name + "\"\r\nCache-Control: no-store\r\n"));
        c.sendFile(fd, 0, (size_t)st.st_size);
    }

    void beginUpload(Connection& c, const Request& r) {
        Ticket t;
        const size_t length = strtoul(r.header("content-length").c_str(), nullptr, 10);
        auto refuse = [&](int status, const char* why) { c.closeAfterSend = true; reply(c, status, "text/plain", why); };
        if (!redeem(r.param("t"), t) || t.kind != "sample") return refuse(401, "pair this browser first\n");
        if (!length || length > kMaxSampleBytes) return refuse(413, "a sample is at most 12 MB\n");
        const std::string path = options_.places.run + "/portal-upload-" + randomHex(6);
        c.uploadFile = open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
        if (c.uploadFile < 0) return refuse(507, "no room for the upload\n");
        c.uploadLeft = length;
        c.owesReply = true;
        c.mode = Connection::Mode::Upload;
        const int fd = c.fd();
        c.uploadDone = [=, this](Connection&, bool whole) {
            if (!whole) { unlink(path.c_str()); return; }
            auto ok = std::make_shared<bool>(false);
            auto before = std::make_shared<std::string>();
            jobs_.run([=, this] { *ok = looksLikeWav(path) && drive_.putSample(t.kit, t.slot, path, t.name, *before); unlink(path.c_str()); }, [=, this] {
                if (*ok) {
                    kitsStale_ = true;
                    documents_.remember("Sample " + t.name + " in " + t.kit, "", undoLater([=, this] { return drive_.putKitText(t.kit, *before); }));
                    tellPaired("{\"ev\":\"history\"}");
                    tellPaired("{\"ev\":\"settings\",\"stale\":true}");
                    tellPaired("{\"ev\":\"drive\"}");
                }
                const auto it = connections_.find(fd);
                if (it == connections_.end() || !it->second->owesReply) return;
                it->second->owesReply = false;
                std::string whole = *ok ? headOf(204, "", 0) : headOf(400, "text/plain", 30) + "that is not a usable WAV file\n";
                push(*it->second, std::move(whole));
            });
        };
    }

    static bool looksLikeWav(const std::string& path) {
        char head[12] = {};
        const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
        const ssize_t got = fd >= 0 ? read(fd, head, sizeof head) : -1;
        if (fd >= 0) close(fd);
        return got == 12 && !memcmp(head, "RIFF", 4) && !memcmp(head + 8, "WAVE", 4);
    }

    bool takeUpload(Connection& c, const char* bytes, size_t size) {
        const size_t take = std::min(size, c.uploadLeft);
        if (write(c.uploadFile, bytes, take) != (ssize_t)take) return false;
        c.uploadLeft -= take;
        if (c.uploadLeft) return true;
        close(c.uploadFile);
        c.uploadFile = -1;
        c.mode = Connection::Mode::Http;
        c.in.assign(bytes + take, size - take);
        const auto done = std::move(c.uploadDone);
        c.uploadDone = nullptr;
        done(c, true);
        return true;
    }

    void callHistory(Session&, const JsonValue&, const Answer& answer) {
        std::string out;
        const int64_t now = monotonicUs();
        for (auto it = documents_.history().rbegin(); it != documents_.history().rend(); ++it)
            out += (out.empty() ? "" : ",") + std::string("{\"id\":") + std::to_string(it->id) + ",\"label\":" + jsonText(it->label) + ",\"by\":" + jsonText(it->by) + ",\"ago\":" + std::to_string((now - it->atUs) / 1000000) + "}";
        answer(true, "[" + out + "]");
    }
    void callUndo(Session&, const JsonValue& p, const Answer& answer) {
        int id = (int)p["id"].number(0);
        if (!id && !documents_.history().empty()) id = documents_.history().back().id;
        std::string label;
        const bool ok = documents_.undo(id, label);
        answer(ok, ok ? jsonText(label) : "there is nothing to undo");
        if (ok) tellPaired("{\"ev\":\"history\"}");
    }

    void callBackupGet(Session&, const JsonValue&, const Answer& answer) {
        answer(true, "{\"mc420\":1,\"settings\":" + jsonText(documents_.settings()) + ",\"map\":" + jsonText(documents_.midimap()) + ",\"layouts\":" + jsonText(documents_.layouts()) + ",\"audioSetup\":" + jsonText(documents_.audioSetup()) + "}");
    }
    void callBackupSet(Session& s, const JsonValue& p, const Answer& answer) {
        if (p["mc420"].number() != 1) return answer(false, "this file is not an MC-420 backup");
        const auto wanted = Documents::overrides(p["settings"].str);
        const auto current = Documents::overrides(documents_.settings());
        std::map<std::string, std::string> values, before;
        std::string why;
        for (const auto& [key, row] : current) { values[key] = ""; before[key] = row[1]; }
        for (const auto& [key, row] : wanted) {
            if (!settingFits(key, row[1], why)) return answer(false, why);
            values[key] = row[1];
            if (!before.count(key)) before[key] = "";
        }
        const std::string mapBefore = documents_.midimap(), layoutsBefore = documents_.layouts();
        if ((!values.empty() && !storeSettings(values)) || !storeMap(p["map"].str)) return answer(false, "the backup could not be written");
        documents_.putLayouts(p["layouts"].str);
        remember(s, "Restored a backup", [=, this] { documents_.putLayouts(layoutsBefore); return (before.empty() || storeSettings(before)) && storeMap(mapBefore); });
        answer(true, "");
    }

    void callBluetooth(Session&, const JsonValue& p, const Answer& answer) {
        const std::string& action = p["do"].str;
        std::string request(1, (char)PortalOp::Bluetooth);
        if (action == "pair") request += (char)aloop::PortalBluetooth::Pair;
        else if (action == "cancel") request += (char)aloop::PortalBluetooth::Cancel;
        else if (action == "passkey") {
            const std::string& digits = p["digits"].str;
            if (digits.size() != 6 || digits.find_first_not_of("0123456789") != std::string::npos) return answer(false, "a passkey is six digits");
            const uint32_t value = (uint32_t)strtoul(digits.c_str(), nullptr, 10);
            request += (char)aloop::PortalBluetooth::Passkey;
            request.append((const char*)&value, sizeof value);
        } else if (action == "forget" || action == "choose") {
            const std::string address = rawOfHex(p["address"].str);
            if (address.size() != 6) return answer(false, "no such keyboard");
            request += (char)(action == "forget" ? aloop::PortalBluetooth::Forget : aloop::PortalBluetooth::Choose);
            request += (char)(int)p["type"].number(0);
            request += address;
        } else return answer(false, "unknown request");
        askRaw(request);
        answer(true, "");
    }

    void callKeyboards(Session& s, const JsonValue&, const Answer& answer) { askKeyboards(PortalOp::Keyboards, waitingKeyboards_, s, answer); }
    void callNearby(Session& s, const JsonValue&, const Answer& answer) { askKeyboards(PortalOp::Nearby, waitingNearby_, s, answer); }
    void askKeyboards(PortalOp op, Waiting& waitingHere, Session& s, const Answer& answer) {
        waitingHere.push_back({ s.link->fd(), answer });
        if (askRaw(std::string(1, (char)op))) return;
        waitingHere.clear();
        answer(false, "the instrument is not answering");
    }
    void takeKeyboards(Waiting& waitingHere, const char* bytes, size_t size) {
        std::string out;
        for (aloop::PortalKeyboard k; size >= sizeof k; bytes += sizeof k, size -= sizeof k) {
            memcpy(&k, bytes, sizeof k);
            k.name[sizeof k.name - 1] = 0;
            out += (out.empty() ? "" : ",") + std::string("{\"address\":") + jsonText(hexOf(std::string((const char*)k.address, sizeof k.address))) + ",\"type\":" + std::to_string(k.addressType) + ",\"connected\":" + (k.connected ? "true" : "false") + ",\"name\":" + jsonText(k.name) + "}";
        }
        const auto waiting = std::move(waitingHere);
        waitingHere.clear();
        for (const auto& [fd, answer] : waiting) answer(true, "[" + out + "]");
    }

    static constexpr size_t kMostWaiting = 32;
    void askInWords(const std::string& request, Waiting& waitingHere, Session& s, const Answer& answer) {
        if (waitingHere.size() >= kMostWaiting) return answer(false, kSilent);
        if (!askRaw(request)) return answer(false, kSilent);
        waitingHere.push_back({ s.link->fd(), answer });
    }
    static void tellWaiting(Waiting& waitingHere, bool good, const std::string& text) {
        const auto waiting = std::move(waitingHere);
        waitingHere.clear();
        for (const auto& [fd, answer] : waiting) answer(good, text);
    }
    void askSelfTest(aloop::PortalSelfTest what, Session& s, const Answer& answer) { askInWords({ (char)PortalOp::SelfTest, (char)what }, waitingSelfTest_, s, answer); }
    void callSelfTest(Session& s, const JsonValue&, const Answer& answer) { askSelfTest(aloop::PortalSelfTest::Look, s, answer); }
    void callSelfTestStart(Session& s, const JsonValue&, const Answer& answer) { askSelfTest(aloop::PortalSelfTest::Start, s, answer); }
    void callSelfTestStop(Session& s, const JsonValue&, const Answer& answer) { askSelfTest(aloop::PortalSelfTest::Stop, s, answer); }
    void callSelfTestAnswer(Session& s, const JsonValue& p, const Answer& answer) { askSelfTest(p["heard"].boolean() ? aloop::PortalSelfTest::Yes : aloop::PortalSelfTest::No, s, answer); }
    void callCounters(Session& s, const JsonValue&, const Answer& answer) { askInWords(std::string(1, (char)PortalOp::Counters), waitingCounters_, s, answer); }

    void loadAssets() {
        std::string text;
        aloop::readTextFile(options_.places.web + "/assets.tsv", text);
        for (const std::string& line : linesOf(text)) {
            char path[200], type[80], file[200], tag[80], keep[20];
            if (sscanf(line.c_str(), "%199[^\t]\t%79[^\t]\t%199[^\t]\t%79[^\t]\t%19s", path, type, file, tag, keep) != 5) continue;
            assets_[path] = Asset{ type, file, tag, std::string(keep) == "immutable" };
            if (std::string(path) == "/") buildTag_ = tag;
        }
        if (assets_.empty()) fprintf(stderr, "[portal] no pages in %s\n", options_.places.web.c_str());
    }

    void loadRules() {
        std::string text;
        JsonValue schema;
        if (!aloop::readTextFile(options_.places.web + "/settings.json", text) || !JsonValue::parse(text, schema)) { fprintf(stderr, "[portal] no settings schema\n"); return; }
        for (const JsonValue& group : schema["groups"].items) {
            for (const JsonValue& item : group["items"].items) {
                SettingRule r{ item["section"].str, item["type"].str, item["apply"].str, item["min"].number(-1e12), item["max"].number(1e12), {} };
                for (const JsonValue& choice : item["choices"].items) if (!choice.items.empty()) r.choices.push_back(choice.items[0].str);
                rules_[item["key"].str] = r;
            }
        }
    }

    Options options_;
    Jobs jobs_;
    Documents documents_;
    Drive drive_;
    std::map<std::string, Asset> assets_;
    std::map<std::string, SettingRule> rules_;
    std::string board_, name_, buildTag_;
    int epoll_ = -1, listener_ = -1, timer_ = -1, aloop_ = -1, status_ = -1, mounts_ = -1;
    std::map<int, std::unique_ptr<Connection>> connections_;
    std::map<int, Session> sessions_;
    std::set<int> dead_;
    std::set<uint32_t> accepted_;
    std::map<std::string, Ticket> tickets_;
    std::vector<std::pair<int, Answer>> waitingStatus_, waitingKeyboards_, waitingNearby_, waitingSelfTest_, waitingCounters_;
    Pairing pairing_;
    std::map<uint32_t, Unapproved> unapproved_;
    bool passwordBusy_ = false;
    int wrongGuesses_ = 0;
    int64_t guessAgainUs_ = 0;
    uint8_t holders_[kMidiKeys] = {};
    int sustainHolders_ = 0;
    PortalFrame last_{};
    int64_t slowFieldsUs_ = 0;
    int64_t lastTouchUs_ = 0;
    int64_t lastChangeUs_ = 0;
    int64_t lastFrameUs_ = 0;
    int unanswered_ = 0;
    bool online_ = false;
    bool ticking_ = false;
    bool slowTick_ = false;
    std::atomic<bool> kitsStale_{false};
    std::string playingConf_;
    char chunk_[16384];
};

}
