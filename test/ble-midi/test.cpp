#include "../../src/control/ble_midi_central.h"
#include "../../src/control/input_edges.h"
#include "../../src/control/ble_board.h"
#include "../../src/control/ble_requests.h"
#include "../../src/control/passkey_pad.h"
#include "../../src/control/radio_pad.h"

#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <functional>
#include <mutex>
#include <set>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <random>
#include <string>
#include <vector>

using namespace aloop;

static int failures = 0;
static bool wrongExpectation = false;

static void expect(const char* what, bool ok) {
    if (wrongExpectation && std::strstr(what, "[negative-control]")) ok = !ok;
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) failures++;
}

struct Packet { std::vector<uint8_t> bytes; };

struct FakeKernel final : BleKernel {
    struct Endpoint {
        std::deque<std::vector<uint8_t>> inbound;
        std::vector<std::vector<uint8_t>> sent;
        bool open = true;
        bool hangup = false;
        bool securityPending = false;
        bool encrypted = false;
    };
    std::map<int, Endpoint> fds;
    int nextFd = 10;
    int mgmt = -1, hci = -1, listener = -1;
    std::deque<std::pair<int, BleAddress>> accepts;
    bool failMgmt = false;

    int make() { const int fd = nextFd++; fds[fd] = Endpoint{}; return fd; }
    int openMgmt() override { if (failMgmt) return -97; mgmt = make(); return mgmt; }
    int openLeEvents(uint16_t) override { hci = make(); return hci; }
    int listenAtt() override { listener = make(); return listener; }
    int acceptAtt(int, BleAddress& peer) override {
        if (accepts.empty()) return -EAGAIN;
        const int fd = accepts.front().first;
        peer = accepts.front().second;
        accepts.pop_front();
        return fd;
    }
    std::vector<bool> raised;
    bool raiseSecurity(int fd, bool againstEavesdroppers) override { raised.push_back(againstEavesdroppers); fds[fd].securityPending = !savedKeysWork; fds[fd].encrypted = savedKeysWork; return true; }
    bool savedKeysWork = false;
    bool linkEncrypted(int fd) override { return fds[fd].open && fds[fd].encrypted; }
    int connectionHandle(int, const BleAddress&) override { return -ENOTCONN; }
    long send(int fd, const uint8_t* p, size_t n) override {
        Endpoint& e = fds[fd];
        if (!e.open) return -EPIPE;
        if (e.securityPending) return -ENOTCONN;
        e.sent.emplace_back(p, p + n);
        return (long)n;
    }
    long receive(int fd, uint8_t* p, size_t cap) override {
        Endpoint& e = fds[fd];
        if (e.inbound.empty()) return e.hangup ? 0 : -EAGAIN;
        std::vector<uint8_t> b = e.inbound.front();
        e.inbound.pop_front();
        const size_t n = std::min(cap, b.size());
        std::memcpy(p, b.data(), n);
        return (long)n;
    }
    void closeFd(int fd) override { if (fd >= 0) fds[fd].open = false; }

    void inject(int fd, std::vector<uint8_t> b) { fds[fd].inbound.push_back(std::move(b)); }
    std::vector<std::vector<uint8_t>> take(int fd) { std::vector<std::vector<uint8_t>> out; out.swap(fds[fd].sent); return out; }
};

struct Delivered { int link; uint8_t bytes[3]; uint8_t size; int64_t atUs; int64_t pressUs; };

struct Sink {
    InputEdges edges;
    int source[kMaxBleLinks] = { -1, -1, -1, -1 };
    int64_t nowUs = 0;
    int ups = 0, downs = 0;
    std::string lastName;
    std::vector<Delivered> delivered;
    std::vector<MidiMsg> dispatched;
    std::vector<MidiMsg> released;

    void linkUp(int link, const char* name) { source[link] = edges.open(); ups++; lastName = name; }
    void midi(int link, const uint8_t* b, uint8_t n, int64_t pressUs) {
        Delivered d{ link, { b[0], n > 1 ? b[1] : (uint8_t)0, n > 2 ? b[2] : (uint8_t)0 }, n, nowUs, pressUs };
        delivered.push_back(d);
        const MidiMsg m{ (uint8_t)(b[0] & 0xF0), (uint8_t)(b[0] & 0x0F), d.bytes[1], d.bytes[2] };
        if (edges.admit(source[link], m)) dispatched.push_back(m);
    }
    void linkDown(int link) {
        downs++;
        edges.close(source[link], [&](const MidiMsg& m) { released.push_back(m); });
        source[link] = -1;
    }
};

static std::vector<uint8_t> mgmtEvent(uint16_t code, uint16_t index, std::vector<uint8_t> params) {
    std::vector<uint8_t> b = { (uint8_t)code, (uint8_t)(code >> 8), (uint8_t)index, (uint8_t)(index >> 8), (uint8_t)params.size(), (uint8_t)(params.size() >> 8) };
    b.insert(b.end(), params.begin(), params.end());
    return b;
}

static std::vector<uint8_t> complete(uint16_t opcode, uint16_t index, std::vector<uint8_t> ret = {}, uint8_t status = 0) {
    std::vector<uint8_t> p = { (uint8_t)opcode, (uint8_t)(opcode >> 8), status };
    p.insert(p.end(), ret.begin(), ret.end());
    return mgmtEvent(kMgmtEvCommandComplete, index, p);
}

static uint16_t opcodeOf(const std::vector<uint8_t>& b) { return (uint16_t)(b[0] | (b[1] << 8)); }

static void drive(BleMidiCentral& c, FakeKernel& k, Sink& s, int64_t nowUs) {
    s.nowUs = nowUs;
    std::vector<pollfd> fds;
    c.appendPollFds(fds);
    for (pollfd& p : fds) {
        FakeKernel::Endpoint& e = k.fds[p.fd];
        const bool unencryptedDataReadiesTheSocket = !e.inbound.empty();
        if (unencryptedDataReadiesTheSocket) e.securityPending = false;
        if (!e.inbound.empty() && (p.events & POLLIN)) p.revents |= POLLIN;
        if (e.hangup) p.revents |= POLLIN | POLLHUP;
        if (p.fd == k.listener && !k.accepts.empty()) p.revents |= POLLIN;
        if ((p.events & POLLOUT) && !e.securityPending) p.revents |= POLLOUT;
    }
    c.service(fds.data(), fds.size(), nowUs, s);
}

static std::vector<uint16_t> answerMgmt(FakeKernel& k, uint16_t index, bool poweredAfter = true) {
    std::vector<uint16_t> seen;
    for (auto& cmd : k.take(k.mgmt)) {
        const uint16_t op = opcodeOf(cmd);
        seen.push_back(op);
        if (op == kMgmtReadIndexList) k.inject(k.mgmt, complete(op, kMgmtNoIndex, { 1, 0, (uint8_t)index, 0 }));
        else if (op == kMgmtReadInfo) {
            std::vector<uint8_t> info(6 + 1 + 2 + 4 + 4 + 3 + 249 + 11, 0);
            const uint32_t supported = kMgmtSettingLe | kMgmtSettingPowered;
            std::memcpy(info.data() + 9, &supported, 4);
            k.inject(k.mgmt, complete(op, index, info));
        } else k.inject(k.mgmt, complete(op, index, {}));
    }
    (void)poweredAfter;
    return seen;
}

static void settle(BleMidiCentral& c, FakeKernel& k, Sink& s, int64_t& nowUs, std::vector<uint16_t>* log = nullptr, uint16_t index = 0) {
    for (int round = 0; round < 64; round++) {
        drive(c, k, s, nowUs);
        const std::vector<uint16_t> seen = answerMgmt(k, index);
        if (log) log->insert(log->end(), seen.begin(), seen.end());
        if (seen.empty() && k.fds[k.mgmt].inbound.empty()) break;
        nowUs += 100;
    }
}

static bool contains(const std::vector<uint16_t>& v, uint16_t op) { return std::find(v.begin(), v.end(), op) != v.end(); }

struct Peripheral {
    std::string name = "SMK-37 PRO";
    bool requireEncryption = false;
    bool encrypted = false;
    int requests = 0;

