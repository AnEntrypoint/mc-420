#include "../../src/control/inject_gate.h"

#include <cstdio>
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

int main() {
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

    std::printf(failures ? "inject-gate: FAIL\n" : "inject-gate: PASS\n");
    return failures ? 1 : 0;
}
