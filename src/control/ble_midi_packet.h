#ifndef ALOOP_BLE_MIDI_PACKET_H
#define ALOOP_BLE_MIDI_PACKET_H

#include <cstddef>
#include <cstdint>

namespace aloop {

constexpr uint16_t kBleMidiStampMask = 0x1FFF;

constexpr int bleMidiDataBytes(uint8_t status) {
    return status < 0xC0 ? 2 : status < 0xE0 ? 1 : status < 0xF0 ? 2 : status == 0xF2 ? 2 : status == 0xF1 || status == 0xF3 ? 1 : 0;
}

constexpr bool bleMidiKeepsRealtime(uint8_t status) { return status == 0xF8 || (status >= 0xFA && status <= 0xFC); }

constexpr size_t kBleEventBytes = 11;

struct BleMidiEvent {
    uint16_t stampMs;
    uint8_t bytes[kBleEventBytes];
    uint8_t size;
};

class BleMidiPacketReader {
public:
    static constexpr size_t kSysexCapacity = 512;

    template <class Emit, class EmitSysex>
    bool read(const uint8_t* p, size_t n, Emit&& emit, EmitSysex&& emitSysex) {
        if (n < 2 || !(p[0] & 0x80) || (p[0] & 0x40)) return false;
        unsigned high = p[0] & 0x3Fu;
        int lastLow = -1;
        uint16_t stamp = 0;
        bool stamped = false;
        size_t i = 1;
        while (i < n) {
            const uint8_t b = p[i];
            if (!(b & 0x80)) {
                if (inSysex_) appendSysex(b), i++;
                else if (running_ && stamped) i = takeMessage(p, n, i, stamp, emit);
                else i++;
                continue;
            }
            const int low = b & 0x7F;
            if (lastLow >= 0 && low < lastLow) high = (high + 1) & 0x3Fu;
            lastLow = low;
            stamp = (uint16_t)(((high << 7) | (unsigned)low) & kBleMidiStampMask);
            stamped = true;
            i++;
            if (i >= n) break;
            const uint8_t s = p[i];
            if (!(s & 0x80)) continue;
            i++;
            if (s >= 0xF8) {
                if (bleMidiKeepsRealtime(s)) emit(BleMidiEvent{ stamp, { s, 0, 0 }, 1 });
                continue;
            }
            if (inSysex_) {
                inSysex_ = false;
                if (s == 0xF7) {
                    appendSysex(s);
                    if (!sysexOverflow_) emitSysex(stamp, sysex_, sysexLen_);
                    continue;
                }
            }
            if (s == 0xF0) {
                inSysex_ = true;
                sysexOverflow_ = false;
                sysexLen_ = 0;
                appendSysex(s);
                running_ = 0;
                continue;
            }
            if (s >= 0xF0) {
                running_ = 0;
                for (int k = 0; k < bleMidiDataBytes(s) && i < n && !(p[i] & 0x80); k++) i++;
                continue;
            }
            running_ = s;
            i = takeMessage(p, n, i, stamp, emit);
        }
        return true;
    }

    void reset() { running_ = 0; inSysex_ = false; sysexLen_ = 0; sysexOverflow_ = false; }

private:
    uint8_t running_ = 0;
    bool inSysex_ = false;
    bool sysexOverflow_ = false;
    size_t sysexLen_ = 0;
    uint8_t sysex_[kSysexCapacity] = {};

    void appendSysex(uint8_t b) {
        if (sysexLen_ < kSysexCapacity) sysex_[sysexLen_++] = b;
        else sysexOverflow_ = true;
    }

    template <class Emit>
    size_t takeMessage(const uint8_t* p, size_t n, size_t i, uint16_t stamp, Emit& emit) {
        const int need = bleMidiDataBytes(running_);
        BleMidiEvent e{ stamp, { running_, 0, 0 }, 1 };
        for (int k = 0; k < need; k++) {
            if (i >= n || (p[i] & 0x80)) return i;
            e.bytes[e.size++] = p[i++];
        }
        emit(e);
        return i;
    }
};

inline size_t encodeBleMidiPacket(uint16_t stampMs, const uint8_t* midi, size_t n, uint8_t* out, size_t cap) {
    const uint16_t s = stampMs & kBleMidiStampMask;
    const uint8_t stampByte = (uint8_t)(0x80 | (s & 0x7F));
    size_t o = 0;
    if (n == 0 || cap < 3) return 0;
    out[o++] = (uint8_t)(0x80 | ((s >> 7) & 0x3F));
    for (size_t i = 0; i < n; i++) {
        const bool status = midi[i] & 0x80;
        if (o + (status ? 2u : 1u) > cap) return 0;
        if (status) out[o++] = stampByte;
        out[o++] = midi[i];
    }
    return o;
}

}

#endif