    std::vector<uint8_t> answer(const std::vector<uint8_t>& req) {
        requests++;
        const uint8_t op = req[0];
        auto le = [](uint16_t v) { return std::vector<uint8_t>{ (uint8_t)v, (uint8_t)(v >> 8) }; };
        if (op == kAttMtuRequest) return { kAttMtuResponse, 185, 0 };
        if (op == kAttReadByTypeRequest && readLe16(req.data() + 5) == kGattDeviceName) {
            std::vector<uint8_t> r = { kAttReadByTypeResponse, (uint8_t)(2 + name.size()), 0x03, 0x00 };
            r.insert(r.end(), name.begin(), name.end());
            return r;
        }
        if (op == kAttFindByTypeValueRequest) return { kAttFindByTypeValueResponse, 0x10, 0x00, 0x14, 0x00 };
        if (op == kAttReadByTypeRequest && readLe16(req.data() + 5) == kGattCharacteristic) {
            const uint16_t start = readLe16(req.data() + 1);
            if (start > 0x11) return { kAttErrorResponse, op, req[1], req[2], kAttAttributeNotFound };
            std::vector<uint8_t> r = { kAttReadByTypeResponse, 21, 0x11, 0x00, 0x1A, 0x12, 0x00 };
            r.insert(r.end(), kMidiIoCharacteristicUuid, kMidiIoCharacteristicUuid + 16);
            return r;
        }
        if (op == kAttFindInformationRequest) return { kAttFindInformationResponse, 0x01, 0x13, 0x00, 0x02, 0x29 };
        if (op == kAttReadRequest) {
            if (requireEncryption && !encrypted) return { kAttErrorResponse, op, req[1], req[2], kAttInsufficientEncryption };
            return { kAttReadResponse };
        }
        if (op == kAttWriteRequest) {
            if (requireEncryption && !encrypted) return { kAttErrorResponse, op, req[1], req[2], kAttInsufficientEncryption };
            return { kAttWriteResponse };
        }
        (void)le;
        return { kAttErrorResponse, op, 0, 0, kAttRequestNotSupported };
    }
};

static void converse(BleMidiCentral& c, FakeKernel& k, Sink& s, Peripheral& p, int fd, int64_t& nowUs, int rounds = 40) {
    for (int i = 0; i < rounds; i++) {
        drive(c, k, s, nowUs);
        bool any = false;
        for (auto& req : k.take(fd)) {
            if (req.empty() || req[0] == kAttConfirmation || req[0] == kAttMtuResponse || req[0] == kAttErrorResponse) continue;
            k.inject(fd, p.answer(req));
            any = true;
        }
        answerMgmt(k, 0);
        nowUs += 2000;
        if (!any && k.fds[fd].inbound.empty() && k.fds[k.mgmt].inbound.empty()) break;
    }
}

static std::vector<uint8_t> notification(const std::vector<uint8_t>& blePacket) {
    std::vector<uint8_t> b = { kAttNotification, 0x12, 0x00 };
    b.insert(b.end(), blePacket.begin(), blePacket.end());
    return b;
}

static std::vector<uint8_t> blePacket(uint16_t stamp, std::vector<uint8_t> midi) {
    uint8_t out[64];
    const size_t n = encodeBleMidiPacket(stamp, midi.data(), midi.size(), out, sizeof out);
    return std::vector<uint8_t>(out, out + n);
}

static BleAddress keyboardAddress() {
    BleAddress a;
    parseBleAddress("C0:11:22:33:44:55", kMgmtAddressLePublic, a);
    return a;
}

static std::vector<uint8_t> addressBytes(const BleAddress& a) {
    std::vector<uint8_t> b(a.b, a.b + 6);
    b.push_back(a.type);
    return b;
}

static void testPacketReader() {
    BleMidiPacketReader r;
    std::vector<BleMidiEvent> got;
    std::vector<std::vector<uint8_t>> sysex;
    auto read = [&](std::vector<uint8_t> p) {
        return r.read(p.data(), p.size(), [&](const BleMidiEvent& e) { got.push_back(e); },
                      [&](uint16_t, const uint8_t* s, size_t n) { sysex.emplace_back(s, s + n); });
    };
    expect("one note-on with its timestamp", read({ 0x81, 0x85, 0x90, 60, 100 }) && got.size() == 1 && got[0].stampMs == ((1 << 7) | 5) && got[0].bytes[1] == 60 && got[0].bytes[2] == 100);
    got.clear();
    read({ 0x80, 0x81, 0x90, 60, 100, 0x82, 0x80, 62, 0, 64, 90 });
    expect("full messages, then running status with and without a timestamp", got.size() == 3 && got[1].bytes[0] == 0x80 && got[1].stampMs == 2 && got[2].bytes[0] == 0x80 && got[2].bytes[1] == 64 && got[2].stampMs == 2);
    got.clear();
    read({ 0x83, 0xFE, 0x90, 60, 1, 0x81, 0x90, 61, 1 });
    expect("a falling low timestamp inside a packet carries into the high bits", got.size() == 2 && got[0].stampMs == ((3 << 7) | 0x7E) && got[1].stampMs == ((4 << 7) | 1));
    got.clear();
    read({ 0xBF, 0xFF, 0x90, 60, 1, 0x80, 0x90, 61, 1 });
    expect("the 13-bit timestamp wraps to zero", got.size() == 2 && got[0].stampMs == 8191 && got[1].stampMs == 0);
    got.clear();
    read({ 0x80, 0x81, 0xB0, 7, 100, 0x82, 0xF8, 8, 50 });
    expect("a real-time byte between messages keeps running status", got.size() == 3 && got[1].bytes[0] == 0xF8 && got[2].bytes[0] == 0xB0 && got[2].bytes[1] == 8);
    got.clear();
    read({ 0x80, 0x81, 0xF8, 0x82, 0xFA, 0x83, 0x90, 60, 1, 0x84, 0xFC, 0x85, 0xFB, 0x86, 0xF2, 0, 0, 0x87, 0xFE });
    expect("clock, start, stop and continue come through in order, song position does not", got.size() == 5 && got[0].bytes[0] == 0xF8 && got[1].bytes[0] == 0xFA && got[1].size == 1 && got[2].bytes[0] == 0x90 && got[3].bytes[0] == 0xFC && got[4].bytes[0] == 0xFB);
    got.clear();
    read({ 0x80, 0x81, 0x90, 60 });
    read({ 0x80, 61, 1 });
    expect("a packet end cancels running status and a cut message", got.empty());
    got.clear();
    read({ 0x80, 0x81, 0xF0, 0x7E, 0x7F, 0x06 });
    read({ 0x80, 0x01, 0x82, 0xF8, 0x02, 0x83, 0xF7 });
    expect("a SysEx across two packets with a real-time byte inside comes out whole", sysex.size() == 1 && sysex[0].size() == 7 && sysex[0][0] == 0xF0 && sysex[0][4] == 0x01 && sysex[0][5] == 0x02 && sysex[0][6] == 0xF7);
    got.clear();
    expect("a header without bit 7 is refused", !read({ 0x00, 0x81, 0x90, 60, 1 }));
    expect("a header with the reserved bit 6 is refused", !read({ 0xC0, 0x81, 0x90, 60, 1 }));
    read({ 0x80, 0x81, 0xE0, 0x00, 0x40, 0x81, 0xC0, 5, 0x81, 0xD0, 30 });
    expect("pitch bend, program change and channel pressure keep their lengths", got.size() == 3 && got[0].size == 3 && got[1].size == 2 && got[2].size == 2 && got[2].bytes[1] == 30);
    uint8_t round[16];
    const uint8_t midi[] = { 0x90, 64, 99 };
    const size_t n = encodeBleMidiPacket(0x1ABC, midi, 3, round, sizeof round);
    got.clear();
    r.read(round, n, [&](const BleMidiEvent& e) { got.push_back(e); }, [](uint16_t, const uint8_t*, size_t) {});
    expect("encode and decode agree", got.size() == 1 && got[0].stampMs == (0x1ABC & 0x1FFF) && got[0].bytes[1] == 64);
}

struct JitterRun {
    double rawMeanMs, rawSpreadMs, rawStepMs, outMeanMs, outSpreadMs, outStepMs, lateShare;
    unsigned late, events;
};

