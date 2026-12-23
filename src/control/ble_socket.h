#ifndef ALOOP_BLE_SOCKET_H
#define ALOOP_BLE_SOCKET_H

#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace aloop {

constexpr int kAfBluetooth = 31;
constexpr int kSolBluetooth = 274;
constexpr int kSolHci = 0;
constexpr int kBtProtoL2cap = 0;
constexpr int kBtProtoHci = 1;
constexpr int kBtSecurityOption = 4;
constexpr uint8_t kBtSecurityMedium = 2;
constexpr uint8_t kBtSecurityHigh = 3;
constexpr uint16_t kHciChannelRaw = 0;
constexpr uint16_t kHciChannelControl = 3;
constexpr uint16_t kHciNoDevice = 0xFFFF;
constexpr int kHciFilterOption = 2;
constexpr uint8_t kHciCommandPacket = 0x01;
constexpr uint8_t kHciEventPacket = 0x04;
constexpr uint8_t kHciLeMetaEvent = 0x3E;
constexpr uint8_t kHciEncryptionChangeEvent = 0x08;
constexpr uint8_t kHciLeLink = 0x80;
constexpr uint16_t kAttFixedChannel = 4;

struct BleAddress {
    uint8_t b[6] = {};
    uint8_t type = 0;
    bool operator==(const BleAddress& o) const { return type == o.type && std::memcmp(b, o.b, 6) == 0; }
    bool operator!=(const BleAddress& o) const { return !(*this == o); }
    bool empty() const { static const uint8_t zero[6] = {}; return std::memcmp(b, zero, 6) == 0; }
};

inline void formatBleAddress(const BleAddress& a, char* out, size_t n) {
    std::snprintf(out, n, "%02X:%02X:%02X:%02X:%02X:%02X", a.b[5], a.b[4], a.b[3], a.b[2], a.b[1], a.b[0]);
}

inline bool parseBleAddress(const char* text, uint8_t type, BleAddress& out) {
    unsigned v[6];
    if (std::sscanf(text, "%2x:%2x:%2x:%2x:%2x:%2x", &v[5], &v[4], &v[3], &v[2], &v[1], &v[0]) != 6) return false;
    for (int i = 0; i < 6; i++) out.b[i] = (uint8_t)v[i];
    out.type = type;
    return true;
}

struct SockaddrHci {
    sa_family_t family;
    unsigned short dev;
    unsigned short channel;
};

struct SockaddrL2 {
    sa_family_t family;
    unsigned short psm;
    uint8_t bdaddr[6];
    unsigned short cid;
    uint8_t bdaddrType;
};

struct HciFilter {
    uint32_t typeMask;
    uint32_t eventMask[2];
    uint16_t opcode;
};

struct BtSecurity {
    uint8_t level;
    uint8_t keySize;
};

struct HciConnInfo {
    uint16_t handle;
    uint8_t bdaddr[6];
    uint8_t type;
    uint8_t out;
    uint16_t state;
    uint32_t linkMode;
};

struct HciConnInfoRequest {
    uint8_t bdaddr[6];
    uint8_t type;
    HciConnInfo info;
};

constexpr unsigned long kHciGetConnInfo = _IOR('H', 213, int);

class BleKernel {
public:
    virtual ~BleKernel() = default;
    virtual int openMgmt() = 0;
    virtual int openLeEvents(uint16_t index) = 0;
    virtual int listenAtt() = 0;
    virtual int acceptAtt(int listenFd, BleAddress& peer) = 0;
    virtual bool raiseSecurity(int attFd, bool againstEavesdroppers) = 0;
    virtual bool linkEncrypted(int attFd) = 0;
    virtual int connectionHandle(int hciFd, const BleAddress& peer) = 0;
    virtual long send(int fd, const uint8_t* bytes, size_t n) = 0;
    virtual long receive(int fd, uint8_t* bytes, size_t cap) = 0;
    virtual void closeFd(int fd) = 0;
};

