#include "flight_recorder.h"
#include "looper_commands.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

using namespace aloop;

namespace {
int failures = 0;
bool planted = false;
void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) failures++;
}
bool sameTouch(const FlightRecord& r, uint64_t frame, int source, const MidiMsg& m, int lane, int64_t ago) {
    const MidiMsg read = touchOf(r);
    return r.kind == FlightKind::Touch && r.frame() == frame && r.from == source && read.type == m.type && read.channel == m.channel && read.d1 == m.d1 && read.d2 == m.d2 && laneOf(r) == lane && agoOf(r) == ago;
}

void aPressComesBackAsItWas(const std::string& path) {
    const MidiMsg m{ 0x90, 15, 88, 127 };
    std::vector<FlightRecord> read;
    {
        FlightRing ring;
        ring.note(touchRecord(1, 2, m, 0, 3));
        check(!ring.on() && ring.written() == 0, "a recorder that is not open keeps nothing and costs nothing");
        check(ring.open(path, 8, 48000) && ring.on() && FlightRing::read(path, read) && read.empty(), "a fresh one is empty");
        ring.note(touchRecord(0x123456789abull, 7, m, 1, 1234567, true));
        ring.note(touchRecord(5, 7, m, 1, planted ? 4 : -9));
        ring.note(touchRecord(5, 7, m, 1, 99000000));
        check(FlightRing::read(path, read) && read.size() == 3 && sameTouch(read[0], 0x123456789abull, 7, m, 1, 1234567) && playedByTheMap(read[0]) && !playedByTheMap(read[1]), "frame, source, message, lane and age of a press come back to the bit");
        check(read.size() == 3 && agoOf(read[1]) == 0 && agoOf(read[2]) == 0xffffff, "an age that cannot be is held at the ends");
    }
    check(momentOf(handledRecord(9, FlightKind::Touch, 1234567890123456)) == 1234567890123456 && handledRecord(9, FlightKind::Touch, 1).from == (uint8_t)FlightKind::Touch, "what was handled says its cause and its moment");
    check(FlightRing::read(path, read) && read.size() == 3, "it is still there when the program is gone");
    FlightRing next;
    check(next.open(path, 8, 48000) && FlightRing::read(FlightRing::before(path), read) && read.size() == 3 && FlightRing::read(path, read) && read.empty(), "the next start puts it aside and begins anew");
    for (int i = 0; i < 20; i++) next.note(touchRecord((uint64_t)i, 0, m, 0, 0));
    check(FlightRing::read(path, read) && !read.empty() && read.size() >= 7 && read.back().frame() == 19 && read.front().frame() == 20 - read.size(), "when it is full the oldest go first");
}

void whatTheBenchReadsStaysAsItIs(const std::string& path) {
    ::setenv("ALOOP_SHARED_POOL", "/dev/shm/aloop-pool", 1);
    check(flightPath("presses") == "/dev/shm/aloop-pool-flight-presses" && FlightRing::before(flightPath("blocks")) == "/dev/shm/aloop-pool-flight-blocks-before", "the files stand beside the sample pool under their names");
    {
        FlightRing ring;
        ring.open(path, 8, 48000);
        ring.note(touchRecord(5, 7, { 0x90, 15, 88, 127 }, 1, 3));
    }
    unsigned char bytes[80] = {};
    FILE* const f = std::fopen(path.c_str(), "rb");
    const size_t got = std::fread(bytes, 1, sizeof bytes, f);
    std::fclose(f);
    const auto number = [&](size_t at) { uint32_t n; std::memcpy(&n, bytes + at, sizeof n); return n; };
    check(got == sizeof bytes && std::memcmp(bytes, "MC420FLT", 8) == 0 && number(8) == 1 && number(12) == 8 && number(16) == 48000 && number(20) == 16 && number(24) == 1, "the head says MC420FLT, version 1, places, sample rate, bytes of a record and how many were written");
    check(number(64) == 5 && bytes[70] == 4 && bytes[71] == 7 && bytes[72] == 0x90 && bytes[74] == 88, "a record says its frame, kind, source and message in this order");
    check((int)FlightKind::Handled == 7 && (int)FlightKind::AllLetGo == 10 && (int)FlightKind::SelfTestRuns == 11 && (int)FlightKind::CommandTaken == 32 && (int)FlightKind::LoopsReturned == 40 && (int)FlightKind::Block == 64 && (int)FlightKind::Moment == 66, "every kind keeps its number");
}

void aBrokenFileIsRefused(const std::string& path) {
    std::vector<FlightRecord> read;
    for (const char* const words : { "", "short", "MC420FLTxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx" }) {
        FILE* const f = std::fopen(path.c_str(), "w");
        std::fputs(words, f);
        std::fclose(f);
        check(!FlightRing::read(path, read) && read.empty(), "a broken file is refused");
    }
    FlightRing ring;
    check(!ring.open(path, 12, 48000) && !ring.open("", 8, 48000) && !ring.open("/nowhere/at/all", 8, 48000) && !ring.on(), "a size that is no power of two and a place that is not there are refused");
}

void readingNeverHoldsTheWriter(const std::string& path) {
    FlightRing ring;
    check(ring.open(path, 1024, 48000), "a ring to read while it is written");
    std::atomic<bool> ends{ false };
    std::thread writer([&] { for (uint64_t i = 1; !ends.load(std::memory_order_relaxed); i++) { ring.note(commandRecord(i, FlightKind::CommandTaken, (int)(i & 7), (int)(i % 20), (float)(i & 1023))); std::this_thread::yield(); } });
    bool whole = true;
    std::vector<FlightRecord> read;
    for (int k = 0; k < 2000; k++) {
        whole = FlightRing::read(path, read) && whole;
        for (size_t i = 0; i < read.size(); i++) {
            const uint64_t at = read[i].frame();
            float target;
            std::memcpy(&target, read[i].said + 4, sizeof target);
            whole = whole && read[i].said[0] == (at & 7) && read[i].said[1] == at % 20 && target == (float)(at & 1023) && (i == 0 || at == read[i - 1].frame() + 1);
        }
    }
    ends = true;
    writer.join();
    check(whole, "what is read while it is written is whole and in order");
}

void everyLooperCommandIsNoted(const std::string& path) {
    check(pressesInFlight().open(path, 64, 48000), "the presses' ring opens");
    flightFrame().store(4242);
    pushLooperCommand(LooperCommand::Kind::Finish, 3, 96000.0f);
    std::vector<FlightRecord> read;
    float target = 0.0f;
    const bool there = FlightRing::read(path, read) && read.size() == 1;
    if (there) std::memcpy(&target, read[0].said + 4, sizeof target);
    check(there && read[0].kind == FlightKind::CommandSent && read[0].frame() == 4242 && read[0].said[0] == (uint8_t)LooperCommand::Kind::Finish && read[0].said[1] == 3 && target == 96000.0f, "a command to the loops is noted with the frame it was given at");
}
}

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    planted = argc > 2;
    const std::string folder = argv[1];
    aPressComesBackAsItWas(folder + "/one");
    whatTheBenchReadsStaysAsItIs(folder + "/bench");
    aBrokenFileIsRefused(folder + "/broken");
    readingNeverHoldsTheWriter(folder + "/busy");
    everyLooperCommandIsNoted(folder + "/commands");
    std::printf("flight-recorder: %s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