static JitterRun simulate(double intervalMs, double retransmitShare, double driftPpm, bool dejitter, unsigned seed) {
    std::mt19937 rng(seed);
    std::uniform_real_distribution<double> uni(0.0, 1.0);
    BleMidiTimeline t;
    const int64_t intervalUs = (int64_t)(intervalMs * 1000);
    t.reset(intervalUs + kBleStampQuantumUs, dejitter);
    const double senderStartMs = 5000.0 + uni(rng) * 3000.0;
    const double phaseUs = uni(rng) * (double)intervalUs;
    std::vector<double> raw, out;
    unsigned late = 0, events = 0;
    double pressUs = 1000000.0;
    double lastArrivalUs = 0.0;
    for (int i = 0; i < 4000; i++) {
        pressUs += i == 2000 ? 20000000.0 : 2000.0 + uni(rng) * 30000.0;
        const double senderMs = senderStartMs + pressUs / 1000.0 * (1.0 + driftPpm * 1e-6);
        const uint16_t stamp = (uint16_t)((int64_t)std::floor(senderMs) & kBleMidiStampMask);
        double connectionEventUs = phaseUs + std::ceil((pressUs - phaseUs + 300.0) / (double)intervalUs) * (double)intervalUs;
        if (uni(rng) < retransmitShare) connectionEventUs += (double)intervalUs;
        const double arrivalUs = std::max(lastArrivalUs, connectionEventUs + 380.0 + uni(rng) * 150.0);
        lastArrivalUs = arrivalUs;
        BleMidiEvent e{ stamp, { 0x90, 60, 100 }, 3 };
        const BleTimedEvent placed = t.place(e, (int64_t)arrivalUs);
        raw.push_back((arrivalUs - pressUs) / 1000.0);
        out.push_back(((double)placed.dueUs - pressUs) / 1000.0);
        events++;
    }
    late = t.late();
    auto mean = [](const std::vector<double>& v) { double s = 0; for (double x : v) s += x; return s / (double)v.size(); };
    auto spread = [](std::vector<double> v) {
        std::vector<double> settled;
        for (size_t i = 0; i < v.size(); i++) if (i >= 20 && (i < 2000 || i >= 2020)) settled.push_back(v[i]);
        std::sort(settled.begin(), settled.end());
        return settled[(size_t)(settled.size() * 0.995)] - settled[(size_t)(settled.size() * 0.005)];
    };
    auto step = [](const std::vector<double>& v) {
        std::vector<double> d;
        for (size_t i = 1; i < v.size(); i++) d.push_back(std::fabs(v[i] - v[i - 1]));
        std::sort(d.begin(), d.end());
        return d[(size_t)(d.size() * 0.99)];
    };
    return JitterRun{ mean(raw), spread(raw), step(raw), mean(out), spread(out), step(out), (double)late / events, late, events };
}

static void testTimeline() {
    std::printf("\n  interval  retransmit  raw mean/spread/note-to-note   de-jittered mean/spread/note-to-note   late\n");
    const double intervals[] = { 7.5, 11.25, 15.0 };
    for (double iv : intervals) {
        const JitterRun r = simulate(iv, 0.0, 40.0, true, 7);
        std::printf("  %6.2f ms     0%%       %5.2f / %5.2f / %5.2f ms        %5.2f / %5.2f / %5.2f ms            %u/%u\n", iv, r.rawMeanMs, r.rawSpreadMs, r.rawStepMs, r.outMeanMs, r.outSpreadMs, r.outStepMs, r.late, r.events);
        char what[200];
        std::snprintf(what, sizeof what, "%.2f ms interval: note-to-note jitter %.2f ms stays within the 1 ms timestamp step (raw %.2f ms)", iv, r.outStepMs, r.rawStepMs);
        expect(what, r.outStepMs <= 1.1 && r.rawStepMs > iv * 0.6);
        std::snprintf(what, sizeof what, "%.2f ms interval: settled latency spread over 4000 notes, a 20 s pause and 40 ppm clock drift is %.2f ms (raw %.2f ms)", iv, r.outSpreadMs, r.rawSpreadMs);
        expect(what, r.outSpreadMs <= 2.0);
        std::snprintf(what, sizeof what, "%.2f ms interval: no event is late without retransmissions", iv);
        expect(what, r.late == 0);
        std::snprintf(what, sizeof what, "%.2f ms interval: the added delay is at most one interval plus the timestamp step", iv);
        expect(what, r.outMeanMs - r.rawMeanMs <= iv + 1.0);
    }
    const JitterRun lossy = simulate(7.5, 0.02, 40.0, true, 11);
    std::printf("  %6.2f ms     2%%       %5.2f / %5.2f / %5.2f ms        %5.2f / %5.2f / %5.2f ms            %u/%u\n", 7.5, lossy.rawMeanMs, lossy.rawSpreadMs, lossy.rawStepMs, lossy.outMeanMs, lossy.outSpreadMs, lossy.outStepMs, lossy.late, lossy.events);
    expect("a missed connection event plays at once and is counted late, not held back further", lossy.late > 0 && lossy.lateShare < 0.04);
    const JitterRun off = simulate(7.5, 0.0, 40.0, false, 7);
    expect("de-jitter off plays every event as it arrives", std::fabs(off.outMeanMs - off.rawMeanMs) < 0.002);
    BleMidiTimeline t;
    t.reset(8500, true);
    BleMidiEvent first{ 100, { 0x90, 60, 1 }, 3 };
    t.place(first, 10000000);
    BleMidiEvent jumped{ (uint16_t)(100 + 4000), { 0x90, 61, 1 }, 3 };
    const BleTimedEvent j = t.place(jumped, 10010000);
    expect("a sender clock jump is never held longer than the hold", j.dueUs - 10010000 <= 8500);
    BleMidiEvent early{ 50, { 0x90, 62, 1 }, 3 };
    const BleTimedEvent order = t.place(early, 10011000);
    expect("events never play out of arrival order", order.dueUs >= j.dueUs);
}

static void testStore() {
    BleBondBook book;
    BleBond& b = book.remember(keyboardAddress());
    std::snprintf(b.name, sizeof b.name, "SMK-37 PRO BLE");
    b.intervalUnits = 9;
    b.hasLtk = true;
    for (size_t i = 0; i < sizeof b.ltk; i++) b.ltk[i] = (uint8_t)(i * 7);
    b.hasIrk = true;
    for (size_t i = 0; i < sizeof b.irk; i++) b.irk[i] = (uint8_t)(255 - i);
    const std::string text = book.serialize();
    BleBondBook back;
    expect("the pairing file parses back", back.parse(text.c_str()) && back.size() == 1);
    const BleBond& r = back.at(0);
    expect("address, name, interval and keys survive a save", r.address == keyboardAddress() && !std::strcmp(r.name, "SMK-37 PRO BLE") && r.intervalUnits == 9
           && r.hasLtk && !std::memcmp(r.ltk, b.ltk, sizeof b.ltk) && r.hasIrk && !std::memcmp(r.irk, b.irk, sizeof b.irk));
    BleBondBook full;
    for (int i = 0; i < kMaxBleBonds + 1; i++) {
        BleAddress a = keyboardAddress();
        a.b[0] = (uint8_t)i;
        full.remember(a);
    }
    BleAddress evicted;
    expect("a ninth keyboard replaces the least recently used one", full.size() == kMaxBleBonds && full.takeEvicted(evicted) && evicted.b[0] == 0);
    expect("a damaged file is refused", !back.parse("not a pairing file\n"));
}

static bool recognises(const char* name) { return std::strstr(name, "SMK") != nullptr; }

static std::vector<uint8_t> foundPlainDevice(const BleAddress& a, const char* name) {
    std::vector<uint8_t> found = addressBytes(a);
    found.push_back((uint8_t)(int8_t)-40);
    found.insert(found.end(), { 0, 0, 0, 0 });
    const size_t length = std::strlen(name);
    found.push_back((uint8_t)(length ? length + 2 : 0));
    found.push_back(0);
    if (!length) return found;
    found.push_back((uint8_t)(length + 1));
    found.push_back(0x09);
    found.insert(found.end(), name, name + length);
    return found;
}

static void testChoosingAnUnrecognisedKeyboard() {
    FakeKernel k;
    Sink s;
    BleMidiSettings settings;
    settings.recognisesName = recognises;
    BleMidiCentral c(k, settings);
    int64_t now = 1000000;
    c.start(now);
    settle(c, k, s, now);
    BleAddress piano = keyboardAddress(), stranger = keyboardAddress();
    piano.b[0] = 0x31;
    stranger.b[0] = 0x32;
    c.pairWithNearby(piano, now);
    expect("an address never seen is not connected to", c.pairing() == BlePairing::Idle);
    c.requestPairing(now);
    settle(c, k, s, now);
    for (int twice = 0; twice < 2; twice++) k.inject(k.mgmt, mgmtEvent(kMgmtEvDeviceFound, 0, foundPlainDevice(piano, "Stage Piano")));
    k.inject(k.mgmt, mgmtEvent(kMgmtEvDeviceFound, 0, foundPlainDevice(stranger, "")));
    drive(c, k, s, now);
    now += kBlePairPickUs + 1000;
    drive(c, k, s, now);
    BleMidiStatus st = c.status();
    expect("a keyboard nobody recognises is offered once by its name and never chosen by itself", c.pairing() == BlePairing::Searching && st.nearbyCount == 1 && !std::strcmp(st.nearby[0].name, "Stage Piano"));
    now += kBlePairSearchUs;
    settle(c, k, s, now);
    expect("it is still offered after the search ended", c.pairing() == BlePairing::Failed && c.status().nearbyCount == 1);
    c.pairWithNearby(piano, now);
    std::vector<uint16_t> chosen;
    settle(c, k, s, now, &chosen);
    expect("chosen on the page, it is connected to", c.pairing() == BlePairing::Connecting && contains(chosen, kMgmtSetPowered) && contains(chosen, kMgmtAddDevice));
    c.cancelPairing();
    settle(c, k, s, now);
    for (int i = 0; i < 2 * kMaxBleNearby; i++) {
        if (i == 0) c.requestPairing(now);
        settle(c, k, s, now);
        BleAddress many = piano;
        many.b[1] = (uint8_t)i;
        k.inject(k.mgmt, mgmtEvent(kMgmtEvDeviceFound, 0, foundPlainDevice(many, "TV")));
        drive(c, k, s, now);
    }
    expect("the list is bounded", c.status().nearbyCount == kMaxBleNearby);
    expect("names become plain text", plainName("  Pi\xC3\xA9|x ") == "Pi???x" && plainName("") == "Keyboard" && plainName(std::string(60, 'n').c_str()).size() == kPlainNameLength);
}

