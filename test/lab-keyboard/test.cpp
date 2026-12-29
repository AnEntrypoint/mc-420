#include "../../src/control/ble_midi_central.h"
#include "../../src/control/lab_keyboard.h"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

using namespace aloop;

namespace {

int failures = 0;
bool wrongExpectation = false;

void check(bool ok, const char* what) {
    if (wrongExpectation && std::strstr(what, "[negative-control]")) ok = !ok;
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) failures++;
}

int64_t micros() { return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

struct Heard { std::vector<uint8_t> bytes; int64_t pressUs; };

struct Bench {
    static constexpr const char* kToken = "abc123";
    std::string switchPath;
    LinuxBleKernel kernel;
    BleMidiCentral central{ kernel, [] { BleMidiSettings s; s.enabled = false; return s; }() };
    LabKeyboardDoor door;
    std::vector<std::string> up;
    int downs = 0;
    std::vector<Heard> heard;

    explicit Bench(const std::string& dir) : switchPath(dir + "/lab-keyboard-switch"), door(switchPath, 0) { unlink(switchPath.c_str()); }
    ~Bench() { unlink(switchPath.c_str()); }
    void throwSwitch() { if (FILE* f = std::fopen(switchPath.c_str(), "w")) std::fclose(f); }

    void serve(int64_t forMicros = 20000, const std::string& token = kToken) {
        auto sink = makeBleSink([&](int, const char* name) { up.push_back(name); }, [&](int, const uint8_t* b, uint8_t n, int64_t at) { heard.push_back({ { b, b + n }, at }); }, [&](int) { downs++; });
        for (const int64_t until = micros() + forMicros; micros() < until;) {
            std::vector<pollfd> fds;
            central.appendPollFds(fds);
            const size_t own = fds.size();
            door.appendPollFds(fds);
            poll(fds.data(), (nfds_t)fds.size(), 1);
            central.service(fds.data(), own, micros(), sink);
            door.service(micros(), token, [&](int fd, const LabKeyboardOffer& o) { central.adoptLabLink(fd, o.name.c_str(), (uint16_t)o.intervalUnits, (uint16_t)o.mtu, micros(), sink); });
            if (door.isOpen() && !door.followSwitch()) central.endLabLinks(micros(), sink);
        }
    }
};

struct Caller {
    int fd = -1;
    explicit Caller(uint16_t port) {
        fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
        sockaddr_in to{};
        to.sin_family = AF_INET;
        to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        to.sin_port = htons(port);
        const int noDelay = 1;
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &noDelay, sizeof noDelay);
        if (connect(fd, reinterpret_cast<const sockaddr*>(&to), sizeof to) != 0) { close(fd); fd = -1; }
    }
    ~Caller() { hangUp(); }
    void hangUp() { if (fd >= 0) close(fd); fd = -1; }
    void say(const std::string& s) { const ssize_t n = send(fd, s.data(), s.size(), MSG_NOSIGNAL); (void)n; }
    void frame(const std::vector<uint8_t>& packet) { say(std::string{ (char)(packet.size() >> 8), (char)packet.size() } + std::string(packet.begin(), packet.end())); }
    std::string hear() {
        char b[4096];
        const ssize_t n = recv(fd, b, sizeof b, MSG_DONTWAIT);
        return n > 0 ? std::string(b, (size_t)n) : n == 0 || errno == ECONNRESET ? "closed" : "";
    }
};

std::vector<uint8_t> packetAt(int64_t us, std::vector<uint8_t> midi) {
    const auto ms = (uint16_t)(us / 1000 & 0x1FFF);
    midi.insert(midi.begin(), { (uint8_t)(0x80 | ms >> 7), (uint8_t)(0x80 | (ms & 127)) });
    return midi;
}

void theDoorIsShutByDefault(const std::string& dir) {
    Bench b(dir);
    check(!b.door.followSwitch() && b.door.port() == 0, "without the switch nothing listens [negative-control]");
    b.throwSwitch();
    check(b.door.followSwitch() && b.door.port() != 0, "the switch opens it");
    for (const char* said : { "wrong\nlink 6 247 SMK\n", "abc123\nlink 5 247 SMK\n", "abc123\nlink 6 247 \n", "abc123\nhello\n" }) {
        Caller c(b.door.port());
        c.say(said);
        b.serve();
        check(c.hear() == "closed" && b.up.empty(), said);
    }
    Caller c(b.door.port());
    c.say("\nlink 6 247 SMK\n");
    b.serve(20000, "");
    check(c.hear() == "closed" && b.up.empty(), "a device without a token lets nobody in");
}

