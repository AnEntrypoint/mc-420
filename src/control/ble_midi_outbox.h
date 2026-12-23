#ifndef ALOOP_BLE_MIDI_OUTBOX_H
#define ALOOP_BLE_MIDI_OUTBOX_H

#include "ble_midi_packet.h"

#include <array>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace aloop {

constexpr size_t kAttWriteHeaderBytes = 3;
constexpr size_t kBleLargestPacket = 247 - kAttWriteHeaderBytes;

class BleMidiOutbox {
public:
    static constexpr size_t kLongestMessage = 128;

    void reset(uint16_t mtu, int64_t intervalUs) {
        packetRoom_ = mtu - kAttWriteHeaderBytes < kBleLargestPacket ? mtu - kAttWriteHeaderBytes : kBleLargestPacket;
        intervalUs_ = intervalUs;
        packetHead_ = packetCount_ = 0;
        messageBytes_ = 0;
        messagesAtUs_ = 0;
        refused_ = false;
    }

    void setInterval(int64_t intervalUs) { intervalUs_ = intervalUs; }

    bool sendAtOnce(const uint8_t* midi, size_t n, int64_t stampedUs) {
        if (packetCount_ == kPackets) return false;
        Packet& p = packets_[(packetHead_ + packetCount_) % kPackets];
        p.size = encodeBleMidiPacket(stampOf(stampedUs), midi, n, p.bytes, packetRoom_);
        if (!p.size) return false;
        packetCount_++;
        return true;
    }

    bool sendInTurn(const uint8_t* message, size_t n) {
        if (n == 0 || n > kLongestMessage || messageBytes_ + n + 1 > sizeof messages_) return false;
        messages_[messageBytes_] = (uint8_t)n;
        std::memcpy(messages_ + messageBytes_ + 1, message, n);
        messageBytes_ += n + 1;
        return true;
    }

    size_t largestPacket() const { return packetRoom_; }
    size_t waiting() const { return messageBytes_ + packetCount_; }

    int64_t nextUs() const { return refused_ || messageBytes_ ? messagesAtUs_ : packetCount_ ? 1 : INT64_MAX; }

    template <class WritePacket>
    void flush(int64_t nowUs, WritePacket&& write) {
        if (refused_ && nowUs < messagesAtUs_) return;
        refused_ = false;
        if (!drain(nowUs, write)) return;
        if (!messageBytes_ || nowUs < messagesAtUs_) return;
        messagesAtUs_ = nowUs + intervalUs_;
        packMessages(nowUs);
        drain(nowUs, write);
    }

private:
    static constexpr size_t kPackets = 12;
    struct Packet { size_t size; uint8_t bytes[kBleLargestPacket]; };

    static uint16_t stampOf(int64_t nowUs) { return (uint16_t)((nowUs / 1000) & kBleMidiStampMask); }

    template <class WritePacket>
    bool drain(int64_t nowUs, WritePacket& write) {
        while (packetCount_) {
            const Packet& p = packets_[packetHead_];
            if (!write(p.bytes, p.size)) {
                refused_ = true;
                messagesAtUs_ = nowUs + intervalUs_;
                return false;
            }
            packetHead_ = (packetHead_ + 1) % kPackets;
            packetCount_--;
        }
        return true;
    }

    void packMessages(int64_t nowUs) {
        const uint16_t stamp = stampOf(nowUs);
        Packet& p = packets_[packetHead_];
        p.size = 0;
        size_t taken = 0;
        while (taken < messageBytes_) {
            const size_t n = messages_[taken];
            const uint8_t* message = messages_ + taken + 1;
            uint8_t alone[kLongestMessage * 2];
            const size_t encoded = encodeBleMidiPacket(stamp, message, n, alone, sizeof alone);
            const size_t extra = p.size ? encoded - 1 : encoded;
            if (encoded > packetRoom_ && !p.size) {
                packetCount_ = 0;
                split(stamp, message, n);
                taken += n + 1;
                forget(taken);
                return;
            }
            if (p.size + extra > packetRoom_) break;
            std::memcpy(p.bytes + p.size, alone + (encoded - extra), extra);
            p.size += extra;
            taken += n + 1;
        }
        packetCount_ = p.size ? 1 : 0;
        forget(taken);
    }

    void split(uint16_t stamp, const uint8_t* message, size_t n) {
        const uint8_t header = (uint8_t)(0x80 | ((stamp >> 7) & 0x3F)), low = (uint8_t)(0x80 | (stamp & 0x7F));
        size_t at = 0;
        while (at < n) {
            Packet& p = packets_[(packetHead_ + packetCount_++) % kPackets];
            p.size = 0;
            p.bytes[p.size++] = header;
            while (at < n) {
                const bool status = message[at] & 0x80;
                if (p.size + (status ? 2u : 1u) > packetRoom_) break;
                if (status) p.bytes[p.size++] = low;
                p.bytes[p.size++] = message[at++];
            }
        }
    }

    void forget(size_t taken) {
        messageBytes_ -= taken;
        std::memmove(messages_, messages_ + taken, messageBytes_);
    }

    std::array<Packet, kPackets> packets_{};
    size_t packetHead_ = 0;
    size_t packetCount_ = 0;
    size_t packetRoom_ = 20;
    int64_t intervalUs_ = 0;
    int64_t messagesAtUs_ = 0;
    bool refused_ = false;
    size_t messageBytes_ = 0;
    uint8_t messages_[1024] = {};
};

}

#endif
