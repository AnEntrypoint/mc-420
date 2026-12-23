#ifndef ALOOP_BLE_MGMT_H
#define ALOOP_BLE_MGMT_H

#include "ble_socket.h"

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace aloop {

constexpr uint16_t kMgmtNoIndex = 0xFFFF;

constexpr uint16_t kMgmtReadIndexList = 0x0003;
constexpr uint16_t kMgmtReadInfo = 0x0004;
constexpr uint16_t kMgmtSetPowered = 0x0005;
constexpr uint16_t kMgmtSetBondable = 0x0009;
constexpr uint16_t kMgmtSetSimplePairing = 0x000B;
constexpr uint16_t kMgmtSetLe = 0x000D;
constexpr uint16_t kMgmtLoadLongTermKeys = 0x0013;
constexpr uint16_t kMgmtDisconnect = 0x0014;
constexpr uint16_t kMgmtSetIoCapability = 0x0018;
constexpr uint16_t kMgmtPairDevice = 0x0019;
constexpr uint16_t kMgmtCancelPairDevice = 0x001A;
constexpr uint16_t kMgmtUnpairDevice = 0x001B;
constexpr uint16_t kMgmtUserConfirmReply = 0x001C;
constexpr uint16_t kMgmtUserConfirmRefuse = 0x001D;
constexpr uint16_t kMgmtUserPasskeyReply = 0x001E;
constexpr uint16_t kMgmtUserPasskeyRefuse = 0x001F;
constexpr uint16_t kMgmtStartDiscovery = 0x0023;
constexpr uint16_t kMgmtStopDiscovery = 0x0024;
constexpr uint16_t kMgmtSetSecureConnections = 0x002D;
constexpr uint16_t kMgmtLoadIrks = 0x0030;
constexpr uint16_t kMgmtAddDevice = 0x0033;
constexpr uint16_t kMgmtRemoveDevice = 0x0034;
constexpr uint16_t kMgmtLoadConnParams = 0x0035;
constexpr uint16_t kMgmtSetSystemConfig = 0x004C;

constexpr uint16_t kMgmtEvCommandComplete = 0x0001;
constexpr uint16_t kMgmtEvCommandStatus = 0x0002;
constexpr uint16_t kMgmtEvIndexAdded = 0x0004;
constexpr uint16_t kMgmtEvIndexRemoved = 0x0005;
constexpr uint16_t kMgmtEvNewLongTermKey = 0x000A;
constexpr uint16_t kMgmtEvDeviceConnected = 0x000B;
constexpr uint16_t kMgmtEvDeviceDisconnected = 0x000C;
constexpr uint16_t kMgmtEvConnectFailed = 0x000D;
constexpr uint16_t kMgmtEvUserConfirmRequest = 0x000F;
constexpr uint16_t kMgmtEvUserPasskeyRequest = 0x0010;
constexpr uint16_t kMgmtEvAuthFailed = 0x0011;
constexpr uint16_t kMgmtEvDeviceFound = 0x0012;
constexpr uint16_t kMgmtEvDiscovering = 0x0013;
constexpr uint16_t kMgmtEvNewIrk = 0x0018;
constexpr uint16_t kMgmtEvNewConnParam = 0x001C;

constexpr uint8_t kMgmtAddressLePublic = 1;
constexpr uint8_t kMgmtAddressLeRandom = 2;
constexpr uint8_t kMgmtDiscoverLe = 0x06;
constexpr uint8_t kMgmtIoKeyboardOnly = 0x02;
constexpr uint8_t kMgmtStatusBusy = 0x0A;
constexpr uint8_t kMgmtDisconnectAuthFailure = 0x04;
constexpr uint8_t kMgmtAutoConnect = 0x02;
constexpr uint8_t kMgmtFirstSecureConnectionsKey = 0x02;
constexpr uint32_t kMgmtSettingLe = 1u << 9;
constexpr uint32_t kMgmtSettingPowered = 1u << 0;
constexpr uint32_t kMgmtFoundNotConnectable = 1u << 2;

constexpr uint16_t kSystemConfigAutoConnectScanInterval = 0x000D;
constexpr uint16_t kSystemConfigAutoConnectScanWindow = 0x000E;
constexpr uint16_t kSystemConfigConnMinInterval = 0x0017;
constexpr uint16_t kSystemConfigConnMaxInterval = 0x0018;
constexpr uint16_t kSystemConfigConnLatency = 0x0019;
constexpr uint16_t kSystemConfigSupervisionTimeout = 0x001A;

constexpr size_t kMgmtLtkRecordBytes = 36;
constexpr size_t kMgmtIrkBytes = 16;

constexpr uint8_t kMidiServiceUuid[16] = { 0x00, 0xC7, 0xC4, 0x4E, 0xE3, 0x6C, 0x51, 0xA7, 0x33, 0x4B, 0xE8, 0xED, 0x5A, 0x0E, 0xB8, 0x03 };
constexpr uint8_t kMidiIoCharacteristicUuid[16] = { 0xF3, 0x6B, 0x10, 0x9D, 0x66, 0xF2, 0xA9, 0xA1, 0x12, 0x41, 0x68, 0x38, 0xDB, 0xE5, 0x72, 0x77 };

inline void copyText(char* to, size_t capacity, const char* from) {
    size_t i = 0;
    for (; i + 1 < capacity && from[i]; i++) to[i] = from[i];
    if (capacity) to[i] = 0;
}

inline uint16_t readLe16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
inline uint32_t readLe32(const uint8_t* p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
inline void writeLe16(uint8_t* p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }

class MgmtPacket {
public:
    static constexpr size_t kCapacity = 512;

    MgmtPacket() = default;
    MgmtPacket(uint16_t opcode, uint16_t index) {
        writeLe16(bytes_, opcode);
        writeLe16(bytes_ + 2, index);
        length_ = 6;
    }
    MgmtPacket& u8(uint8_t v) { if (length_ < kCapacity) bytes_[length_++] = v; else overflow_ = true; return *this; }
    MgmtPacket& u16(uint16_t v) { return u8((uint8_t)v).u8((uint8_t)(v >> 8)); }
    MgmtPacket& u32(uint32_t v) { return u16((uint16_t)v).u16((uint16_t)(v >> 16)); }
    MgmtPacket& raw(const uint8_t* p, size_t n) { for (size_t i = 0; i < n; i++) u8(p[i]); return *this; }
    MgmtPacket& address(const BleAddress& a) { return raw(a.b, 6).u8(a.type); }
    MgmtPacket& config(uint16_t type, uint16_t value) { return u16(type).u8(2).u16(value); }
    const uint8_t* data() { writeLe16(bytes_ + 4, (uint16_t)(length_ - 6)); return bytes_; }
    size_t size() const { return length_; }
    uint16_t opcode() const { return readLe16(bytes_); }
    bool overflowed() const { return overflow_; }

private:
    uint8_t bytes_[kCapacity] = {};
    size_t length_ = 0;
    bool overflow_ = false;
};

struct MgmtEvent {
    uint16_t code = 0;
    uint16_t index = kMgmtNoIndex;
    const uint8_t* params = nullptr;
    size_t length = 0;
};

inline bool readMgmtEvent(const uint8_t* p, size_t n, MgmtEvent& e) {
    if (n < 6) return false;
    e.code = readLe16(p);
    e.index = readLe16(p + 2);
    e.length = readLe16(p + 4);
    if (e.length + 6 > n) return false;
    e.params = p + 6;
    return true;
}

inline BleAddress readMgmtAddress(const uint8_t* p) {
    BleAddress a;
    std::memcpy(a.b, p, 6);
    a.type = p[6];
    return a;
}

struct AdvertisedIdentity {
    bool midiService = false;
    bool connectable = true;
    char name[48] = {};
};

inline void readAdvertisement(const uint8_t* eir, size_t n, AdvertisedIdentity& out) {
    size_t i = 0;
    while (i < n) {
        const uint8_t len = eir[i];
        if (len == 0 || i + 1 + len > n) break;
        const uint8_t type = eir[i + 1];
        const uint8_t* v = eir + i + 2;
        const size_t vn = (size_t)len - 1;
        if ((type == 0x06 || type == 0x07) && vn >= 16)
            for (size_t k = 0; k + 16 <= vn; k += 16)
                if (std::memcmp(v + k, kMidiServiceUuid, 16) == 0) out.midiService = true;
        if (type == 0x09 || (type == 0x08 && !out.name[0])) {
            const size_t take = vn < sizeof out.name - 1 ? vn : sizeof out.name - 1;
            std::memcpy(out.name, v, take);
            out.name[take] = 0;
        }
        i += 1 + (size_t)len;
    }
}

constexpr bool isResolvablePrivateAddress(const BleAddress& a) {
    return a.type == kMgmtAddressLeRandom && (a.b[5] & 0xC0) == 0x40;
}

}

#endif
