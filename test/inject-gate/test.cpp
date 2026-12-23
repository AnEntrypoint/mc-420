#include "../../src/control/inject_server.h"

#include <arpa/inet.h>
#include <poll.h>
#include <time.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <string>
#include <vector>

static int failures = 0;
static void expect(const char* what, bool ok) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) failures++;
}

struct Fed {
    aloop::InjectGate::Verdict verdict;
    std::vector<uint8_t> passed;
};

static Fed feedAll(bool needsToken, const std::string& token, const std::vector<std::vector<uint8_t>>& chunks) {
    aloop::InjectGate gate;
    gate.reset(needsToken, token);
    Fed out{ gate.verdict(), {} };
    for (const auto& c : chunks)
        out.verdict = gate.feed(c.data(), c.size(), [&](const uint8_t* b, size_t n) { out.passed.insert(out.passed.end(), b, b + n); });
    return out;
}

static std::vector<uint8_t> bytes(const std::string& s) { return std::vector<uint8_t>(s.begin(), s.end()); }
static const std::vector<uint8_t> kClearAll{ 0x90, 0x5B, 0x7F };

struct Listening {
    aloop::InjectServer server;
    uint16_t port = 0;
    std::string heard;
    int opened = 0, gone = 0;

    Listening() {
        expect("the server listens", server.listenOn(0));
        sockaddr_in at{};
        socklen_t size = sizeof at;
        getsockname(server.listener(), (sockaddr*)&at, &size);
        port = ntohs(at.sin_port);
    }
    int connects() const {
        const int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
        sockaddr_in to{};
        to.sin_family = AF_INET;
        to.sin_port = htons(port);
        inet_pton(AF_INET, "127.0.0.1", &to.sin_addr);
        expect("a client connects", connect(fd, (sockaddr*)&to, sizeof to) == 0);
        return fd;
    }
    double turn(int waitMs) {
        pollfd at[2] = { { server.listener(), POLLIN, 0 }, { server.client(), POLLIN, 0 } };
        poll(at, 2, waitMs);
        timespec from{}, to{};
        clock_gettime(CLOCK_MONOTONIC, &from);
        server.service(at[0].revents, at[1].revents, [] { return std::string(); }, [&] { opened++; }, [&] { gone++; },
            [&](const uint8_t* bytes, size_t n) { heard.append((const char*)bytes, n); });
        clock_gettime(CLOCK_MONOTONIC, &to);
        return (double)(to.tv_sec - from.tv_sec) * 1e3 + (double)(to.tv_nsec - from.tv_nsec) / 1e6;
    }
};

static bool sends(int fd, const std::string& text) { return write(fd, text.data(), text.size()) == (ssize_t)text.size(); }

static void aNewClientNeverStopsTheLoop() {
    alarm(20);
    Listening l;
    const int first = l.connects();
    l.turn(1000);
    expect("the first client is taken", l.opened == 1 && l.server.client() >= 0);
    expect("its socket never blocks", fcntl(l.server.client(), F_GETFL) & O_NONBLOCK);
    expect("it is not inherited by programs the MC-420 starts", fcntl(l.server.client(), F_GETFD) & FD_CLOEXEC);
    expect("the first client sends", sends(first, "\x90\x05\x7f"));
    const int second = l.connects();
    usleep(50000);
    const double both = l.turn(1000);
    expect("old bytes and a new client in one wake: the loop goes on at once", both < 50.0 && l.gone == 1 && l.opened == 2);
    expect("and the bytes of the client that was replaced are not taken for the new one's", l.heard.empty());
    expect("the new client sends", sends(second, "\x90\x06\x7f"));
    l.turn(1000);
    expect("and is heard", l.heard == "\x90\x06\x7f");
    const double nothing = [&] {
        timespec from{}, to{};
        clock_gettime(CLOCK_MONOTONIC, &from);
        l.server.service(0, POLLIN, [] { return std::string(); }, [] {}, [&] { l.gone++; }, [](const uint8_t*, size_t) {});
        clock_gettime(CLOCK_MONOTONIC, &to);
        return (double)(to.tv_sec - from.tv_sec) * 1e3 + (double)(to.tv_nsec - from.tv_nsec) / 1e6;
    }();
    expect("a wake without bytes neither blocks nor ends the connection", nothing < 50.0 && l.gone == 1 && l.server.client() >= 0);
    close(second);
    l.turn(1000);
    expect("a client that hangs up lets go", l.gone == 2 && l.server.client() < 0);
    close(first);
    alarm(0);
}

static void aClientThatVanishesLetsGo(bool answersAreLost) {
    alarm(30);
    Listening l;
    const int client = l.connects();
    l.turn(1000);
    expect("the client presses", sends(client, "\x90\x51\x7f"));
    l.turn(1000);
    expect("and is heard", l.heard.size() == 3);
    if (answersAreLost && system("ip link set lo down") != 0) {
        expect("the link goes down", false);
        return;
    }
    timespec from{}, now{};
    clock_gettime(CLOCK_MONOTONIC, &from);
    double seconds = 0.0;
    while (l.gone == 0 && seconds < 8.0) {
        l.turn(100);
        clock_gettime(CLOCK_MONOTONIC, &now);
        seconds = (double)(now.tv_sec - from.tv_sec) + (double)(now.tv_nsec - from.tv_nsec) / 1e9;
    }
    if (answersAreLost) {
        std::printf("     let go %.1f s after the link was lost\n", seconds);
        expect("a client whose link is lost lets go within four seconds, without having closed", l.gone == 1 && seconds > 1.0 && seconds < 4.5);
    } else {
        expect("a client that holds a pad for eight seconds and says nothing keeps it", l.gone == 0 && l.server.client() >= 0);
    }
    close(client);
    alarm(0);
}