static void testCentral() {
    FakeKernel k;
    Sink s;
    BleMidiSettings settings;
    settings.recognisesName = recognises;
    BleMidiCentral c(k, settings);
    int64_t now = 1000000;
    c.start(now);
    std::vector<uint16_t> boot;
    settle(c, k, s, now, &boot);
    expect("start-up reads the controller and loads keys and parameters", contains(boot, kMgmtReadIndexList) && contains(boot, kMgmtReadInfo) && contains(boot, kMgmtSetLe)
           && contains(boot, kMgmtSetIoCapability) && contains(boot, kMgmtLoadLongTermKeys) && contains(boot, kMgmtLoadConnParams));
    expect("with nothing paired the radio stays off and nothing scans", !contains(boot, kMgmtSetPowered) && !contains(boot, kMgmtStartDiscovery) && !contains(boot, kMgmtAddDevice));
    expect("status: controller present, radio unpowered", c.status().radio == BleRadio::Unpowered);

    c.requestPairing(now);
    std::vector<uint16_t> pairing;
    settle(c, k, s, now, &pairing);
    expect("the pairing gesture powers the radio and searches for the MIDI service", contains(pairing, kMgmtSetPowered) && contains(pairing, kMgmtStartDiscovery) && c.pairing() == BlePairing::Searching);

    const BleAddress kb = keyboardAddress();
    std::vector<uint8_t> found = addressBytes(kb);
    found.push_back((uint8_t)(int8_t)-48);
    found.insert(found.end(), { 0, 0, 0, 0 });
    std::vector<uint8_t> eir = { 17, 0x07 };
    eir.insert(eir.end(), kMidiServiceUuid, kMidiServiceUuid + 16);
    eir.insert(eir.end(), { 11, 0x09, 'S', 'M', 'K', '-', '3', '7', ' ', 'P', 'R', 'O' });
    found.push_back((uint8_t)eir.size());
    found.push_back(0);
    found.insert(found.end(), eir.begin(), eir.end());
    BleAddress far = kb;
    far.b[0] = 0x99;
    std::vector<uint8_t> farFound = found;
    std::memcpy(farFound.data(), far.b, 6);
    farFound[7] = (uint8_t)(int8_t)-90;
    k.inject(k.mgmt, mgmtEvent(kMgmtEvDeviceFound, 0, farFound));
    k.inject(k.mgmt, mgmtEvent(kMgmtEvDeviceFound, 0, found));
    drive(c, k, s, now);
    now += kBlePairPickUs + 1000;
    std::vector<uint16_t> chosen;
    settle(c, k, s, now, &chosen);
    expect("the strongest MIDI keyboard is chosen after the pick window, with its interval loaded before the connection", contains(chosen, kMgmtStopDiscovery) && contains(chosen, kMgmtLoadConnParams) && contains(chosen, kMgmtAddDevice) && c.pairing() == BlePairing::Connecting);

    std::vector<uint8_t> le = { 0x01, 0x00, 0x40, 0x00, 0x00, 0x00 };
    le.insert(le.end(), kb.b, kb.b + 6);
    le.insert(le.end(), { 6, 0, 0, 0, 100, 0, 0 });
    std::vector<uint8_t> hciEvent = { kHciEventPacket, kHciLeMetaEvent, (uint8_t)le.size() };
    hciEvent.insert(hciEvent.end(), le.begin(), le.end());
    k.inject(k.hci, hciEvent);
    const int link = k.make();
    k.accepts.push_back({ link, kb });
    Peripheral p;
    converse(c, k, s, p, link, now);
    expect("the chosen keyboard's MIDI service is read and its notifications switched on", s.ups == 1 && s.lastName == "SMK-37 PRO" && c.pairing() == BlePairing::Paired);
    expect("the keyboard is remembered", c.bonds().find(kb) >= 0 && !std::strcmp(c.bonds().at(c.bonds().find(kb)).name, "SMK-37 PRO"));
    const BleMidiStatus st = c.status();
    expect("status reports the 7.5 ms interval and an 8.5 ms hold", st.intervalUs == 7500 && st.holdUs == 8500 && st.radio == BleRadio::Connected);

    auto linkUpdated = [&](uint16_t timeoutUnits) {
        k.take(k.hci);
        k.inject(k.hci, { kHciEventPacket, kHciLeMetaEvent, 10, 0x03, 0x00, 0x40, 0x00, 6, 0, 0, 0, (uint8_t)timeoutUnits, (uint8_t)(timeoutUnits >> 8) });
        drive(c, k, s, now);
        const auto sent = k.take(k.hci);
        return sent.size() == 1 && sent[0].size() == 18 && readLe16(&sent[0][1]) == kHciLeConnectionUpdate ? readLe16(&sent[0][12]) : (uint16_t)0;
    };
    constexpr uint16_t kOneSecond = 100, kHalfSecond = 50, kThreeSeconds = 300;
    expect("a vanished keyboard's link is given up after one second, so a held note hangs no longer", kBleSupervisionTimeoutUnits == kOneSecond);
    bool alwaysAskedBack = true;
    for (int again = 0; again < 5; again++) alwaysAskedBack = linkUpdated(kThreeSeconds) == kOneSecond && linkUpdated(kOneSecond) == 0 && alwaysAskedBack;
    expect("a keyboard that lengthens the link's timeout is asked back to one second every time, and a link at one second is left alone", alwaysAskedBack);
    expect("a shorter timeout is left alone", linkUpdated(kHalfSecond) == 0);
    int unheeded = 0;
    for (int again = 0; again < 5; again++) unheeded += linkUpdated(kThreeSeconds) == kOneSecond;
    expect("a request that changes nothing is repeated only a few times", unheeded == kBleTimeoutCorrections);
    linkUpdated(kOneSecond);

    k.inject(link, { kAttMtuRequest, 64, 0 });
    k.inject(link, { 0x10, 0x01, 0x00, 0xFF, 0xFF, 0x00, 0x28 });
    drive(c, k, s, now);
    const auto replies = k.take(link);
    expect("the keyboard's own requests are answered: MTU, and no attributes here", replies.size() == 2 && replies[0][0] == kAttMtuResponse && replies[1][0] == kAttErrorResponse && replies[1][4] == kAttAttributeNotFound);

    const uint16_t stamp0 = 1234;
    k.inject(link, notification(blePacket(stamp0, { 0x90, 60, 100 })));
    drive(c, k, s, now);
    for (int64_t t = now; t < now + 15000; t += 250) drive(c, k, s, t);
    now += 15000;
    k.inject(link, notification(blePacket((uint16_t)(stamp0 + 10), { 0x90, 64, 90 })));
    for (int64_t t = now; t < now + 20000; t += 250) drive(c, k, s, t);
    now += 20000;
    expect("both notes play", s.dispatched.size() == 2 && s.dispatched[0].d1 == 60 && s.dispatched[1].d1 == 64);
    const int64_t gap = s.delivered.size() == 2 ? s.delivered[1].atUs - s.delivered[0].atUs : -1;
    char what[160];
    std::snprintf(what, sizeof what, "the second note keeps its 10 ms distance from the first though it arrived 15 ms later (played %.2f ms apart)", gap / 1000.0);
    expect(what, gap >= 9500 && gap <= 11000);
    expect("press times come from the keyboard's timestamps", s.delivered.size() == 2 && std::llabs(s.delivered[1].pressUs - s.delivered[0].pressUs - 10000) <= 10);

    std::vector<uint8_t> np = addressBytes(kb);
    np.push_back(1);
    np.insert(np.end(), { 12, 0, 24, 0, 0, 0, 200, 0 });
    k.inject(k.mgmt, mgmtEvent(kMgmtEvNewConnParam, 0, np));
    k.take(k.hci);
    std::vector<uint16_t> pinned;
    settle(c, k, s, now, &pinned);
    const auto hciCmds = k.take(k.hci);
    bool update = false;
    for (auto& h : hciCmds) if (h.size() == 18 && h[0] == kHciCommandPacket && readLe16(h.data() + 1) == kHciLeConnectionUpdate && readLe16(h.data() + 6) == 12 && readLe16(h.data() + 8) == 12) update = true;
    expect("a keyboard asking for 15-30 ms is pinned to its fastest, 15 ms, for this and later connections", contains(pinned, kMgmtLoadConnParams) && update && c.bonds().at(c.bonds().find(kb)).intervalUnits == 12);
    std::vector<uint8_t> upd = { 0x03, 0x00, 0x40, 0x00, 12, 0, 0, 0, 200, 0 };
    std::vector<uint8_t> updEvent = { kHciEventPacket, kHciLeMetaEvent, (uint8_t)upd.size() };
    updEvent.insert(updEvent.end(), upd.begin(), upd.end());
    k.inject(k.hci, updEvent);
    drive(c, k, s, now);
    expect("the hold follows the interval the controller reports", c.status().holdUs == 16000);

    k.inject(link, notification(blePacket((uint16_t)(stamp0 + 40), { 0x90, 67, 80 })));
    drive(c, k, s, now);
    for (int64_t t = now; t < now + 30000; t += 500) drive(c, k, s, t);
    now += 30000;
    expect("a note is held when the link drops", s.dispatched.size() == 3);
    std::vector<uint8_t> gone = addressBytes(kb);
    gone.push_back(1);
    k.inject(k.mgmt, mgmtEvent(kMgmtEvDeviceDisconnected, 0, gone));
    std::vector<uint16_t> lost;
    settle(c, k, s, now, &lost);
    bool allReleased = s.released.size() == 3;
    for (const MidiMsg& m : s.released) allReleased = allReleased && m.type == kNoteOff;
    expect("a lost link releases every held note through the unplug layer [negative-control]", s.downs == 1 && allReleased);
    expect("losing the link starts the fast reconnect scan with no user action", contains(lost, kMgmtSetSystemConfig) && contains(lost, kMgmtAddDevice) && c.status().radio == BleRadio::Reconnecting);
    now += kBleFastReconnectUs + 1000;
    std::vector<uint16_t> slow;
    settle(c, k, s, now, &slow);
    expect("after 30 s without the keyboard the reconnect scan drops to its low duty", contains(slow, kMgmtSetSystemConfig) && contains(slow, kMgmtAddDevice));

    const int again = k.make();
    k.accepts.push_back({ again, kb });
    Peripheral sleepy;
    sleepy.requireEncryption = true;
    converse(c, k, s, sleepy, again, now, 10);
    expect("an encryption request from the keyboard raises the link security", k.fds[again].securityPending && s.ups == 1);
    k.fds[again].securityPending = false;
    sleepy.encrypted = true;
    converse(c, k, s, sleepy, again, now);
    expect("the keyboard comes back by itself and plays again once the link is encrypted", s.ups == 2 && c.status().links == 1);
    std::vector<uint8_t> ltk = { 1 };
    const auto kbBytes = addressBytes(kb);
    ltk.insert(ltk.end(), kbBytes.begin(), kbBytes.end());
    for (int i = 0; i < 29; i++) ltk.push_back((uint8_t)i);
    k.inject(k.mgmt, mgmtEvent(kMgmtEvNewLongTermKey, 0, ltk));
    settle(c, k, s, now);
    expect("the keyboard's long-term key is kept for the next boot", c.bonds().at(c.bonds().find(kb)).hasLtk);

    k.savedKeysWork = true;
    for (int drop = 0; drop < 2; drop++) {
        k.inject(k.mgmt, mgmtEvent(kMgmtEvDeviceDisconnected, 0, gone));
        settle(c, k, s, now);
        now += 1000000;
        const int fd = k.make();
        k.accepts.push_back({ fd, kb });
        Peripheral quick;
        converse(c, k, s, quick, fd, now);
        now += 2000000;
    }
    expect("a keyboard that keeps dropping within 10 s steps its interval up", c.bonds().at(c.bonds().find(kb)).intervalUnits == 15 || c.bonds().at(c.bonds().find(kb)).intervalUnits == kBleSlowestMidiIntervalUnits);

    BleAddress stranger = kb;
    stranger.b[0] = 0x42;
    const int strangeFd = k.make();
    k.accepts.push_back({ strangeFd, stranger });
    drive(c, k, s, now);
    expect("a link from a device that was never chosen is closed at once", !k.fds[strangeFd].open);

    FakeKernel none;
    none.failMgmt = true;
    Sink quiet;
    BleMidiCentral absent(none, settings);
    absent.start(0);
    absent.requestPairing(0);
    expect("with no Bluetooth the pairing gesture fails at once and nothing else happens", absent.pairing() == BlePairing::Failed && absent.status().radio == BleRadio::NoController);
}