void itIsALinkLikeAnyOther(const std::string& dir) {
    Bench b(dir);
    b.throwSwitch();
    b.door.followSwitch();
    Caller c(b.door.port());
    c.say("abc123\nlink 6 247 SMK-37 Elite\n");
    b.serve();
    check(c.hear() == "ok 7500 244\n" && b.up.size() == 1 && b.up[0] == "SMK-37 Elite", "the keyboard is announced with its name");

    const int64_t pressed = micros();
    const std::vector<uint8_t> press = packetAt(pressed, { 0x99, 36, 100 });
    std::string split{ 0, (char)press.size() };
    split.append(press.begin(), press.begin() + 2);
    c.say(split);
    b.serve(3000);
    check(b.heard.empty(), "half a packet waits");
    c.say(std::string(press.begin() + 2, press.end()));
    b.serve();
    check(b.heard.size() == 1 && b.heard[0].bytes == std::vector<uint8_t>({ 0x99, 36, 100 }) && std::llabs(b.heard[0].pressUs - pressed) < 12000, "a press arrives once, with the time it was made");
    b.heard.clear();
    const std::vector<uint8_t> hello{ 0xF0, 0x7D, 0x4D, 0x34, 1, 0x41, 3, 9, 0, 16, 0xF7 };
    std::vector<uint8_t> first = packetAt(micros(), { hello.begin(), hello.begin() + 6 }), rest{ first[0] };
    rest.insert(rest.end(), hello.begin() + 6, hello.end() - 1);
    rest.insert(rest.end(), { first[1], 0xF7 });
    c.frame(first);
    c.frame(rest);
    b.serve();
    check(b.heard.size() == 1 && b.heard[0].bytes == hello, "a SysEx split over two packets arrives whole");

    const int64_t sendsFrom = micros();
    for (uint8_t v = 0; v < 40; v++) { const uint8_t m[] = { 0xB0, 1, v }; b.central.sendInTurn(0, m, sizeof m, micros()); }
    const int64_t sendsTo = micros();
    b.serve(60000);
    const std::string got = c.hear();
    size_t at = 0, packets = 0, messages = 0;
    bool whole = true;
    while (at + 2 <= got.size()) {
        const size_t n = (size_t)(uint8_t)got[at] << 8 | (uint8_t)got[at + 1];
        whole = whole && n >= 5 && n <= 244 && at + 2 + n <= got.size() && ((uint8_t)got[at + 2] & 0x80);
        for (size_t k = at + 2; k + 1 < at + 2 + n && k + 1 < got.size(); k++) messages += (uint8_t)got[k] == 0xB0 && got[k + 1] == 1;
        at += 2 + n;
        packets++;
    }
    check(whole && at == got.size() && messages == 40 && (int64_t)packets <= 2 + (sendsTo - sendsFrom) / (6 * 1250), "what we send leaves packed, one packet an interval");

    unlink(b.switchPath.c_str());
    b.serve();
    check(b.downs == 1 && c.hear() == "closed" && !b.door.isOpen(), "taking the switch away ends the link");
}

void aLostLinkIsSaidAndTheNextOneReplacesTheLast(const std::string& dir) {
    Bench b(dir);
    b.throwSwitch();
    b.door.followSwitch();
    Caller first(b.door.port());
    first.say("abc123\nlink 9 23 One\n");
    b.serve();
    check(first.hear() == "ok 11250 20\n", "a small packet size is kept");
    Caller second(b.door.port());
    second.say("abc123\nlink 6 247 Two\n");
    b.serve();
    check(first.hear() == "closed" && b.downs == 1 && b.up.size() == 2, "one lab keyboard at a time");
    second.hangUp();
    b.serve();
    check(b.downs == 2, "hanging up is a lost link");
    Caller third(b.door.port());
    third.say("abc123\nlink 6 247 Three\n");
    b.serve();
    third.say(std::string{ (char)0xFF, (char)0xFF });
    b.serve();
    check(b.downs == 3 && third.hear().rfind("ok", 0) == 0, "an impossible length ends it");
}

}

int main(int argc, char** argv) {
    const std::string dir = argc > 1 ? argv[1] : "/tmp";
    wrongExpectation = argc > 2;
    theDoorIsShutByDefault(dir);
    itIsALinkLikeAnyOther(dir);
    aLostLinkIsSaidAndTheNextOneReplacesTheLast(dir);
    std::printf("lab-keyboard: %s\n", failures ? "FAIL" : "ALL PASSED");
    return failures ? 1 : 0;
}