static void aSilentSenderIsGivenAFixedTime() {
    aloop::HoldsOfASilentSender holds;
    holds.heard(0xFFFFFF00u);
    expect("a sender by datagrams has two seconds from its last bytes", holds.msUntilTheyEnd(0xFFFFFF00u) == 2000 && holds.msUntilTheyEnd(0xFFFFFF00u + 1999u) == 1);
    expect("then its holds end, also where the clock wraps", holds.msUntilTheyEnd(0xFFFFFF00u + 2000u) == 0 && holds.msUntilTheyEnd(0xFFFFFF00u + 90000u) == 0);
}

int main(int argc, char** argv) {
    if (argc > 1 && std::string(argv[1]) == "--link-lost") {
        expect("the loopback link comes up", system("ip link set lo up") == 0);
        aClientThatVanishesLetsGo(true);
        std::printf(failures ? "inject-gate link lost: FAIL\n" : "inject-gate link lost: PASS\n");
        return failures ? 1 : 0;
    }
    aNewClientNeverStopsTheLoop();
    aClientThatVanishesLetsGo(false);
    aSilentSenderIsGivenAFixedTime();

    using V = aloop::InjectGate::Verdict;
    const std::string token = "d5c3612a";

    Fed stranger = feedAll(true, token, { kClearAll });
    expect("a Wi-Fi client that sends CLEAR_ALL without the token is refused and nothing passes", stranger.verdict == V::Refused && stranger.passed.empty());

    Fed wrong = feedAll(true, token, { bytes("d5c3612b\n"), kClearAll });
    expect("a wrong token is refused and nothing passes", wrong.verdict == V::Refused && wrong.passed.empty());

    Fed prefix = feedAll(true, token, { bytes("d5c3612\n"), kClearAll });
    expect("a prefix of the token is refused", prefix.verdict == V::Refused && prefix.passed.empty());

    std::vector<uint8_t> joined = bytes(token + "\n");
    joined.insert(joined.end(), kClearAll.begin(), kClearAll.end());
    Fed right = feedAll(true, token, { joined });
    expect("the right token opens the connection and the MIDI after it passes byte for byte", right.verdict == V::Open && right.passed == kClearAll);

    Fed split = feedAll(true, token, { bytes("d5c3"), bytes("612a\r"), bytes("\n"), kClearAll });
    expect("a token split across reads, ending CRLF, still opens", split.verdict == V::Open && split.passed == kClearAll);

    Fed noToken = feedAll(true, "", { bytes("\n"), kClearAll });
    expect("with no token configured an untrusted connection is refused even with an empty line", noToken.verdict == V::Refused && noToken.passed.empty());

    Fed endless = feedAll(true, token, { std::vector<uint8_t>(300, 'a'), kClearAll });
    expect("a line longer than 256 bytes is refused", endless.verdict == V::Refused && endless.passed.empty());

    Fed wired = feedAll(false, token, { kClearAll });
    expect("loopback and wired connections pass MIDI with no token", wired.verdict == V::Open && wired.passed == kClearAll);

    Fed wiredWithLine = feedAll(false, token, { bytes(token + "\n"), kClearAll });
    expect("a wired client that sends the token line anyway has it skipped, not parsed as MIDI", wiredWithLine.verdict == V::Open && wiredWithLine.passed == kClearAll);

    expect("the comparison needs equal length", !aloop::sameSecret("abc", "abcd") && aloop::sameSecret("abcd", "abcd") && !aloop::sameSecret("", ""));
    expect("the loopback interface is not wireless", !aloop::interfaceIsWireless("lo"));

    using Kind = aloop::RemoteTokenChoice::Kind;
    auto chosen = [](std::initializer_list<const char*> lines) {
        aloop::RemoteTokenChoice choice;
        for (const char* line : lines) aloop::RemoteTokenChoice::parseLine(line, choice);
        return choice;
    };
    expect("a configuration without a token line means the device's own token", chosen({ "[remote]\n", "# token =\n", "#token = old\n", "tokens = 3\n" }).kind == Kind::Device);
    expect("an empty token line switches it off", chosen({ "token =\n" }).kind == Kind::Off && chosen({ "  token=" }).kind == Kind::Off);
    const aloop::RemoteTokenChoice own = chosen({ "token = first\n", " token = second \r\n" });
    expect("an owner's token stays theirs, and the last line counts", own.kind == Kind::Owner && own.owner == "second");

    char folder[] = "/tmp/inject-gate.XXXXXX";
    const std::string path = std::string(mkdtemp(folder)) + "/remote-token";
    auto put = [&path](const std::string& text) { FILE* f = std::fopen(path.c_str(), "wb"); std::fwrite(text.data(), 1, text.size(), f); std::fclose(f); };
    aloop::RemoteToken device;
    device.choose({}, path);
    expect("before the device has made its token nobody gets in", device.current().empty() && !aloop::sameSecret("", device.current()));
    const std::string one(32, 'a'), two(32, 'b');
    put(one + "\n");
    const bool first = device.current() == one;
    put(two + "\n");
    expect("a new token counts at once, without a restart", first && device.current() == two);
    for (const std::string& bad : { std::string("short"), std::string(31, 'a'), std::string(32, 'G'), std::string(300, 'a') }) {
        put(bad);
        expect("a damaged token file lets nobody in", device.current().empty());
    }
    device.choose({ Kind::Owner, "mine" }, path);
    expect("the owner's token wins over the device's", device.current() == "mine");
    device.choose({ Kind::Off, {} }, path);
    expect("switched off there is none", device.off() && device.current().empty());
    std::remove(path.c_str());
    rmdir(folder);

    std::printf(failures ? "inject-gate: FAIL\n" : "inject-gate: PASS\n");
    return failures ? 1 : 0;
}