static std::vector<uint8_t> advertised(const BleAddress& a, const char* name) {
    std::vector<uint8_t> found = addressBytes(a);
    found.push_back((uint8_t)(int8_t)-50);
    found.insert(found.end(), { 0, 0, 0, 0 });
    std::vector<uint8_t> eir = { 17, 0x07 };
    eir.insert(eir.end(), kMidiServiceUuid, kMidiServiceUuid + 16);
    eir.insert(eir.end(), { (uint8_t)(std::strlen(name) + 1), 0x09 });
    eir.insert(eir.end(), name, name + std::strlen(name));
    found.insert(found.end(), { (uint8_t)eir.size(), 0 });
    found.insert(found.end(), eir.begin(), eir.end());
    return found;
}

static void testKeyboardWithoutBonds() {
    FakeKernel k;
    Sink s;
    BleMidiSettings settings;
    settings.recognisesName = recognises;
    BleMidiCentral c(k, settings);
    int64_t now = 1000000;
    c.start(now);
    settle(c, k, s, now);
    auto addressOf = [](uint8_t last) { BleAddress a; parseBleAddress("C5:10:20:30:40:00", kMgmtAddressLeRandom, a); a.b[0] = last; return a; };
    Peripheral synth;
    synth.name = "SMKSYNTH";
    auto linkFrom = [&](const BleAddress& a) {
        const int fd = k.make();
        k.accepts.push_back({ fd, a });
        converse(c, k, s, synth, fd, now);
        return fd;
    };
    auto powerOff = [&](const BleAddress& a) {
        std::vector<uint8_t> gone = addressBytes(a);
        gone.push_back(1);
        k.inject(k.mgmt, mgmtEvent(kMgmtEvDeviceDisconnected, 0, gone));
        settle(c, k, s, now);
    };
    auto runFor = [&](int64_t us, std::vector<uint16_t>& log) {
        for (const int64_t end = now + us; now < end; now += 100000) settle(c, k, s, now, &log);
    };

    const BleAddress first = addressOf(1), second = addressOf(2), third = addressOf(3), thief = addressOf(9);
    c.requestPairing(now);
    settle(c, k, s, now);
    k.inject(k.mgmt, mgmtEvent(kMgmtEvDeviceFound, 0, advertised(first, "SMKSYNTH")));
    settle(c, k, s, now);
    now += kBlePairPickUs + 1000;
    settle(c, k, s, now);
    linkFrom(first);
    expect("a keyboard that offers no pairing at all plays without a passkey", c.pairing() == BlePairing::Paired && s.ups == 1 && !c.bonds().at(0).hasLtk);
    std::vector<uint16_t> log;
    runFor(20000000, log);
    expect("while it plays nothing searches", !contains(log, kMgmtStartDiscovery));

    powerOff(first);
    log.clear();
    runFor(2 * kBleSeekPauseUs, log);
    expect("once it is gone it is looked for", contains(log, kMgmtStartDiscovery));
    k.inject(k.mgmt, mgmtEvent(kMgmtEvDeviceFound, 0, advertised(thief, "Another synth")));
    settle(c, k, s, now);
    expect("another name is left alone", c.bonds().find(first) >= 0 && c.bonds().size() == 1);
    now += kBleFastReconnectUs;
    runFor(1000000, log);
    std::vector<uint16_t> atTheMatch;
    for (int i = 0; i < 120 && c.bonds().find(second) < 0; i++) {
        k.inject(k.mgmt, mgmtEvent(kMgmtEvDeviceFound, 0, advertised(second, "SMKSYNTH")));
        atTheMatch.clear();
        settle(c, k, s, now, &atTheMatch);
        now += 100000;
    }
    expect("found after the first half minute, the connection does not wait for the slow scan", contains(atTheMatch, kMgmtSetSystemConfig) && contains(atTheMatch, kMgmtAddDevice));
    linkFrom(second);
    expect("switched on again under a new address it comes back by itself", s.ups == 2 && c.status().links == 1 && c.bonds().size() == 1 && c.bonds().find(second) >= 0);

    powerOff(second);
    log.clear();
    runFor(3 * kBleSeekPauseUs, log);
    c.requestPairing(now);
    settle(c, k, s, now);
    k.inject(k.mgmt, mgmtEvent(kMgmtEvDeviceFound, 0, advertised(third, "SMKSYNTH")));
    settle(c, k, s, now);
    now += kBlePairPickUs + 1000;
    settle(c, k, s, now);
    linkFrom(third);
    expect("pairing it by hand replaces its old address too", s.ups == 3 && c.bonds().size() == 1 && c.bonds().find(third) >= 0);

    powerOff(third);
    now += kBleFastReconnectUs + 1000000;
    log.clear();
    runFor(60000000, log);
    const long searches = std::count(log.begin(), log.end(), kMgmtStartDiscovery);
    expect("after the first half minute it searches 1.5 s in about 9.5", searches >= 5 && searches <= 8);

    linkFrom(third);
    settle(c, k, s, now);
    const bool playing = c.status().links == 1;
    c.partWithKeyboards(now);
    const bool waits = !c.parted();
    log = answerMgmt(k, 0);
    drive(c, k, s, now);
    const std::vector<uint16_t> rest = answerMgmt(k, 0);
    log.insert(log.end(), rest.begin(), rest.end());
    drive(c, k, s, now);
    const bool waitsForTheKeyboard = !c.parted();
    std::vector<uint16_t> after;
    powerOff(third);
    runFor(20000000, after);
    expect("before a planned restart the keyboard is disconnected, not left to notice", playing && waits && log == std::vector<uint16_t>({ kMgmtRemoveDevice, kMgmtDisconnect }));
    expect("the restart waits until the keyboard has gone, and nothing calls it back", waitsForTheKeyboard && c.parted() && !contains(after, kMgmtAddDevice) && !contains(after, kMgmtStartDiscovery));
    expect("a planned goodbye keeps the pairing", c.bonds().find(third) >= 0);
}

