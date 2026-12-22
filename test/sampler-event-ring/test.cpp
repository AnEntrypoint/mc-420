#include "sampler/sampler.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <thread>
#include <vector>

namespace {

using aloop::Sampler;
using aloop::samplePool;

constexpr int kFrames = 64;

int failures = 0;

void expect(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) failures++;
}

Sampler::Ev numbered(uint32_t seq) {
    return Sampler::Ev{ (uint8_t)(seq % 13u + 1u), (int16_t)(seq & 0x7fffu), (int16_t)(seq >> 15 & 0x7fffu) };
}

uint32_t numberOf(const Sampler::Ev& ev) {
    return (uint32_t)(uint16_t)ev.note | (uint32_t)(uint16_t)ev.vel << 15;
}

void numberedEventsArriveInOrder(uint32_t count) {
    auto ring = std::make_unique<Sampler::EventRing>();
    std::atomic<uint32_t> retries{0};
    std::thread producer([&] {
        uint32_t spins = 0;
        for (uint32_t seq = 0; seq < count; seq++)
            while (!ring->push(numbered(seq))) { spins++; std::this_thread::yield(); }
        retries.store(spins, std::memory_order_relaxed);
    });
    uint32_t next = 0, wrong = 0;
    Sampler::Ev ev{};
    while (next < count) {
        if (!ring->pop(ev)) { std::this_thread::yield(); continue; }
        const Sampler::Ev want = numbered(next);
        if (numberOf(ev) != (next & 0x3fffffffu) || ev.type != want.type) wrong++;
        next++;
    }
    producer.join();
    std::printf("INFO %u numbered events through the sampler's event ring, %u out of order or torn, the producer waited %u times on a full ring\n",
                count, wrong, retries.load());
    expect(wrong == 0 && ring->empty(), "every numbered event arrives once, whole and in order");
}

void notesFromAnotherThreadNeverStick(uint32_t pairs) {
    if (!samplePool().init(256u * 4096u * sizeof(float))) {
        expect(false, "pool init");
        return;
    }
    auto s = std::make_unique<Sampler>();
    std::vector<float> out(kFrames, 0.0f);
    std::vector<int> in(kFrames);
    s->pushEvent(Sampler::EV_REC_START, -1, 0);
    s->renderInto(out.data(), kFrames);
    for (int b = 0; b < 400; b++) {
        for (int i = 0; i < kFrames; i++) in[(size_t)i] = (int)(8000.0 * std::sin(0.03 * (b * kFrames + i)));
        s->captureBlock(in.data(), kFrames);
    }
    s->pushEvent(Sampler::EV_REC_STOP, 0, 0);
    s->renderInto(out.data(), kFrames);
    const uint32_t handledBefore = s->handledEvents();

    std::atomic<bool> done{false};
    std::atomic<uint32_t> accepted{0};
    std::thread midi([&] {
        uint32_t ok = 0;
        for (uint32_t i = 0; i < pairs; i++) {
            const int note = 60 + (int)(i % 24u);
            while (!s->pushEvent(Sampler::EV_NOTE_ON, note, 100)) std::this_thread::yield();
            while (!s->pushEvent(Sampler::EV_NOTE_OFF, note, 0)) std::this_thread::yield();
            ok += 2;
        }
        accepted.store(ok, std::memory_order_relaxed);
        done.store(true, std::memory_order_release);
    });
    long blocks = 0;
    while (!done.load(std::memory_order_acquire)) {
        std::fill(out.begin(), out.end(), 0.0f);
        s->renderInto(out.data(), kFrames);
        blocks++;
    }
    midi.join();
    for (int b = 0; b < 2000; b++) {
        std::fill(out.begin(), out.end(), 0.0f);
        s->renderInto(out.data(), kFrames);
    }
    const uint32_t handled = s->handledEvents() - handledBefore;
    std::printf("INFO %u note events from a second thread over %ld blocks: %u handled, %u refused by a full ring and sent again, %d voices left\n",
                accepted.load(), blocks, handled, s->droppedEvents(), s->activeVoices());
    expect(handled == accepted.load(), "every accepted event is handled exactly once");
    expect(s->activeVoices() == 0, "no note sticks after its note-off");
}

void dialsTurnWhileNotesSound(int blocks) {
    auto s = std::make_unique<Sampler>();
    std::vector<int> in(kFrames);
    std::vector<float> out(kFrames, 0.0f);
    std::atomic<bool> done{false};
    std::thread midi([&] {
        uint32_t turn = 0;
        uint32_t loaded = 0;
        while (!done.load(std::memory_order_acquire)) {
            const float v = (float)(turn++ % 128u) / 127.0f;
            s->setGrainPatch(5.0f + 200.0f * v, 1.0f + 60.0f * v, 1200.0f * v, 100.0f * v, 2.0f * v, v, v, v, v);
            s->setGrainFreeze(v);
            s->setGrainTransposeCents(1200.0f * v);
            s->setGranulatorEnabled(turn % 64u != 0);
            s->setEnvelopes(Sampler::Envelopes{ 20.0f * v, 50.0f, v, 40.0f * v, 20.0f * v, 50.0f, v, 40.0f * v });
            s->pushEvent(turn % 2u ? Sampler::EV_NOTE_ON : Sampler::EV_NOTE_OFF, 60 + (int)(turn / 2u % 12u), 100);
            if (turn % 512u == 0) s->pushEvent(turn / 512u % 2u ? Sampler::EV_REC_START : Sampler::EV_REC_STOP, -1, 0);
            loaded += s->chromaticLoaded() + (uint32_t)s->drumLoadedCount() + s->presetFilled(0) + s->granulatorEnabled();
            std::this_thread::yield();
        }
        std::printf("INFO %u dial turns, the loaded lights read true %u times\n", turn, loaded);
    });
    long notFinite = 0;
    double loudest = 0.0;
    for (int b = 0; b < blocks; b++) {
        for (int i = 0; i < kFrames; i++) in[(size_t)i] = (int)(8000.0 * std::sin(0.03 * (double)(b % 4096 * kFrames + i)));
        s->captureBlock(in.data(), kFrames);
        s->feedLiveGrainSource(in.data(), kFrames);
        std::fill(out.begin(), out.end(), 0.0f);
        s->renderInto(out.data(), kFrames);
        for (float x : out) {
            if (!std::isfinite(x)) notFinite++;
            loudest = std::fmax(loudest, std::fabs((double)x));
        }
    }
    done.store(true, std::memory_order_release);
    midi.join();
    std::printf("INFO %d blocks rendered while another thread turned every sampler dial, loudest sample %.3f\n", blocks, loudest);
    expect(notFinite == 0 && loudest > 0.0, "dials turned from another thread keep the voices sounding and finite");
}

}

int main(int argc, char** argv) {
    const uint32_t scale = argc > 1 ? (uint32_t)std::strtoul(argv[1], nullptr, 10) : 1u;
    numberedEventsArriveInOrder(10000000u * scale);
    notesFromAnotherThreadNeverStick(200000u * scale);
    dialsTurnWhileNotesSound(20000 * (int)scale);
    std::printf("%s: %d failure(s)\n", failures ? "FAILED" : "ALL PASSED", failures);
    return failures ? 1 : 0;
}
