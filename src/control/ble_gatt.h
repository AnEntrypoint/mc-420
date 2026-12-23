#ifndef ALOOP_BLE_GATT_H
#define ALOOP_BLE_GATT_H

#include "ble_mgmt.h"

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace aloop {

constexpr uint8_t kAttErrorResponse = 0x01;
constexpr uint8_t kAttMtuRequest = 0x02;
constexpr uint8_t kAttMtuResponse = 0x03;
constexpr uint8_t kAttFindInformationRequest = 0x04;
constexpr uint8_t kAttFindInformationResponse = 0x05;
constexpr uint8_t kAttFindByTypeValueRequest = 0x06;
constexpr uint8_t kAttFindByTypeValueResponse = 0x07;
constexpr uint8_t kAttReadByTypeRequest = 0x08;
constexpr uint8_t kAttReadByTypeResponse = 0x09;
constexpr uint8_t kAttReadRequest = 0x0A;
constexpr uint8_t kAttReadResponse = 0x0B;
constexpr uint8_t kAttWriteRequest = 0x12;
constexpr uint8_t kAttWriteResponse = 0x13;
constexpr uint8_t kAttWriteCommand = 0x52;
constexpr uint8_t kAttNotification = 0x1B;
constexpr uint8_t kAttIndication = 0x1D;
constexpr uint8_t kAttConfirmation = 0x1E;
constexpr uint8_t kAttCommandFlag = 0x40;

constexpr uint8_t kAttInvalidHandle = 0x01;
constexpr uint8_t kAttInsufficientAuthentication = 0x05;
constexpr uint8_t kAttRequestNotSupported = 0x06;
constexpr uint8_t kAttAttributeNotFound = 0x0A;
constexpr uint8_t kAttInsufficientKeySize = 0x0C;
constexpr uint8_t kAttInsufficientEncryption = 0x0F;

constexpr uint16_t kGattPrimaryService = 0x2800;
constexpr uint16_t kGattCharacteristic = 0x2803;
constexpr uint16_t kGattClientConfiguration = 0x2902;
constexpr uint16_t kGattDeviceName = 0x2A00;
constexpr uint16_t kAttPreferredMtu = 247;
constexpr size_t kAttMaxPdu = 517;

enum class GattStep : uint8_t { Idle, Mtu, Name, Service, Characteristic, Descriptor, ReadBack, Subscribe, Streaming, Failed };

enum class GattEvent : uint8_t { None, Progress, NeedSecurity, Ready, Failed };

constexpr const char* gattStepName(GattStep s) {
    return s == GattStep::Idle ? "idle" : s == GattStep::Mtu ? "mtu" : s == GattStep::Name ? "name"
         : s == GattStep::Service ? "service" : s == GattStep::Characteristic ? "characteristic"
         : s == GattStep::Descriptor ? "descriptor" : s == GattStep::ReadBack ? "read" : s == GattStep::Subscribe ? "subscribe"
         : s == GattStep::Streaming ? "streaming" : "failed";
}

class GattMidiClient {
public:
    template <class Send>
    void begin(int64_t nowUs, Send&& send) {
        *this = GattMidiClient{};
        step_ = GattStep::Mtu;
        uint8_t pdu[3] = { kAttMtuRequest, 0, 0 };
        writeLe16(pdu + 1, kAttPreferredMtu);
        request(pdu, sizeof pdu, nowUs, send);
    }

    template <class Send>
    bool resend(int64_t nowUs, Send&& send) {
        if (!pendingLength_) return true;
        sentUs_ = nowUs;
        if (!send(pending_, pendingLength_)) return false;
        unsent_ = false;
        return true;
    }

    template <class Send, class OnMidi>
    GattEvent onPdu(const uint8_t* p, size_t n, int64_t nowUs, Send&& send, OnMidi&& onMidi) {
        if (n == 0) return GattEvent::None;
        const uint8_t op = p[0];
        if (op == kAttNotification) {
            if (n < 3 || readLe16(p + 1) != midiHandle_ || !midiHandle_) return GattEvent::None;
            GattEvent e = GattEvent::None;
            if (step_ == GattStep::Subscribe) e = becomeStreaming();
            if (step_ == GattStep::Streaming) onMidi(p + 3, n - 3);
            return e;
        }
        if (op == kAttIndication) {
            const uint8_t confirm = kAttConfirmation;
            send(&confirm, 1);
            return GattEvent::None;
        }
        if (op == kAttMtuRequest) {
            uint8_t rsp[3] = { kAttMtuResponse, 0, 0 };
            writeLe16(rsp + 1, kAttPreferredMtu);
            send(rsp, sizeof rsp);
            return GattEvent::None;
        }
        if (isPeerRequest(op)) {
            uint8_t rsp[5] = { kAttErrorResponse, op, 0, 0, refusalFor(op) };
            if (n >= 3) { rsp[2] = p[1]; rsp[3] = p[2]; }
            send(rsp, sizeof rsp);
            return GattEvent::None;
        }
        if (!awaiting_) return GattEvent::None;
        if (op == kAttErrorResponse) {
            if (n < 5 || p[1] != pendingOpcode()) return GattEvent::None;
            awaiting_ = false;
            return onError(p[4], nowUs, send);
        }
        if (op != expectedResponse()) return GattEvent::None;
        awaiting_ = false;
        return onResponse(p, n, nowUs, send);
    }

    bool awaitingResponse() const { return awaiting_; }
    bool unsent() const { return unsent_; }
    int64_t sentUs() const { return sentUs_; }
    GattStep step() const { return step_; }
    const char* name() const { return name_; }
    uint16_t midiHandle() const { return midiHandle_; }
    uint16_t cccdHandle() const { return cccdHandle_; }
    uint16_t mtu() const { return mtu_; }
    int securityRequests() const { return securityRequests_; }

private:
    GattStep step_ = GattStep::Idle;
    uint8_t pending_[24] = {};
    size_t pendingLength_ = 0;
    int64_t sentUs_ = 0;
    bool awaiting_ = false;
    bool unsent_ = false;
    int securityRequests_ = 0;
    uint16_t mtu_ = 23;
    uint16_t serviceStart_ = 0;
    uint16_t serviceEnd_ = 0;
    uint16_t midiHandle_ = 0;
    uint16_t cccdHandle_ = 0;
    uint16_t cursor_ = 0;
    char name_[48] = {};

    static bool isPeerRequest(uint8_t op) {
        if (op & kAttCommandFlag) return false;
        return op == 0x04 || op == 0x06 || op == 0x08 || op == 0x0A || op == 0x0C || op == 0x0E
            || op == 0x10 || op == 0x12 || op == 0x16 || op == 0x18 || op == 0x20;
    }

    static uint8_t refusalFor(uint8_t op) {
        if (op == 0x04 || op == 0x06 || op == 0x08 || op == 0x10) return kAttAttributeNotFound;
        if (op == 0x0A || op == 0x0C || op == 0x0E || op == 0x12 || op == 0x20) return kAttInvalidHandle;
        return kAttRequestNotSupported;
    }

    uint8_t pendingOpcode() const { return pendingLength_ ? pending_[0] : 0; }
    uint8_t expectedResponse() const { return (uint8_t)(pendingOpcode() + 1); }

    template <class Send>
    void request(const uint8_t* pdu, size_t n, int64_t nowUs, Send& send) {
        std::memcpy(pending_, pdu, n);
        pendingLength_ = n;
        awaiting_ = true;
        sentUs_ = nowUs;
        unsent_ = !send(pending_, pendingLength_);
    }

    template <class Send>
    void readByType(uint16_t start, uint16_t end, uint16_t type, int64_t nowUs, Send& send) {
        uint8_t pdu[7] = { kAttReadByTypeRequest };
        writeLe16(pdu + 1, start);
        writeLe16(pdu + 3, end);
        writeLe16(pdu + 5, type);
        request(pdu, sizeof pdu, nowUs, send);
    }

    template <class Send>
    void findInformation(uint16_t start, uint16_t end, int64_t nowUs, Send& send) {
        uint8_t pdu[5] = { kAttFindInformationRequest };
        writeLe16(pdu + 1, start);
        writeLe16(pdu + 3, end);
        request(pdu, sizeof pdu, nowUs, send);
    }

    template <class Send>
    GattEvent askName(int64_t nowUs, Send& send) {
        step_ = GattStep::Name;
        readByType(0x0001, 0xFFFF, kGattDeviceName, nowUs, send);
        return GattEvent::Progress;
    }

    template <class Send>
    GattEvent findService(int64_t nowUs, Send& send) {
        step_ = GattStep::Service;
        uint8_t pdu[7 + 16] = { kAttFindByTypeValueRequest };
        writeLe16(pdu + 1, 0x0001);
        writeLe16(pdu + 3, 0xFFFF);
        writeLe16(pdu + 5, kGattPrimaryService);
        std::memcpy(pdu + 7, kMidiServiceUuid, 16);
        request(pdu, sizeof pdu, nowUs, send);
        return GattEvent::Progress;
    }

    template <class Send>
    GattEvent findCharacteristic(uint16_t from, int64_t nowUs, Send& send) {
        step_ = GattStep::Characteristic;
        if (from > serviceEnd_ || from == 0) return fail();
        readByType(from, serviceEnd_, kGattCharacteristic, nowUs, send);
        return GattEvent::Progress;
    }

    template <class Send>
    GattEvent findDescriptor(uint16_t from, int64_t nowUs, Send& send) {
        step_ = GattStep::Descriptor;
        if (from > serviceEnd_ || from == 0) return assumeDescriptorFollows(nowUs, send);
        findInformation(from, serviceEnd_, nowUs, send);
        return GattEvent::Progress;
    }

    template <class Send>
    GattEvent assumeDescriptorFollows(int64_t nowUs, Send& send) {
        cccdHandle_ = (uint16_t)(midiHandle_ + 1);
        return readBack(nowUs, send);
    }

    template <class Send>
    GattEvent readBack(int64_t nowUs, Send& send) {
        step_ = GattStep::ReadBack;
        uint8_t pdu[3] = { kAttReadRequest };
        writeLe16(pdu + 1, midiHandle_);
        request(pdu, sizeof pdu, nowUs, send);
        return GattEvent::Progress;
    }

    template <class Send>
    GattEvent subscribe(int64_t nowUs, Send& send) {
        step_ = GattStep::Subscribe;
        uint8_t pdu[5] = { kAttWriteRequest, 0, 0, 0x01, 0x00 };
        writeLe16(pdu + 1, cccdHandle_);
        request(pdu, sizeof pdu, nowUs, send);
        return GattEvent::Progress;
    }

    GattEvent becomeStreaming() {
        step_ = GattStep::Streaming;
        awaiting_ = false;
        pendingLength_ = 0;
        return GattEvent::Ready;
    }

    GattEvent fail() {
        step_ = GattStep::Failed;
        awaiting_ = false;
        return GattEvent::Failed;
    }

    template <class Send>
    GattEvent onError(uint8_t code, int64_t nowUs, Send& send) {
        const bool security = code == kAttInsufficientAuthentication || code == kAttInsufficientEncryption || code == kAttInsufficientKeySize;
        if (security && securityRequests_ < 2) {
            securityRequests_++;
            awaiting_ = true;
            unsent_ = true;
            sentUs_ = nowUs;
            return GattEvent::NeedSecurity;
        }
        switch (step_) {
        case GattStep::Mtu: return askName(nowUs, send);
        case GattStep::Name: return findService(nowUs, send);
        case GattStep::Service: return fail();
        case GattStep::Characteristic: return fail();
        case GattStep::Descriptor: return assumeDescriptorFollows(nowUs, send);
        case GattStep::ReadBack: return security ? fail() : subscribe(nowUs, send);
        default: return fail();
        }
    }

    template <class Send>
    GattEvent onResponse(const uint8_t* p, size_t n, int64_t nowUs, Send& send) {
        switch (step_) {
        case GattStep::Mtu: {
            if (n >= 3) {
                const uint16_t server = readLe16(p + 1);
                mtu_ = server < kAttPreferredMtu ? (server < 23 ? 23 : server) : kAttPreferredMtu;
            }
            return askName(nowUs, send);
        }
        case GattStep::Name: {
            if (n >= 4 && p[1] >= 2) {
                const size_t valueLength = (size_t)p[1] - 2;
                const size_t available = n - 4 < valueLength ? n - 4 : valueLength;
                const size_t take = available < sizeof name_ - 1 ? available : sizeof name_ - 1;
                std::memcpy(name_, p + 4, take);
                name_[take] = 0;
            }
            return findService(nowUs, send);
        }
        case GattStep::Service: {
            if (n < 5) return fail();
            serviceStart_ = readLe16(p + 1);
            serviceEnd_ = readLe16(p + 3);
            cursor_ = serviceStart_;
            return findCharacteristic(serviceStart_, nowUs, send);
        }
        case GattStep::Characteristic: {
            if (n < 2) return fail();
            const size_t entry = p[1];
            if (entry < 7) return fail();
            uint16_t last = cursor_;
            for (size_t i = 2; i + entry <= n; i += entry) {
                last = readLe16(p + i);
                const uint16_t valueHandle = readLe16(p + i + 3);
                if (entry == 21 && std::memcmp(p + i + 5, kMidiIoCharacteristicUuid, 16) == 0) {
                    midiHandle_ = valueHandle;
                    return findDescriptor((uint16_t)(valueHandle + 1), nowUs, send);
                }
            }
            if (last >= serviceEnd_ || last < cursor_) return fail();
            cursor_ = (uint16_t)(last + 1);
            return findCharacteristic(cursor_, nowUs, send);
        }
        case GattStep::Descriptor: {
            if (n < 2) return assumeDescriptorFollows(nowUs, send);
            const size_t entry = p[1] == 1 ? 4 : p[1] == 2 ? 18 : 0;
            if (!entry) return assumeDescriptorFollows(nowUs, send);
            uint16_t last = 0;
            for (size_t i = 2; i + entry <= n; i += entry) {
                last = readLe16(p + i);
                if (entry == 4) {
                    const uint16_t type = readLe16(p + i + 2);
                    if (type == kGattClientConfiguration) {
                        cccdHandle_ = last;
                        return readBack(nowUs, send);
                    }
                    if (type == kGattCharacteristic) return assumeDescriptorFollows(nowUs, send);
                }
            }
            if (last == 0 || last >= serviceEnd_) return assumeDescriptorFollows(nowUs, send);
            return findDescriptor((uint16_t)(last + 1), nowUs, send);
        }
        case GattStep::ReadBack: return subscribe(nowUs, send);
        case GattStep::Subscribe: return becomeStreaming();
        default: return GattEvent::None;
        }
    }
};

}

#endif