static int defaultPasskey(const char* name) { return std::strstr(name, "SMK-37") ? 123456 : -1; }

struct PairingBench {
    FakeKernel k;
    Sink s;
    BleMidiSettings settings;
    BleMidiCentral c;
    int64_t now = 1000000;
    BleAddress kb = keyboardAddress();
    std::vector<std::vector<uint8_t>> sentPasskeys;
    std::vector<uint16_t> seen;

    static BleMidiSettings make() {
        BleMidiSettings m;
        m.recognisesName = recognises;
        m.defaultPasskey = defaultPasskey;
        return m;
    }

    PairingBench() : settings(make()), c(k, settings) { c.start(now); run(); }

    void run() {
        for (int round = 0; round < 64; round++) {
            drive(c, k, s, now);
            for (auto& cmd : k.fds[k.mgmt].sent) {
                if (opcodeOf(cmd) == kMgmtUserPasskeyReply) sentPasskeys.push_back(cmd);
            }
            const std::vector<uint16_t> ops = answerMgmt(k, 0);
            seen.insert(seen.end(), ops.begin(), ops.end());
            if (ops.empty() && k.fds[k.mgmt].inbound.empty()) break;
            now += 100;
        }
    }

    void event(uint16_t code, std::vector<uint8_t> tail = {}) {
        std::vector<uint8_t> p = addressBytes(kb);
        p.insert(p.end(), tail.begin(), tail.end());
        k.inject(k.mgmt, mgmtEvent(code, 0, p));
        run();
    }

    void choose(const std::string& name) {
        c.requestPairing(now);
        run();
        std::vector<uint8_t> found = addressBytes(kb);
        found.push_back((uint8_t)(int8_t)-48);
        found.insert(found.end(), { 0, 0, 0, 0 });
        std::vector<uint8_t> eir = { 17, 0x07 };
        eir.insert(eir.end(), kMidiServiceUuid, kMidiServiceUuid + 16);
        eir.push_back((uint8_t)(name.size() + 1));
        eir.push_back(0x09);
        eir.insert(eir.end(), name.begin(), name.end());
        found.push_back((uint8_t)eir.size());
        found.push_back(0);
        found.insert(found.end(), eir.begin(), eir.end());
        k.inject(k.mgmt, mgmtEvent(kMgmtEvDeviceFound, 0, found));
        run();
        now += kBlePairPickUs + 1000;
        run();
    }

    int connect(Peripheral& p, int rounds = 40) {
        const int fd = k.make();
        k.accepts.push_back({ fd, kb });
        converse(c, k, s, p, fd, now, rounds);
        return fd;
    }

    uint32_t passkeySent(size_t i) const { return i < sentPasskeys.size() ? readLe32(sentPasskeys[i].data() + 13) : UINT32_MAX; }
};