class LinuxBleKernel final : public BleKernel {
public:
    int openMgmt() override {
        const int fd = socket(kAfBluetooth, SOCK_RAW | SOCK_CLOEXEC | SOCK_NONBLOCK, kBtProtoHci);
        if (fd < 0) return -errno;
        SockaddrHci a{ (sa_family_t)kAfBluetooth, kHciNoDevice, kHciChannelControl };
        if (bind(fd, (const sockaddr*)&a, sizeof a) < 0) { const int e = errno; ::close(fd); return -e; }
        return fd;
    }

    int openLeEvents(uint16_t index) override {
        const int fd = socket(kAfBluetooth, SOCK_RAW | SOCK_CLOEXEC | SOCK_NONBLOCK, kBtProtoHci);
        if (fd < 0) return -errno;
        SockaddrHci a{ (sa_family_t)kAfBluetooth, index, kHciChannelRaw };
        HciFilter f{};
        f.typeMask = 1u << kHciEventPacket;
        f.eventMask[kHciLeMetaEvent >> 5] |= 1u << (kHciLeMetaEvent & 31);
        f.eventMask[kHciEncryptionChangeEvent >> 5] |= 1u << (kHciEncryptionChangeEvent & 31);
        if (bind(fd, (const sockaddr*)&a, sizeof a) < 0 || setsockopt(fd, kSolHci, kHciFilterOption, &f, sizeof f) < 0) {
            const int e = errno;
            ::close(fd);
            return -e;
        }
        return fd;
    }

    int listenAtt() override {
        const int fd = socket(kAfBluetooth, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, kBtProtoL2cap);
        if (fd < 0) return -errno;
        SockaddrL2 a{};
        a.family = (sa_family_t)kAfBluetooth;
        a.cid = kAttFixedChannel;
        a.bdaddrType = 1;
        if (bind(fd, (const sockaddr*)&a, sizeof a) < 0 || listen(fd, 4) < 0) { const int e = errno; ::close(fd); return -e; }
        return fd;
    }

    int acceptAtt(int listenFd, BleAddress& peer) override {
        SockaddrL2 a{};
        socklen_t len = sizeof a;
        const int fd = accept4(listenFd, (sockaddr*)&a, &len, SOCK_CLOEXEC | SOCK_NONBLOCK);
        if (fd < 0) return -errno;
        const int fewPacketsAheadOfTheRadio = 4096;
        setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &fewPacketsAheadOfTheRadio, sizeof fewPacketsAheadOfTheRadio);
        std::memcpy(peer.b, a.bdaddr, 6);
        peer.type = a.bdaddrType;
        return fd;
    }

    bool raiseSecurity(int attFd, bool againstEavesdroppers) override {
        BtSecurity s{ againstEavesdroppers ? kBtSecurityHigh : kBtSecurityMedium, 0 };
        return setsockopt(attFd, kSolBluetooth, kBtSecurityOption, &s, sizeof s) == 0;
    }

    bool linkEncrypted(int attFd) override {
        BtSecurity s{};
        socklen_t n = sizeof s;
        return getsockopt(attFd, kSolBluetooth, kBtSecurityOption, &s, &n) == 0 && s.level >= kBtSecurityMedium;
    }

    int connectionHandle(int hciFd, const BleAddress& peer) override {
        HciConnInfoRequest r{};
        std::memcpy(r.bdaddr, peer.b, 6);
        r.type = kHciLeLink;
        if (ioctl(hciFd, kHciGetConnInfo, &r) < 0) return -errno;
        return r.info.handle;
    }

    long send(int fd, const uint8_t* bytes, size_t n) override {
        const ssize_t w = ::send(fd, bytes, n, MSG_NOSIGNAL | MSG_DONTWAIT);
        return w < 0 ? -errno : (long)w;
    }

    long receive(int fd, uint8_t* bytes, size_t cap) override {
        const ssize_t r = ::recv(fd, bytes, cap, MSG_DONTWAIT);
        return r < 0 ? -errno : (long)r;
    }

    void closeFd(int fd) override { if (fd >= 0) ::close(fd); }
};

}

#endif