static void testPasskeys() {
    {
        PairingBench b;
        b.choose("SMK-37 Pro_BLE");
        Peripheral p;
        p.name = "SMK-37 Pro_BLE";
        p.requireEncryption = true;
        const int fd = b.connect(p, 10);
        expect("a first encryption request asks for ordinary security, which lets the keyboard choose a passkey", b.k.raised.size() == 1 && !b.k.raised[0]);
        b.event(kMgmtEvUserPasskeyRequest);
        expect("an SMK-37 is tried with 123456 first", b.passkeySent(0) == 123456 && b.c.pairing() == BlePairing::Connecting);
        b.event(kMgmtEvAuthFailed, { 5 });
        expect("a refused passkey asks the player for one", b.c.pairing() == BlePairing::NeedsPasskey);
        b.k.fds[fd].hangup = true;
        b.run();
        expect("the dropped link keeps waiting for the passkey", b.c.pairing() == BlePairing::NeedsPasskey && b.c.bonds().size() == 0);
        PasskeyPad pad;
        pad.show(true);
        uint32_t passkey = 0;
        bool whole = false;
        for (int digit : { 0, 4, 2, 4, 2, 7 }) whole = pad.press(kPasskeyPadNotes[digit], passkey);
        expect("six pads enter a passkey with its leading zero", whole && passkey == 42427);
        b.c.enterPasskey(passkey, b.now);
        Peripheral again = p;
        const int second = b.connect(again, 10);
        b.event(kMgmtEvUserPasskeyRequest);
        expect("the entered passkey answers the next request", b.passkeySent(1) == 42427 && b.c.pairing() == BlePairing::Connecting);
        b.k.fds[second].securityPending = false;
        again.encrypted = true;
        converse(b.c, b.k, b.s, again, second, b.now);
        expect("the keyboard plays once its own passkey is accepted", b.c.pairing() == BlePairing::Paired && b.s.ups == 1);
        const BleMidiStatus st = b.c.status();
        expect("status lists the remembered keyboard as connected", st.bonds == 1 && st.keyboards[0].connected && !std::strcmp(st.keyboards[0].name, "SMK-37 Pro_BLE"));

        b.event(kMgmtEvUserPasskeyRequest);
        b.event(kMgmtEvUserPasskeyRequest);
        expect("a passkey request outside pairing never takes the grid", b.c.pairing() == BlePairing::Paired && contains(b.seen, kMgmtUserPasskeyRefuse));

        bleRequests().forget(st.keyboards[0]);
        b.seen.clear();
        bleRequests().take([] {}, [] {}, [](uint32_t) {}, [&](const BleKeyboard& k) {
            BleAddress a;
            std::memcpy(a.b, k.address, 6);
            a.type = k.addressType;
            b.c.forget(a, b.now, b.s);
        }, [](const BleKeyboard&) {});
        b.run();
        expect("forgetting a keyboard drops its link, its keys and the radio's power", b.s.downs == 1 && b.c.bonds().size() == 0 && contains(b.seen, kMgmtUnpairDevice)
               && contains(b.seen, kMgmtRemoveDevice) && contains(b.seen, kMgmtSetPowered) && b.c.status().radio == BleRadio::Unpowered);
    }
    {
        PairingBench b;
        b.choose("Some Keyboard");
        Peripheral p;
        p.name = "Some Keyboard";
        p.requireEncryption = true;
        b.connect(p, 10);
        b.event(kMgmtEvUserPasskeyRequest);
        expect("an unknown keyboard's passkey is never guessed", b.sentPasskeys.empty() && b.c.pairing() == BlePairing::NeedsPasskey);
        b.c.cancelPairing();
        b.run();
        expect("cancelling refuses the waiting request and forgets the keyboard", b.c.pairing() == BlePairing::Idle && contains(b.seen, kMgmtUserPasskeyRefuse) && contains(b.seen, kMgmtUnpairDevice));
    }
    {
        PairingBench b;
        b.choose("Some Keyboard");
        b.event(kMgmtEvUserPasskeyRequest);
        b.now += kBlePasskeyWaitUs + 1000;
        b.run();
        expect("an unanswered passkey request gives up after 90 s", b.c.pairing() == BlePairing::Failed);
    }
    {
        PairingBench b;
        b.choose("SMK-37 Pro_BLE");
        Peripheral p;
        b.connect(p);
        std::vector<uint8_t> ltk = { 1 };
        const auto kbBytes = addressBytes(b.kb);
        ltk.insert(ltk.end(), kbBytes.begin(), kbBytes.end());
        ltk.resize(1 + kMgmtLtkRecordBytes, 7);
        b.k.inject(b.k.mgmt, mgmtEvent(kMgmtEvNewLongTermKey, 0, ltk));
        b.run();
        const bool keyed = b.c.bonds().at(0).hasLtk;
        const uint8_t firstByte = b.c.bonds().at(0).ltk[8];
        std::vector<uint8_t> forged = ltk;
        forged[8] = 2;
        for (size_t i = 16; i < forged.size(); i++) forged[i] = 9;
        b.seen.clear();
        b.k.inject(b.k.mgmt, mgmtEvent(kMgmtEvNewLongTermKey, 0, forged));
        b.run();
        expect("a new key for a remembered keyboard outside pairing is refused, its link closed and the saved key kept", keyed && b.c.bonds().at(0).ltk[8] == firstByte && b.s.downs == 1 && contains(b.seen, kMgmtLoadLongTermKeys));
        const int impostor = b.k.make();
        b.k.accepts.push_back({ impostor, b.kb });
        b.k.inject(impostor, { kAttMtuResponse, 185, 0 });
        b.k.inject(impostor, notification(blePacket(10, { 0x90, 60, 100 })));
        b.run();
        expect("a remembered keyboard must encrypt with its saved key before anything it sends is read", b.k.raised.size() == 1 && b.k.fds[impostor].sent.empty() && b.s.ups == 1 && b.s.delivered.empty());
        b.seen.clear();
        for (int refusal = 0; refusal < kBleKeyRefusalsBeforePause; refusal++) b.event(kMgmtEvDeviceDisconnected, { kMgmtDisconnectAuthFailure });
        expect("a keyboard that lost our key is never paired without the player: it is left alone for a while after three refusals", b.c.bonds().size() == 1 && b.c.bonds().at(0).hasLtk && !contains(b.seen, kMgmtUnpairDevice) && contains(b.seen, kMgmtRemoveDevice));
        const int genuine = b.k.make();
        b.seen.clear();
        b.now += kBleRefusedKeyPauseUs + kBleSecond;
        b.run();
        const bool triedAgain = contains(b.seen, kMgmtAddDevice);
        b.k.savedKeysWork = true;
        b.k.accepts.push_back({ genuine, b.kb });
        Peripheral itself;
        converse(b.c, b.k, b.s, itself, genuine, b.now);
        expect("it is tried again after a minute, so an impostor cannot lock the real keyboard out", triedAgain && b.s.ups == 2);
        b.event(kMgmtEvDeviceDisconnected, { 1 });
        b.k.savedKeysWork = false;
        b.choose("SMK-37 Pro_BLE");
        b.seen.clear();
        b.c.cancelPairing();
        b.run();
        expect("a cancelled re-pairing puts the saved key back", b.c.bonds().size() == 1 && b.c.bonds().at(0).hasLtk && contains(b.seen, kMgmtLoadLongTermKeys) && !contains(b.seen, kMgmtRemoveDevice));
        b.choose("SMK-37 Pro_BLE");
        const bool rekeying = !b.c.bonds().at(0).hasLtk;
        b.k.inject(b.k.mgmt, mgmtEvent(kMgmtEvIndexRemoved, 0, {}));
        b.run();
        expect("losing the controller during a re-pairing keeps the saved key", rekeying && b.c.bonds().at(0).hasLtk && b.c.pairing() == BlePairing::Failed);
        b.k.inject(b.k.mgmt, mgmtEvent(kMgmtEvIndexAdded, 0, {}));
        b.run();
        b.seen.clear();
        b.choose("SMK-37 Pro_BLE");
        expect("the pairing gesture drops the old key and pairs it again", !b.c.bonds().at(0).hasLtk && contains(b.seen, kMgmtUnpairDevice) && contains(b.seen, kMgmtAddDevice) && b.c.pairing() == BlePairing::Connecting);
        std::vector<uint8_t> legacyTheirs = ltk, legacyOurs = ltk;
        legacyTheirs[8] = 0; legacyTheirs[9] = 1; legacyTheirs[20] = 0x55;
        legacyOurs[8] = 0; legacyOurs[9] = 0; legacyOurs[20] = 0x66;
        b.k.inject(b.k.mgmt, mgmtEvent(kMgmtEvNewLongTermKey, 0, legacyTheirs));
        b.k.inject(b.k.mgmt, mgmtEvent(kMgmtEvNewLongTermKey, 0, legacyOurs));
        b.run();
        expect("of the two keys of an older keyboard the one we connect with is kept", b.c.bonds().at(0).hasLtk && b.c.bonds().at(0).ltk[12] == 0x55);
    }
    {
        PairingBench b;
        b.choose("Some Keyboard");
        Peripheral p;
        const int fd = b.connect(p, 2);
        b.seen.clear();
        b.c.cancelPairing();
        b.run();
        const bool dropped = !b.k.fds[fd].open && contains(b.seen, kMgmtRemoveDevice) && contains(b.seen, kMgmtUnpairDevice) && b.c.status().radio == BleRadio::Unpowered;
        const int later = b.k.make();
        b.k.accepts.push_back({ later, b.kb });
        b.run();
        b.choose("Some Keyboard");
        std::vector<uint8_t> early = { 1 };
        const auto addr = addressBytes(b.kb);
        early.insert(early.end(), addr.begin(), addr.end());
        early.resize(1 + kMgmtLtkRecordBytes, 7);
        b.k.inject(b.k.mgmt, mgmtEvent(kMgmtEvNewLongTermKey, 0, early));
        b.run();
        const bool bonded = b.c.bonds().size() == 1;
        b.c.cancelPairing();
        b.run();
        expect("a new keyboard cancelled after its key arrived is forgotten", bonded && b.c.bonds().size() == 0);
        expect("a cancelled keyboard is dropped, removed and not let back in", dropped && !b.k.fds[later].open && b.c.bonds().size() == 0 && b.s.ups == 0);
    }
    {
        PairingBench b;
        b.choose("Some Keyboard");
        b.event(kMgmtEvUserPasskeyRequest);
        for (int again = 0; again < 4; again++) {
            b.now += 25 * kBleSecond;
            b.event(kMgmtEvUserPasskeyRequest);
        }
        expect("a keyboard that keeps asking cannot hold the grid past 90 s", b.c.pairing() == BlePairing::Failed);
    }
    {
        PairingBench b;
        parseBleAddress("5A:11:22:33:44:55", kMgmtAddressLeRandom, b.kb);
        b.choose("Some Keyboard");
        expect("a keyboard with a changing address is connected by pairing it", isResolvablePrivateAddress(b.kb) && contains(b.seen, kMgmtPairDevice) && !contains(b.seen, kMgmtAddDevice));
        b.k.inject(b.k.mgmt, complete(kMgmtPairDevice, 0, addressBytes(b.kb), 0x04));
        b.run();
        expect("a refused connection fails the pairing at once", b.c.pairing() == BlePairing::Failed);
    }
    {
        PairingBench b;
        b.choose("SMK-37 Pro_BLE");
        Peripheral p;
        b.connect(p);
        b.event(kMgmtEvDeviceDisconnected, { 1 });
        const bool scanning = b.c.nextWakeUs() < INT64_MAX;
        bleRequests().forget(b.c.status().keyboards[0]);
        BleAddress gone = b.kb;
        b.c.forget(gone, b.now, b.s);
        b.run();
        b.now += kBleFastReconnectUs + kBleSecond;
        b.run();
        expect("an unpowered radio leaves no deadline behind, so the control loop sleeps", scanning && b.c.nextWakeUs() == INT64_MAX);
        RadioPad pad(true);
        pad.showResult(true, 1000);
        expect("the pairing result light is timed once and then sleeps", pad.msUntilLightChange(2000) == 2000 && pad.msUntilLightChange(4000) == UINT_MAX);
        PasskeyPad keys;
        keys.show(true);
        uint32_t passkey = 0;
        const bool before = keys.takesRelease(34);
        keys.press(34, passkey);
        keys.show(false);
        expect("the passkey pads take only the releases of their own presses", !before && keys.takesRelease(34) && !keys.takesRelease(34));
    }
    BleRequests r;
    int pairs = 0, cancels = 0;
    uint32_t got = 0;
    r.requestPairing();
    const bool refused = !r.enterPasskey(1000000);
    r.enterPasskey(7);
    for (int i = 0; i < 2; i++) r.take([&] { pairs++; }, [&] { cancels++; }, [&](uint32_t v) { got += v; }, [](const BleKeyboard&) {}, [](const BleKeyboard&) {});
    expect("each page request is taken once, and a seven-digit passkey is refused", pairs == 1 && cancels == 0 && got == 7 && refused);
}

static void testStatusAndConfig() {
    BleMidiStatus s;
    char out[448] = "x";
    writeBleStatusField(s, out, sizeof out);
    expect("a board without Bluetooth reports no Bluetooth status", !out[0]);
    s.radio = BleRadio::Connected;
    s.intervalUs = 7500;
    s.late = s.onTime = s.packets = s.reconnects = s.maxHeldUs = UINT32_MAX;
    std::memset(s.name, 'n', sizeof s.name - 1);
    writeBleStatusField(s, out, sizeof out);
    const std::string text = out;
    expect("the longest status field is whole", text.rfind("\"ble_midi\":{", 0) == 0 && text.size() < sizeof out - 1 && text.substr(text.size() - 3) == "\"},");
    BleMidiConfig c;
    expect("a keyboard is only sent our clock when asked to", !c.clockToKeyboard && parseBleMidiConfigLine("keyboard_follows_our_clock = on\n", c) && c.clockToKeyboard);
    expect("the settings read on, off and the interval", parseBleMidiConfigLine("ble_midi = off\n", c) && !c.enabled && parseBleMidiConfigLine("ble_midi_dejitter = off\n", c) && !c.dejitter
           && parseBleMidiConfigLine(" ble_midi_interval_ms = 11.25\n", c) && c.intervalFloorUnits == 9 && !parseBleMidiConfigLine("# ble_midi = on\n", c));
}

static void testBoards(const char* folder) {
    const std::string path = std::string(folder) + "/ble-board-compatible";
    const std::string noRadio = std::string(folder) + "/ble-no-radio", radio = std::string(folder) + "/ble-radio";
    mkdir(noRadio.c_str(), 0700);
    mkdir(radio.c_str(), 0700);
    mkdir((radio + "/hci0").c_str(), 0700);
    auto boardSays = [&](const std::string& compatible) {
        FILE* f = std::fopen(path.c_str(), "w");
        if (!f) return -1;
        std::fwrite(compatible.data(), 1, compatible.size(), f);
        std::fclose(f);
        return boardHasBluetoothMidi(path.c_str(), noRadio.c_str()) ? 1 : 0;
    };
    using namespace std::string_literals;
    expect("a Raspberry Pi has Bluetooth MIDI", boardSays("raspberrypi,4-model-b\0brcm,bcm2711\0"s) == 1);
    expect("an Orange Pi Prime with no controller in the kernel has none", boardSays("xunlong,orangepi-prime\0allwinner,sun50i-h5\0"s) == 0);
    expect("a board whose kernel has a controller has it, whatever its name", boardHasBluetoothMidi(path.c_str(), radio.c_str()));
    std::remove(path.c_str());
    expect("a machine without a device tree keeps its own radio, controller or not", !boardHasBluetoothMidi(path.c_str(), radio.c_str()));
    rmdir((radio + "/hci0").c_str());
    rmdir(radio.c_str());
    rmdir(noRadio.c_str());
    RadioPad pi(true), prime(false);
    pi.press(1000, false);
    prime.press(1000, false);
    expect("holding the radio pad 1 s wakes Wi-Fi on every board", pi.poll(2000) == RadioRequest::WakeWifi && prime.poll(2000) == RadioRequest::WakeWifi);
    expect("holding it 3 s pairs only where Bluetooth MIDI exists", pi.poll(4000) == RadioRequest::PairBluetooth && prime.poll(4000) == RadioRequest::None && prime.msUntilNextStage(4000) == UINT_MAX);
}

static void measureCost() {
    BleMidiPacketReader r;
    BleMidiTimeline t;
    t.reset(8500, true);
    BleEventQueue<kBleQueueDepth> q;
    const std::vector<uint8_t> pkt = blePacket(100, { 0x90, 60, 100 });
    const int n = 200000;
    unsigned sink = 0;
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < n; i++) {
        std::vector<uint8_t> p = pkt;
        p[1] = (uint8_t)(0x80 | (i & 0x7F));
        r.read(p.data(), p.size(), [&](const BleMidiEvent& e) {
            const BleTimedEvent te = t.place(e, 1000000 + (int64_t)i * 1000);
            q.push(te);
            sink += q.front().bytes[1];
            q.pop();
        }, [](uint16_t, const uint8_t*, size_t) {});
    }
    const double ns = std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - start).count() / n;
    std::printf("\n  parse + timestamp + schedule: %.0f ns per BLE-MIDI packet on this host (%u)\n", ns, sink & 1);
    expect("host processing per packet stays under 5 us", ns < 5000);
}

static std::set<std::string> mountedFolders;
static std::mutex mountedFoldersMutex;

static bool pretendMounted(const std::string& dir) {
    std::lock_guard<std::mutex> lock(mountedFoldersMutex);
    return mountedFolders.count(dir) > 0;
}

static void pretendMount(const std::string& dir, bool on) {
    std::lock_guard<std::mutex> lock(mountedFoldersMutex);
    if (on) mountedFolders.insert(dir);
    else mountedFolders.erase(dir);
}

static bool within(int ms, const std::function<bool()>& reached) {
    for (int waited = 0; waited < ms; waited += 10) {
        if (reached()) return true;
        usleep(10000);
    }
    return reached();
}

static void testLastingStore(const char* folder) {
    const std::string root = std::string(folder) + "/ble-store-" + std::to_string(getpid());
    BleStorePlaces places;
    places.bootMedia = { root + "/card" };
    places.drive = root + "/drive";
    places.runtime = root + "/runtime.conf";
    places.mounted = pretendMounted;
    for (const std::string& dir : { root, places.bootMedia[0], places.drive }) mkdir(dir.c_str(), 0755);
    const std::string cardFile = places.bootMedia[0] + "/" + kBleStoreFileName;

    BleBondBook book;
    std::snprintf(book.remember(keyboardAddress()).name, sizeof(BleBond::name), "SMK-dee");
    const std::string text = book.serialize();
    std::string read;
    {
        BleBondWriter writer(places);
        writer.save(text);
        expect("with no card and no drive only the memory copy is written and it does not count as saved",
               within(2000, [&] { return readWholeFile(places.runtime.c_str(), read) && read == text; }) && !within(200, [&] { return writer.saved() > 0; })
               && access(places.driveFile().c_str(), F_OK) != 0 && access(cardFile.c_str(), F_OK) != 0);
        pretendMount(places.drive, true);
        writer.save(text);
        expect("a mounted USB drive keeps the pairings in the performances folder",
               within(2000, [&] { return writer.saved() == 1; }) && readWholeFile(places.driveFile().c_str(), read) && read == text);
    }
    unlink(places.runtime.c_str());
    pretendMount(places.drive, false);
    {
        BleBondBook none;
        BleBondWriter writer(places);
        expect("after a power cut nothing is remembered until the drive is there", !loadBleBonds(none, nullptr, places));
        writer.seekOnDrive();
        std::string found;
        expect("an unmounted drive gives nothing", !within(200, [&] { return writer.takeFound(found); }));
        pretendMount(places.drive, true);
        writer.seekOnDrive();
        expect("the drive's pairings are found once it is mounted", within(2000, [&] { return writer.takeFound(found); }) && found == text);

        FakeKernel k;
        Sink s;
        BleMidiSettings settings;
        settings.recognisesName = recognises;
        BleMidiCentral c(k, settings);
        int64_t now = 1000000;
        c.start(now);
        std::vector<uint16_t> boot, late;
        settle(c, k, s, now, &boot);
        const bool adopted = c.adoptSavedPairings(found, now);
        settle(c, k, s, now, &late);
        expect("pairings that arrive after the start power the radio and look for the keyboard",
               !contains(boot, kMgmtSetPowered) && adopted && contains(late, kMgmtSetPowered) && contains(late, kMgmtAddDevice) && contains(late, kMgmtLoadLongTermKeys));
        expect("pairings already in use are never replaced by the drive's", !c.adoptSavedPairings(found, now));
    }
    pretendMount(places.bootMedia[0], true);
    {
        BleBondWriter writer(places);
        writer.save(text);
        BleBondBook again;
        std::string from;
        expect("a mounted boot card is used first and read back at the start",
               within(2000, [&] { return writer.saved() == 1; }) && loadBleBonds(again, &from, places) && from == cardFile && again.find(keyboardAddress()) >= 0);
    }
    for (const std::string& file : { cardFile, places.driveFile(), places.runtime }) unlink(file.c_str());
    for (const std::string& dir : { places.drive + "/" + places.driveFolder, places.drive, places.bootMedia[0], root }) rmdir(dir.c_str());
}

int main(int argc, char** argv) {
    for (int i = 1; i < argc; i++) if (!std::strcmp(argv[i], "--wrong-expectation")) wrongExpectation = true;
    testPacketReader();
    testTimeline();
    testStore();
    testLastingStore(argc > 1 && argv[1][0] != '-' ? argv[1] : ".");
    testChoosingAnUnrecognisedKeyboard();
    testCentral();
    testKeyboardWithoutBonds();
    testPasskeys();
    testStatusAndConfig();
    testBoards(argc > 1 && argv[1][0] != '-' ? argv[1] : ".");
    measureCost();
    std::printf("\n%s: %d failure(s)\n", failures ? "FAIL" : "PASS", failures);
    return failures ? 1 : 0;
}
