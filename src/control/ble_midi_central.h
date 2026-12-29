#ifndef ALOOP_BLE_MIDI_CENTRAL_H
#define ALOOP_BLE_MIDI_CENTRAL_H

#include "ble_gatt.h"
#include "ble_midi_outbox.h"
#include "ble_midi_packet.h"
#include "ble_midi_status.h"
#include "ble_midi_timeline.h"
#include "ble_mgmt.h"
#include "ble_socket.h"
#include "ble_store.h"

#include <poll.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace aloop {

constexpr int kMaxBleLinks = 4;
constexpr size_t kBleQueueDepth = 256;
constexpr int64_t kBleUs = 1;
constexpr int64_t kBleMs = 1000 * kBleUs;
constexpr int64_t kBleSecond = 1000 * kBleMs;
constexpr int64_t kBleGattTimeoutUs = 5 * kBleSecond;
constexpr int64_t kBleSecurityTimeoutUs = 20 * kBleSecond;
constexpr int64_t kBleSecurityRetryUs = 1 * kBleSecond;
constexpr int64_t kBleMgmtTimeoutUs = 3 * kBleSecond;
constexpr int64_t kBleMgmtRetryUs = 10 * kBleSecond;
constexpr int64_t kBlePairSearchUs = 30 * kBleSecond;
constexpr int64_t kBlePairPickUs = 1200 * kBleMs;
constexpr int64_t kBlePairConnectUs = 15 * kBleSecond;
constexpr int64_t kBlePasskeyWaitUs = 90 * kBleSecond;
constexpr int64_t kBlePasskeyCheckUs = 30 * kBleSecond;
constexpr int kBleNoDefaultPasskey = -1;
constexpr int64_t kBleFastReconnectUs = 30 * kBleSecond;
constexpr int64_t kBleSeekUs = 1500 * kBleMs;
constexpr int64_t kBleSeekPauseUs = 1500 * kBleMs;
constexpr int64_t kBleSlowSeekPauseUs = 8 * kBleSecond;
constexpr int kBleKeyRefusalsBeforePause = 3;
constexpr int64_t kBleRefusedKeyPauseUs = 60 * kBleSecond;
constexpr int64_t kBleEncryptionPollUs = 10 * kBleMs;
constexpr int64_t kBleEncryptionSlowPollUs = 100 * kBleMs;
constexpr int kBleTimeoutCorrections = 2;
constexpr int64_t kBleEarlyDropUs = 10 * kBleSecond;
constexpr int kBleEarlyDropsBeforeSlower = 2;
constexpr uint16_t kBleIntervalStepUnits = 3;
constexpr uint16_t kBleFastScanInterval = 0x0060;
constexpr uint16_t kBleFastScanWindow = 0x0030;
constexpr uint16_t kBleSlowScanInterval = 0x0400;
constexpr uint16_t kBleSlowScanWindow = 0x0030;
constexpr int64_t kBleIntervalUnitUs = 1250;
constexpr uint16_t kHciLeConnectionUpdate = 0x2013;
constexpr size_t kLabFrameHeaderBytes = 2;

constexpr int64_t bleIntervalUs(uint16_t units) { return (int64_t)units * kBleIntervalUnitUs; }

struct BleMidiSettings {
    bool enabled = true;
    bool dejitter = true;
    uint16_t intervalFloorUnits = kBleFastestIntervalUnits;
    bool (*recognisesName)(const char*) = nullptr;
    int (*defaultPasskey)(const char*) = nullptr;
};

inline BleMidiSettings bleSettingsOf(const BleMidiConfig& c, bool (*recognisesName)(const char*), int (*defaultPasskey)(const char*)) {
    BleMidiSettings s;
    s.enabled = c.enabled;
    s.dejitter = c.dejitter;
    s.intervalFloorUnits = c.intervalFloorUnits < kBleFastestIntervalUnits ? kBleFastestIntervalUnits : c.intervalFloorUnits;
    s.recognisesName = recognisesName;
    s.defaultPasskey = defaultPasskey;
    return s;
}

template <class Up, class Midi, class Down>
struct BleSinkOf {
    Up up;
    Midi play;
    Down down;
    void linkUp(int link, const char* name) { up(link, name); }
    void midi(int link, const uint8_t* bytes, uint8_t size, int64_t pressUs) { play(link, bytes, size, pressUs); }
    void linkDown(int link) { down(link); }
};

template <class Up, class Midi, class Down>
BleSinkOf<Up, Midi, Down> makeBleSink(Up up, Midi play, Down down) { return BleSinkOf<Up, Midi, Down>{ up, play, down }; }

class BleMidiCentral {
public:
    BleMidiCentral(BleKernel& kernel, BleMidiSettings settings) : kernel_(kernel), settings_(settings) {}

    BleBondBook& bonds() { return book_; }
    void attachWriter(BleBondWriter* writer) { writer_ = writer; }

    bool adoptSavedPairings(const std::string& text, int64_t nowUs) {
        if (!settings_.enabled || book_.size() > 0 || !book_.parse(text.c_str()) || book_.size() == 0) return false;
        if (index_ != kMgmtNoIndex && leCapable_) {
            loadKeys();
            loadConnectionParameters(nullptr);
            powerOn();
            setScanDuty(true, nowUs);
            pump(nowUs);
        }
        return true;
    }

    void start(int64_t nowUs) {
        if (!settings_.enabled) return;
        openSockets(nowUs);
    }

    void appendPollFds(std::vector<pollfd>& fds) {
        roles_.clear();
        auto add = [&](int fd, short events, int role) {
            if (fd < 0) return;
            fds.push_back(pollfd{ fd, events, 0 });
            roles_.push_back(role);
        };
        add(mgmtFd_, POLLIN, kRoleMgmt);
        add(hciFd_, POLLIN, kRoleHci);
        add(listenFd_, POLLIN, kRoleListen);
        for (int i = 0; i < kMaxBleLinks; i++) {
            const Link& l = links_[(size_t)i];
            if (l.fd >= 0) add(l.fd, l.mustEncrypt ? (short)0 : (short)(POLLIN | (l.wantsWritable ? POLLOUT : 0)), i);
        }
    }

    template <class Sink>
    void service(const pollfd* fds, size_t n, int64_t nowUs, Sink& sink) {
        for (size_t k = 0; k < n && k < roles_.size(); k++) {
            const short ev = fds[k].revents;
            if (!ev) continue;
            const int role = roles_[k];
            if (role == kRoleMgmt) readMgmt(nowUs, sink);
            else if (role == kRoleHci) readHci(nowUs);
            else if (role == kRoleListen) acceptLinks(nowUs);
            else if (links_[(size_t)role].fd == fds[k].fd) serviceLink(role, ev, nowUs, sink);
        }
        tick(nowUs, sink);
    }

    template <class Sink>
    void deliverDue(int64_t nowUs, Sink& sink) {
        for (int i = 0; i < kMaxBleLinks; i++) {
            Link& l = links_[(size_t)i];
            while (!l.queue.empty() && l.queue.front().dueUs <= nowUs) {
                const BleTimedEvent& e = l.queue.front();
                sink.midi(i, e.bytes, e.size, e.pressUs);
                l.queue.pop();
            }
        }
    }

    void sendAtOnce(int link, const uint8_t* midi, size_t n, int64_t nowUs, int64_t lateUs) {
        Link& l = links_[(size_t)link];
        if (l.fd < 0 || !l.announced) return;
        l.outbox.sendAtOnce(midi, n, nowUs - lateUs);
        flushOutbox(l, nowUs);
    }

    void sendInTurn(int link, const uint8_t* message, size_t n, int64_t nowUs) {
        Link& l = links_[(size_t)link];
        if (l.fd < 0 || !l.announced) return;
        l.outbox.sendInTurn(message, n);
        flushOutbox(l, nowUs);
    }

    template <class Sink>
    bool adoptLabLink(int fd, const char* name, uint16_t intervalUnits, uint16_t mtu, int64_t nowUs, Sink& sink) {
        endLabLinks(nowUs, sink);
        const auto free = std::find_if(links_.begin(), links_.end(), [](const Link& l) { return l.fd < 0; });
        if (free == links_.end()) { kernel_.closeFd(fd); return false; }
        Link& l = *free;
        l = Link{};
        l.lab = std::make_unique<LabStream>();
        l.address.b[5] = kLocallyAdministered;
        l.acceptedUs = l.streamingUs = nowUs;
        l.intervalUnits = intervalUnits;
        copyText(l.name, sizeof l.name, name);
        l.timeline.reset(bleIntervalUs(intervalUnits) + kBleStampQuantumUs, settings_.dejitter);
        l.outbox.reset(mtu, bleIntervalUs(intervalUnits));
        char answer[48];
        const int n = std::snprintf(answer, sizeof answer, "ok %lld %zu\n", (long long)bleIntervalUs(intervalUnits), l.outbox.largestPacket());
        if (kernel_.send(fd, (const uint8_t*)answer, (size_t)n) != n) { kernel_.closeFd(fd); l = Link{}; return false; }
        l.fd = fd;
        l.announced = true;
        std::fprintf(stderr, "[ble-midi] \"%s\" is a lab keyboard: MTU %u, interval %.2f ms\n", l.name, mtu, intervalUnits * 1.25);
        sink.linkUp((int)(free - links_.begin()), l.name);
        return true;
    }

    template <class Sink>
    void endLabLinks(int64_t nowUs, Sink& sink) {
        for (int i = 0; i < kMaxBleLinks; i++) if (links_[(size_t)i].lab) closeLink(i, "lab link ended", nowUs, sink);
    }

    void finishSending(int64_t nowUs) {
        for (Link& l : links_) if (l.fd >= 0 && l.announced) flushOutbox(l, nowUs);
    }

    void partWithKeyboards(int64_t nowUs) {
        parting_ = true;
        stopScanTimer();
        commandCount_ = 0;
        if (seeking_) stopSeeking(nowUs);
        for (Link& l : links_) {
            if (l.fd < 0) continue;
            if (l.lab) {
                kernel_.closeFd(l.fd);
                l = Link{};
                continue;
            }
            queue(MgmtPacket(kMgmtRemoveDevice, index_).address(l.address));
            queue(MgmtPacket(kMgmtDisconnect, index_).address(l.address));
        }
        pump(nowUs);
    }

    bool parted() const { return mgmtFd_ < 0 || (!anyLink() && !commandInFlight_ && commandCount_ == 0); }

    bool isLabLink(int link) const { return links_[(size_t)link].lab != nullptr; }
    size_t waitingToSend(int link) const { return links_[(size_t)link].outbox.waiting(); }
    int64_t linkIntervalUs(int link) const { return bleIntervalUs(links_[(size_t)link].intervalUnits); }

    int64_t nextWakeUs() const {
        int64_t soonest = INT64_MAX;
        auto consider = [&](int64_t t) { if (t > 0 && t < soonest) soonest = t; };
        for (const Link& l : links_) {
            if (l.fd < 0) continue;
            consider(l.queue.nextDueUs());
            if (l.announced) consider(l.outbox.nextUs());
            if (l.mustEncrypt) consider(l.encryptionCheckAtUs);
            if (l.gatt.awaitingResponse()) consider(l.gatt.sentUs() + (l.gatt.unsent() ? kBleSecurityRetryUs : kBleGattTimeoutUs));
        }
        if (commandInFlight_) consider(commandSentUs_ + kBleMgmtTimeoutUs);
        if (mgmtFd_ < 0 && settings_.enabled) consider(reopenAtUs_);
        if (pairing_ == BlePairing::Searching) { consider(pairDeadlineUs_); if (pickAtUs_) consider(pickAtUs_); }
        if (pairing_ == BlePairing::Connecting || pairing_ == BlePairing::NeedsPasskey) consider(pairDeadlineUs_);
        if (scanFast_ && slowScanAtUs_ && powered_) consider(slowScanAtUs_);
        if (powered_) consider(refusedRetryAtUs_);
        if (seeking_) consider(seekEndsUs_);
        else if (seeksByName()) consider(seekAtUs_ ? seekAtUs_ : 1);
        return soonest;
    }

    void requestPairing(int64_t nowUs) {
        if (blePairingUnderway(pairing_) || !preparePairing(nowUs)) return;
        nearbyCount_ = 0;
        pairDeadlineUs_ = nowUs + kBlePairSearchUs;
        queue(MgmtPacket(kMgmtStartDiscovery, index_).u8(kMgmtDiscoverLe));
        setPairing(BlePairing::Searching, "searching for a Bluetooth MIDI keyboard");
    }

    void pairWithNearby(const BleAddress& chosen, int64_t nowUs) {
        const int at = nearbyIndexOf(chosen);
        if (at < 0 || awaitsTarget() || !preparePairing(nowUs)) return;
        best_.address = chosen;
        best_.found = true;
        copyText(best_.name, sizeof best_.name, nearby_[(size_t)at].name);
        connectChosen(nowUs);
    }

    void cancelPairing() {
        if (pairing_ == BlePairing::Searching) queue(MgmtPacket(kMgmtStopDiscovery, index_).u8(kMgmtDiscoverLe));
        abandonTarget();
        if (blePairingUnderway(pairing_)) setPairing(BlePairing::Idle, "pairing cancelled");
        pickAtUs_ = 0;
        powerDownIfUnused();
    }

    void enterPasskey(uint32_t sixDigits, int64_t nowUs) {
        if (pairing_ != BlePairing::NeedsPasskey) return;
        enteredPasskey_ = sixDigits;
        passkeyEntered_ = true;
        pairDeadlineUs_ = nowUs + kBlePasskeyCheckUs;
        if (passkeyRequestWaits_) answerPasskey(pairTarget_, sixDigits);
        else {
            const int link = linkIdOf(pairTarget_);
            if (link >= 0 && links_[(size_t)link].wantsWritable) askForSecurity(links_[(size_t)link], nowUs);
            else if (isResolvablePrivateAddress(pairTarget_)) queue(MgmtPacket(kMgmtPairDevice, index_).address(pairTarget_).u8(kMgmtIoKeyboardOnly));
        }
        setPairing(BlePairing::Connecting, "trying the passkey that was entered");
        pump(nowUs);
    }

    template <class Sink>
    void forget(const BleAddress& a, int64_t nowUs, Sink& sink) {
        const int i = book_.find(a);
        if (i < 0) return;
        std::fprintf(stderr, "[ble-midi] forgetting \"%s\"\n", book_.at(i).name);
        book_.forget(i);
        queue(MgmtPacket(kMgmtRemoveDevice, index_).address(a));
        queue(MgmtPacket(kMgmtUnpairDevice, index_).address(a).u8(1));
        const int link = linkIdOf(a);
        if (link >= 0) closeLink(link, "forgotten", nowUs, sink);
        persist();
        powerDownIfUnused();
        pump(nowUs);
    }

    BlePairing pairing() const { return pairing_; }
    unsigned pairingChanges() const { return pairingChanges_; }

    BleMidiStatus status() const {
        BleMidiStatus s;
        s.pairing = pairing_;
        s.bonds = (uint8_t)book_.size();
        s.reconnects = reconnects_;
        if (!settings_.enabled) s.radio = BleRadio::Disabled;
        else if (mgmtFd_ < 0 || index_ == kMgmtNoIndex || !leCapable_) s.radio = BleRadio::NoController;
        else if (!powered_) s.radio = BleRadio::Unpowered;
        else s.radio = BleRadio::Idle;
        for (const Link& l : links_) {
            if (l.fd < 0 || !l.announced) continue;
            s.links++;
            s.intervalUs = (uint32_t)bleIntervalUs(l.intervalUnits);
            s.holdUs = (uint32_t)l.timeline.holdUs();
            s.maxHeldUs = (uint32_t)l.timeline.maxHeldUs();
            s.late += l.timeline.late();
            s.onTime += l.timeline.onTime();
            s.packets += l.packets;
            s.stampsTrusted = s.stampsTrusted && l.timeline.stampsTrusted();
            copyText(s.name, sizeof s.name, l.name);
        }
        for (int i = 0; i < book_.size(); i++) {
            const BleBond& b = book_.at(i);
            std::memcpy(s.keyboards[i].address, b.address.b, 6);
            s.keyboards[i].addressType = b.address.type;
            s.keyboards[i].connected = linkIdOf(b.address) >= 0;
            copyText(s.keyboards[i].name, sizeof s.keyboards[i].name, b.name);
        }
        s.nearbyCount = (uint8_t)nearbyCount_;
        std::copy(nearby_.begin(), nearby_.begin() + nearbyCount_, s.nearby);
        if (s.radio == BleRadio::Idle) {
            if (s.links) s.radio = BleRadio::Connected;
            if (disconnectedBonds() > 0) s.radio = BleRadio::Reconnecting;
        }
        return s;
    }

    int linkIdOf(const BleAddress& a) const {
        for (int i = 0; i < kMaxBleLinks; i++) if (links_[(size_t)i].fd >= 0 && links_[(size_t)i].address == a) return i;
        return -1;
    }

private:
    static constexpr int kRoleMgmt = -1;
    static constexpr int kRoleHci = -2;
    static constexpr int kRoleListen = -3;
    static constexpr size_t kCommandQueueDepth = 24;

    static constexpr uint8_t kLocallyAdministered = 0x02;

    struct LabStream {
        std::array<uint8_t, 2 * (kLabFrameHeaderBytes + kAttMaxPdu)> bytes{};
        size_t have = 0;
        bool broken = false;
    };

    struct Link {
        std::unique_ptr<LabStream> lab;
        int fd = -1;
        BleAddress address;
        GattMidiClient gatt;
        BleMidiPacketReader reader;
        BleMidiTimeline timeline;
        BleEventQueue<kBleQueueDepth> queue;
        BleMidiOutbox outbox;
        uint16_t hciHandle = 0;
        bool hciHandleKnown = false;
        uint16_t intervalUnits = 0;
        bool announced = false;
        bool wantsWritable = false;
        bool mustEncrypt = false;
        int64_t encryptionCheckAtUs = 0;
        int timeoutCorrections = 0;
        int64_t acceptedUs = 0;
        int64_t streamingUs = 0;
        int64_t securitySinceUs = 0;
        uint32_t packets = 0;
        char name[48] = {};
    };

    struct Candidate {
        BleAddress address;
        int rssi = -128;
        bool found = false;
        char name[48] = {};
    };

    struct KnownConnection {
        BleAddress address;
        uint16_t handle = 0;
        uint16_t intervalUnits = 0;
        bool valid = false;
    };

    BleKernel& kernel_;
    BleMidiSettings settings_;
    BleBondBook book_;
    BleBondWriter* writer_ = nullptr;
    int mgmtFd_ = -1;
    int hciFd_ = -1;
    int listenFd_ = -1;
    uint16_t index_ = kMgmtNoIndex;
    bool leCapable_ = false;
    bool powered_ = false;
    bool loggedMissing_ = false;
    int64_t reopenAtUs_ = 0;
    std::vector<int> roles_;
    std::array<Link, kMaxBleLinks> links_{};
    std::array<KnownConnection, kMaxBleLinks * 2> connections_{};
    std::array<MgmtPacket, kCommandQueueDepth> commands_{};
    size_t commandHead_ = 0;
    size_t commandCount_ = 0;
    bool commandInFlight_ = false;
    uint16_t commandOpcode_ = 0;
    int64_t commandSentUs_ = 0;
    BlePairing pairing_ = BlePairing::Idle;
    unsigned pairingChanges_ = 0;
    int64_t pairDeadlineUs_ = 0;
    int64_t pickAtUs_ = 0;
    Candidate best_;
    std::array<BleKeyboard, kMaxBleNearby> nearby_{};
    int nearbyCount_ = 0;
    BleAddress pairTarget_;
    bool targetWasKnown_ = false;
    bool targetKeyToRestore_ = false;
    int64_t refusedRetryAtUs_ = 0;
    uint32_t enteredPasskey_ = 0;
    bool passkeyEntered_ = false;
    bool passkeyRequestWaits_ = false;
    bool passkeyAnswered_ = false;
    bool defaultPasskeyTried_ = false;
    bool scanFast_ = false;
    bool parting_ = false;
    bool seeking_ = false;
    int64_t seekAtUs_ = 0;
    int64_t seekEndsUs_ = 0;
    int64_t slowScanAtUs_ = 0;
    uint32_t reconnects_ = 0;

    void openSockets(int64_t nowUs) {
        mgmtFd_ = kernel_.openMgmt();
        if (mgmtFd_ < 0) {
            if (!loggedMissing_) std::fprintf(stderr, "[ble-midi] no Bluetooth management socket (%s): Bluetooth MIDI waits for a controller\n", std::strerror(-mgmtFd_));
            loggedMissing_ = true;
            mgmtFd_ = -1;
            reopenAtUs_ = nowUs + kBleMgmtRetryUs;
            return;
        }
        listenFd_ = kernel_.listenAtt();
        if (listenFd_ < 0) {
            std::fprintf(stderr, "[ble-midi] cannot listen for ATT links (%s)\n", std::strerror(-listenFd_));
            listenFd_ = -1;
        }
        queue(MgmtPacket(kMgmtReadIndexList, kMgmtNoIndex));
        pump(nowUs);
    }

    void setPairing(BlePairing p, const char* why) {
        if (p == pairing_) return;
        pairing_ = p;
        pairingChanges_++;
        std::fprintf(stderr, "[ble-midi] pairing %s: %s\n", blePairingName(p), why);
    }

    void queue(MgmtPacket p) {
        if (mgmtFd_ < 0 || commandCount_ == kCommandQueueDepth) return;
        commands_[(commandHead_ + commandCount_) % kCommandQueueDepth] = p;
        commandCount_++;
    }

    void pump(int64_t nowUs) {
        while (!commandInFlight_ && commandCount_ > 0 && mgmtFd_ >= 0) {
            MgmtPacket& p = commands_[commandHead_];
            commandHead_ = (commandHead_ + 1) % kCommandQueueDepth;
            commandCount_--;
            const uint8_t* bytes = p.data();
            if (kernel_.send(mgmtFd_, bytes, p.size()) != (long)p.size()) continue;
            if (p.opcode() == kMgmtPairDevice) continue;
            commandInFlight_ = true;
            commandOpcode_ = p.opcode();
            commandSentUs_ = nowUs;
        }
    }

    void powerOn() {
        queue(MgmtPacket(kMgmtSetPowered, index_).u8(1));
        powered_ = true;
    }

    void loadConnectionParameters(const BleBond* only) {
        MgmtPacket p(kMgmtLoadConnParams, index_);
        p.u16((uint16_t)(only ? 1 : book_.size()));
        auto add = [&](const BleBond& b) {
            const uint16_t units = b.intervalUnits < settings_.intervalFloorUnits ? settings_.intervalFloorUnits : b.intervalUnits;
            p.address(b.address).u16(units).u16(units).u16(b.latency).u16(kBleSupervisionTimeoutUnits);
        };
        if (only) add(*only);
        else for (int i = 0; i < book_.size(); i++) add(book_.at(i));
        queue(p);
    }

    void loadKeys() {
        MgmtPacket ltks(kMgmtLoadLongTermKeys, index_);
        uint16_t nLtk = 0;
        for (int i = 0; i < book_.size(); i++) if (book_.at(i).hasLtk) nLtk++;
        ltks.u16(nLtk);
        for (int i = 0; i < book_.size(); i++) {
            const BleBond& b = book_.at(i);
            if (b.hasLtk) ltks.address(b.address).raw(b.ltk, sizeof b.ltk);
        }
        queue(ltks);
        MgmtPacket irks(kMgmtLoadIrks, index_);
        uint16_t nIrk = 0;
        for (int i = 0; i < book_.size(); i++) if (book_.at(i).hasIrk) nIrk++;
        irks.u16(nIrk);
        for (int i = 0; i < book_.size(); i++) {
            const BleBond& b = book_.at(i);
            if (b.hasIrk) irks.address(b.address).raw(b.irk, sizeof b.irk);
        }
        queue(irks);
    }

    void setScanDuty(bool fast, int64_t nowUs) {
        if (parting_) return;
        scanFast_ = fast;
        slowScanAtUs_ = fast ? nowUs + kBleFastReconnectUs : 0;
        queue(MgmtPacket(kMgmtSetSystemConfig, index_)
            .config(kSystemConfigAutoConnectScanInterval, fast ? kBleFastScanInterval : kBleSlowScanInterval)
            .config(kSystemConfigAutoConnectScanWindow, fast ? kBleFastScanWindow : kBleSlowScanWindow));
        for (int i = 0; i < book_.size(); i++)
            if (linkIdOf(book_.at(i).address) < 0 && reconnects(book_.at(i))) queue(MgmtPacket(kMgmtAddDevice, index_).address(book_.at(i).address).u8(kMgmtAutoConnect));
    }

    void configureController(int64_t nowUs) {
        queue(MgmtPacket(kMgmtSetLe, index_).u8(1));
        queue(MgmtPacket(kMgmtSetBondable, index_).u8(1));
        queue(MgmtPacket(kMgmtSetIoCapability, index_).u8(kMgmtIoKeyboardOnly));
        queue(MgmtPacket(kMgmtSetSimplePairing, index_).u8(1));
        queue(MgmtPacket(kMgmtSetSecureConnections, index_).u8(1));
        queue(MgmtPacket(kMgmtSetSystemConfig, index_)
            .config(kSystemConfigConnMinInterval, settings_.intervalFloorUnits)
            .config(kSystemConfigConnMaxInterval, settings_.intervalFloorUnits)
            .config(kSystemConfigConnLatency, 0)
            .config(kSystemConfigSupervisionTimeout, kBleSupervisionTimeoutUnits));
        loadKeys();
        loadConnectionParameters(nullptr);
        if (book_.size() > 0) {
            powerOn();
            setScanDuty(true, nowUs);
        }
        char line[96];
        std::snprintf(line, sizeof line, "controller hci%u ready, %d remembered keyboard(s)%s", index_, book_.size(), book_.size() ? ", reconnecting" : ", radio left off until pairing");
        std::fprintf(stderr, "[ble-midi] %s\n", line);
    }

    void persist() {
        if (writer_) writer_->save(book_.serialize());
    }

    int disconnectedBonds() const {
        int n = 0;
        for (int i = 0; i < book_.size(); i++) if (linkIdOf(book_.at(i).address) < 0 && reconnects(book_.at(i))) n++;
        return n;
    }

    template <class Sink>
    void readMgmt(int64_t nowUs, Sink& sink) {
        uint8_t buf[1024];
        for (;;) {
            const long got = kernel_.receive(mgmtFd_, buf, sizeof buf);
            if (got == -EAGAIN || got == -EINTR) break;
            if (got <= 0) {
                std::fprintf(stderr, "[ble-midi] management socket closed\n");
                dropController(nowUs, sink);
                kernel_.closeFd(mgmtFd_);
                kernel_.closeFd(listenFd_);
                kernel_.closeFd(hciFd_);
                mgmtFd_ = listenFd_ = hciFd_ = -1;
                reopenAtUs_ = nowUs + kBleMgmtRetryUs;
                return;
            }
            MgmtEvent e;
            if (readMgmtEvent(buf, (size_t)got, e)) onMgmtEvent(e, nowUs, sink);
        }
        pump(nowUs);
    }

    template <class Sink>
    void onMgmtEvent(const MgmtEvent& e, int64_t nowUs, Sink& sink) {
        const uint8_t* p = e.params;
        if (e.code == kMgmtEvCommandComplete || e.code == kMgmtEvCommandStatus) {
            if (e.length < 3) return;
            const uint16_t opcode = readLe16(p);
            const uint8_t status = p[2];
            if (commandInFlight_ && opcode == commandOpcode_) commandInFlight_ = false;
            onCommandDone(opcode, status, p + 3, e.length - 3, e.code == kMgmtEvCommandComplete, nowUs);
            return;
        }
        if (e.index != index_ && e.code != kMgmtEvIndexAdded) return;
        switch (e.code) {
        case kMgmtEvIndexAdded:
            if (index_ == kMgmtNoIndex) { index_ = e.index; queue(MgmtPacket(kMgmtReadInfo, index_)); }
            break;
        case kMgmtEvIndexRemoved:
            std::fprintf(stderr, "[ble-midi] controller hci%u removed\n", index_);
            dropController(nowUs, sink);
            break;
        case kMgmtEvDeviceDisconnected:
            if (e.length >= 8) onDisconnected(readMgmtAddress(p), p[7], nowUs, sink);
            break;
        case kMgmtEvConnectFailed:
            if (e.length >= 7 && pairing_ == BlePairing::Connecting && readMgmtAddress(p) == pairTarget_)
                std::fprintf(stderr, "[ble-midi] connecting to the keyboard failed (status %u), the kernel keeps trying\n", e.length >= 8 ? p[7] : 0);
            break;
        case kMgmtEvUserConfirmRequest:
            if (e.length >= 7) {
                const BleAddress a = readMgmtAddress(p);
                queue(MgmtPacket(mayPairWith(a) ? kMgmtUserConfirmReply : kMgmtUserConfirmRefuse, index_).address(a));
            }
            break;
        case kMgmtEvUserPasskeyRequest:
            if (e.length >= 7) onPasskeyRequest(readMgmtAddress(p), nowUs);
            break;
        case kMgmtEvAuthFailed:
            if (e.length >= 7) onAuthFailed(readMgmtAddress(p), nowUs);
            break;
        case kMgmtEvNewLongTermKey:
            if (e.length >= 1 + kMgmtLtkRecordBytes && p[0]) {
                const BleAddress a = readMgmtAddress(p + 1);
                const bool legacyKeyOfOurs = p[8] < kMgmtFirstSecureConnectionsKey && p[9] == 0;
                if (legacyKeyOfOurs) return;
                if (!mayPairWith(a)) {
                    std::fprintf(stderr, "[ble-midi] a key made outside pairing is thrown away\n");
                    queue(MgmtPacket(kMgmtUnpairDevice, index_).address(a).u8(1));
                    loadKeys();
                    const int link = linkIdOf(a);
                    if (link >= 0) closeLink(link, "paired without the player", nowUs, sink);
                } else {
                    BleBond& b = book_.remember(a);
                    std::memcpy(b.ltk, p + 8, sizeof b.ltk);
                    b.hasLtk = true;
                    if (a == pairTarget_) targetKeyToRestore_ = false;
                    forgetEvicted();
                    persist();
                }
            }
            break;
        case kMgmtEvNewIrk:
            if (e.length >= 1 + 6 + 7 + kMgmtIrkBytes) onNewIrk(p, nowUs);
            break;
        case kMgmtEvNewConnParam:
            if (e.length >= 7 + 1 + 8) onPeerParameters(readMgmtAddress(p), readLe16(p + 8), readLe16(p + 12), readLe16(p + 14));
            break;
        case kMgmtEvDeviceFound:
            if (e.length >= 14 && seeking_) onSoughtDeviceFound(p, e.length, nowUs);
            if (e.length >= 14 && pairing_ == BlePairing::Searching) onDeviceFound(p, e.length, nowUs);
            break;
        case kMgmtEvDiscovering:
            if (e.length >= 2 && !p[1] && pairing_ == BlePairing::Searching && !pickAtUs_ && nowUs < pairDeadlineUs_)
                queue(MgmtPacket(kMgmtStartDiscovery, index_).u8(kMgmtDiscoverLe));
            break;
        default:
            break;
        }
    }

    void onCommandDone(uint16_t opcode, uint8_t status, const uint8_t* r, size_t n, bool complete, int64_t nowUs) {
        if (opcode == kMgmtReadIndexList && complete && status == 0) {
            if (n >= 4 && readLe16(r) > 0) {
                index_ = readLe16(r + 2);
                queue(MgmtPacket(kMgmtReadInfo, index_));
            } else if (!loggedMissing_) {
                std::fprintf(stderr, "[ble-midi] no Bluetooth controller yet: Bluetooth MIDI waits for one\n");
                loggedMissing_ = true;
            }
            return;
        }
        if (opcode == kMgmtReadInfo && complete && status == 0 && n >= 6 + 1 + 2 + 4 + 4) {
            const uint32_t supported = readLe32(r + 9);
            const uint32_t current = readLe32(r + 13);
            leCapable_ = (supported & kMgmtSettingLe) != 0;
            powered_ = (current & kMgmtSettingPowered) != 0;
            if (!leCapable_) {
                std::fprintf(stderr, "[ble-midi] controller hci%u has no Bluetooth LE: Bluetooth MIDI stays off\n", index_);
                return;
            }
            openLeEvents();
            configureController(nowUs);
            return;
        }
        if (opcode == kMgmtStartDiscovery && status != 0 && seeking_) {
            seeking_ = false;
            seekAtUs_ = nowUs + (scanFast_ ? kBleSeekPauseUs : kBleSlowSeekPauseUs);
        }
        if (opcode == kMgmtStartDiscovery && status != 0 && status != kMgmtStatusBusy && pairing_ == BlePairing::Searching) {
            std::fprintf(stderr, "[ble-midi] discovery refused (status 0x%02x)\n", status);
            setPairing(BlePairing::Failed, "the controller refused to search");
        }
        const bool connectsTarget = opcode == kMgmtAddDevice || opcode == kMgmtPairDevice;
        const bool refusedTarget = connectsTarget && status != 0 && n >= 7 && pairing_ == BlePairing::Connecting && readMgmtAddress(r) == pairTarget_;
        if (refusedTarget && passkeyAnswered_) onAuthFailed(pairTarget_, nowUs);
        else if (refusedTarget) {
            std::fprintf(stderr, "[ble-midi] connecting refused (status 0x%02x)\n", status);
            failPairing("the controller could not connect to the keyboard");
        }
        if (opcode == kMgmtSetPowered && status != 0) {
            powered_ = false;
            std::fprintf(stderr, "[ble-midi] power on refused (status 0x%02x)\n", status);
        }
    }

    void openLeEvents() {
        if (hciFd_ >= 0) return;
        const int fd = kernel_.openLeEvents(index_);
        if (fd < 0) {
            std::fprintf(stderr, "[ble-midi] no raw HCI events (%s): the connection interval is taken as requested\n", std::strerror(-fd));
            return;
        }
        hciFd_ = fd;
    }

    void forgetEvicted() {
        BleAddress gone;
        if (book_.takeEvicted(gone)) queue(MgmtPacket(kMgmtRemoveDevice, index_).address(gone));
    }

    bool mayHaveChangedAddress(int i) const {
        const BleBond& b = book_.at(i);
        return !b.hasLtk && b.name[0] && b.address.type == kMgmtAddressLeRandom && linkIdOf(b.address) < 0;
    }

    bool seeksByName() const {
        if (parting_ || !powered_ || !leCapable_ || blePairingUnderway(pairing_) || anyLink()) return false;
        for (int i = 0; i < book_.size(); i++) if (mayHaveChangedAddress(i)) return true;
        return false;
    }

    void stopSeeking(int64_t nowUs) {
        seeking_ = false;
        seekAtUs_ = nowUs + (scanFast_ ? kBleSeekPauseUs : kBleSlowSeekPauseUs);
        queue(MgmtPacket(kMgmtStopDiscovery, index_).u8(kMgmtDiscoverLe));
    }

    void seekByName(int64_t nowUs) {
        if (!seeksByName()) {
            if (seeking_) stopSeeking(nowUs);
            seekAtUs_ = 0;
            return;
        }
        if (seeking_ && nowUs >= seekEndsUs_) stopSeeking(nowUs);
        else if (!seeking_ && !seekAtUs_) seekAtUs_ = nowUs + kBleSeekPauseUs;
        else if (!seeking_ && nowUs >= seekAtUs_) {
            seeking_ = true;
            seekEndsUs_ = nowUs + kBleSeekUs;
            queue(MgmtPacket(kMgmtStartDiscovery, index_).u8(kMgmtDiscoverLe));
        }
    }

    void onSoughtDeviceFound(const uint8_t* p, size_t n, int64_t nowUs) {
        const BleAddress a = readMgmtAddress(p);
        const size_t eirLength = readLe16(p + 12);
        if (14 + eirLength > n || (readLe32(p + 8) & kMgmtFoundNotConnectable)) return;
        AdvertisedIdentity id;
        readAdvertisement(p + 14, eirLength, id);
        if (!id.midiService) return;
        const int known = book_.find(a);
        if (known >= 0) { if (mayHaveChangedAddress(known)) stopSeeking(nowUs); return; }
        for (int i = 0; i < book_.size(); i++) {
            BleBond& b = book_.at(i);
            if (!mayHaveChangedAddress(i) || std::strcmp(b.name, id.name)) continue;
            std::fprintf(stderr, "[ble-midi] \"%s\" is back with a new address\n", b.name);
            stopSeeking(nowUs);
            queue(MgmtPacket(kMgmtRemoveDevice, index_).address(b.address));
            b.address = a;
            persist();
            loadConnectionParameters(&b);
            setScanDuty(true, nowUs);
            return;
        }
    }

    void forgetEarlierAddresses(const Link& l) {
        for (int i = book_.size() - 1; i >= 0; i--) {
            if (book_.at(i).address == l.address || !mayHaveChangedAddress(i) || std::strcmp(book_.at(i).name, l.name)) continue;
            queue(MgmtPacket(kMgmtRemoveDevice, index_).address(book_.at(i).address));
            book_.forget(i);
        }
    }

    void onDeviceFound(const uint8_t* p, size_t n, int64_t nowUs) {
        const BleAddress a = readMgmtAddress(p);
        const int rssi = (int8_t)p[7];
        const uint32_t flags = readLe32(p + 8);
        const size_t eirLength = readLe16(p + 12);
        if (14 + eirLength > n) return;
        AdvertisedIdentity id;
        readAdvertisement(p + 14, eirLength, id);
        if (flags & kMgmtFoundNotConnectable) return;
        const bool recognised = id.midiService || (id.name[0] && settings_.recognisesName && settings_.recognisesName(id.name));
        if (linkIdOf(a) >= 0) return;
        if (!recognised) { offerForChoice(a, id.name); return; }
        if (!best_.found || rssi > best_.rssi || a == best_.address) {
            const bool sameDevice = best_.found && a == best_.address;
            if (!sameDevice || rssi > best_.rssi) best_.rssi = rssi;
            best_.address = a;
            best_.found = true;
            if (id.name[0]) copyText(best_.name, sizeof best_.name, id.name);
        }
        if (!pickAtUs_) pickAtUs_ = nowUs + kBlePairPickUs;
    }

    bool preparePairing(int64_t nowUs) {
        if (!settings_.enabled || mgmtFd_ < 0 || index_ == kMgmtNoIndex || !leCapable_) {
            setPairing(BlePairing::Failed, "no Bluetooth LE controller");
            return false;
        }
        forgetPasskeyAttempts();
        best_ = Candidate{};
        pickAtUs_ = 0;
        pairTarget_ = BleAddress{};
        if (!powered_) powerOn();
        if (seeking_) stopSeeking(nowUs);
        return true;
    }

    int nearbyIndexOf(const BleAddress& a) const {
        for (int i = 0; i < nearbyCount_; i++)
            if (nearby_[(size_t)i].addressType == a.type && !std::memcmp(nearby_[(size_t)i].address, a.b, sizeof a.b)) return i;
        return -1;
    }

    void offerForChoice(const BleAddress& a, const char* name) {
        if (!name[0] || nearbyCount_ == kMaxBleNearby || nearbyIndexOf(a) >= 0) return;
        BleKeyboard& k = nearby_[(size_t)nearbyCount_++];
        std::memcpy(k.address, a.b, sizeof k.address);
        k.addressType = a.type;
        k.connected = false;
        copyText(k.name, sizeof k.name, name);
    }

    bool awaitsTarget() const { return pairing_ == BlePairing::Connecting || pairing_ == BlePairing::NeedsPasskey; }

    void forgetPasskeyAttempts() {
        passkeyEntered_ = false;
        passkeyRequestWaits_ = false;
        passkeyAnswered_ = false;
        defaultPasskeyTried_ = false;
    }

    void answerPasskey(const BleAddress& a, uint32_t passkey) {
        queue(MgmtPacket(kMgmtUserPasskeyReply, index_).address(a).u32(passkey));
        passkeyRequestWaits_ = false;
        passkeyAnswered_ = true;
    }

    void abandonTarget() {
        refuseWaitingPasskey();
        const int bond = book_.find(pairTarget_);
        const bool restoresKey = targetWasKnown_ && targetKeyToRestore_ && bond >= 0;
        if (awaitsTarget() && (!targetWasKnown_ || restoresKey)) {
            for (Link& l : links_) {
                if (l.fd < 0 || l.announced || !sameDevice(l.address, pairTarget_)) continue;
                kernel_.closeFd(l.fd);
                l = Link{};
            }
            if (isResolvablePrivateAddress(pairTarget_)) queue(MgmtPacket(kMgmtCancelPairDevice, index_).address(pairTarget_));
            if (restoresKey) {
                book_.at(bond).hasLtk = true;
                loadKeys();
                persist();
            } else {
                queue(MgmtPacket(kMgmtRemoveDevice, index_).address(pairTarget_));
                queue(MgmtPacket(kMgmtUnpairDevice, index_).address(pairTarget_).u8(1));
                if (bond >= 0) {
                    book_.forget(bond);
                    persist();
                }
            }
        }
        targetWasKnown_ = targetKeyToRestore_ = false;
        pairTarget_ = BleAddress{};
    }

    bool mayPairWith(const BleAddress& a) const {
        if (awaitsTarget() && a == pairTarget_) return true;
        const int bond = book_.find(a);
        return bond >= 0 && !book_.at(bond).hasLtk;
    }

    void refuseWaitingPasskey() {
        if (passkeyRequestWaits_) queue(MgmtPacket(kMgmtUserPasskeyRefuse, index_).address(pairTarget_));
        passkeyRequestWaits_ = false;
    }

    const char* nameOf(const BleAddress& a) const {
        const int bond = book_.find(a);
        if (bond >= 0) return book_.at(bond).name;
        const int link = linkIdOf(a);
        if (link >= 0 && links_[(size_t)link].gatt.name()[0]) return links_[(size_t)link].gatt.name();
        return best_.found && best_.address == a ? best_.name : "";
    }

    void askForPasskey(const char* why, int64_t nowUs) {
        passkeyEntered_ = false;
        passkeyAnswered_ = false;
        if (pairing_ != BlePairing::NeedsPasskey) pairDeadlineUs_ = nowUs + kBlePasskeyWaitUs;
        setPairing(BlePairing::NeedsPasskey, why);
    }

    void onPasskeyRequest(const BleAddress& a, int64_t nowUs) {
        const bool ours = mayPairWith(a);
        const bool busyWithAnother = blePairingUnderway(pairing_) && !(a == pairTarget_);
        if (!ours || busyWithAnother) {
            queue(MgmtPacket(kMgmtUserPasskeyRefuse, index_).address(a));
            return;
        }
        pairTarget_ = a;
        if (passkeyEntered_) { answerPasskey(a, enteredPasskey_); return; }
        const int byDefault = settings_.defaultPasskey ? settings_.defaultPasskey(nameOf(a)) : kBleNoDefaultPasskey;
        if (byDefault >= 0 && !defaultPasskeyTried_) {
            defaultPasskeyTried_ = true;
            if (pairing_ == BlePairing::Connecting) pairDeadlineUs_ = nowUs + kBlePasskeyCheckUs;
            answerPasskey(a, (uint32_t)byDefault);
            return;
        }
        if (!blePairingUnderway(pairing_)) {
            std::fprintf(stderr, "[ble-midi] \"%s\" wants a passkey outside pairing: refused, pair it again to enter one\n", nameOf(a));
            queue(MgmtPacket(kMgmtUserPasskeyRefuse, index_).address(a));
            return;
        }
        passkeyRequestWaits_ = true;
        askForPasskey("the keyboard wants its six-digit passkey", nowUs);
    }

    void onAuthFailed(const BleAddress& a, int64_t nowUs) {
        if (!passkeyAnswered_ || !(a == pairTarget_) || !blePairingUnderway(pairing_)) return;
        passkeyRequestWaits_ = false;
        askForPasskey("the keyboard refused the passkey, enter its own", nowUs);
    }

    bool reconnects(const BleBond& b) const { return b.keyRefusals < kBleKeyRefusalsBeforePause; }

    void noteRefusedKey(int bond, int64_t nowUs) {
        BleBond& b = book_.at(bond);
        if (!reconnects(b)) return;
        b.keyRefusals++;
        if (reconnects(b)) return;
        std::fprintf(stderr, "[ble-midi] \"%s\" does not accept its saved key: pair it again from the grid or the page\n", b.name);
        queue(MgmtPacket(kMgmtRemoveDevice, index_).address(b.address));
        refusedRetryAtUs_ = nowUs + kBleRefusedKeyPauseUs;
    }

    void retryRefusedKeyboards(int64_t nowUs) {
        refusedRetryAtUs_ = 0;
        for (int i = 0; i < book_.size(); i++) if (!reconnects(book_.at(i))) book_.at(i).keyRefusals = kBleKeyRefusalsBeforePause - 1;
        setScanDuty(false, nowUs);
    }

    void connectChosen(int64_t nowUs) {
        pickAtUs_ = 0;
        queue(MgmtPacket(kMgmtStopDiscovery, index_).u8(kMgmtDiscoverLe));
        pairTarget_ = best_.address;
        BleBond scratch;
        const int known = book_.find(pairTarget_);
        targetWasKnown_ = known >= 0;
        targetKeyToRestore_ = false;
        if (known >= 0) {
            BleBond& b = book_.at(known);
            b.keyRefusals = 0;
            targetKeyToRestore_ = b.hasLtk;
            if (b.hasLtk) {
                queue(MgmtPacket(kMgmtUnpairDevice, index_).address(b.address).u8(1));
                b.hasLtk = false;
                loadKeys();
            }
            scratch = b;
        } else { scratch.address = pairTarget_; scratch.intervalUnits = settings_.intervalFloorUnits; }
        loadConnectionParameters(&scratch);
        if (isResolvablePrivateAddress(pairTarget_)) queue(MgmtPacket(kMgmtPairDevice, index_).address(pairTarget_).u8(kMgmtIoKeyboardOnly));
        else queue(MgmtPacket(kMgmtAddDevice, index_).address(pairTarget_).u8(kMgmtAutoConnect));
        pairDeadlineUs_ = nowUs + kBlePairConnectUs;
        char addr[18];
        formatBleAddress(pairTarget_, addr, sizeof addr);
        std::fprintf(stderr, "[ble-midi] chose %s \"%s\" (RSSI %d dBm), connecting\n", addr, best_.name, best_.rssi);
        setPairing(BlePairing::Connecting, "connecting to the chosen keyboard");
    }

    void failPairing(const char* why) {
        if (pairing_ == BlePairing::Searching) queue(MgmtPacket(kMgmtStopDiscovery, index_).u8(kMgmtDiscoverLe));
        abandonTarget();
        pickAtUs_ = 0;
        setPairing(BlePairing::Failed, why);
        powerDownIfUnused();
    }

    void stopScanTimer() {
        scanFast_ = false;
        slowScanAtUs_ = 0;
    }

    void powerDownIfUnused() {
        if (book_.size() > 0 || !powered_ || anyLink()) return;
        stopScanTimer();
        queue(MgmtPacket(kMgmtSetPowered, index_).u8(0));
        powered_ = false;
    }

    bool anyLink() const {
        for (const Link& l : links_) if (l.fd >= 0) return true;
        return false;
    }

    void onNewIrk(const uint8_t* p, int64_t nowUs) {
        if (!p[0]) return;
        BleAddress rpa;
        std::memcpy(rpa.b, p + 1, 6);
        rpa.type = kMgmtAddressLeRandom;
        const BleAddress identity = readMgmtAddress(p + 7);
        const int i = book_.find(rpa);
        const bool pairingIt = awaitsTarget() && (rpa == pairTarget_ || identity == pairTarget_);
        const bool ours = pairingIt || i >= 0 || book_.find(identity) >= 0;
        if (!ours) return;
        const int already = book_.find(identity);
        if (pairingIt && rpa == pairTarget_ && already >= 0) targetWasKnown_ = true;
        if (i >= 0 && already >= 0 && i != already) {
            queue(MgmtPacket(kMgmtRemoveDevice, index_).address(rpa));
            book_.at(already).hasLtk = false;
            book_.forget(i);
        } else if (i >= 0 && already < 0) {
            book_.at(i).address = identity;
            queue(MgmtPacket(kMgmtRemoveDevice, index_).address(rpa));
            queue(MgmtPacket(kMgmtAddDevice, index_).address(identity).u8(kMgmtAutoConnect));
        }
        BleBond& b = book_.remember(identity);
        std::memcpy(b.irk, p + 14, sizeof b.irk);
        b.hasIrk = true;
        for (Link& l : links_) if (l.fd >= 0 && l.address == rpa) l.address = identity;
        if (pairTarget_ == rpa) pairTarget_ = identity;
        forgetEvicted();
        persist();
        (void)nowUs;
    }

    void onPeerParameters(const BleAddress& a, uint16_t minUnits, uint16_t latency, uint16_t timeout) {
        const int i = book_.find(a);
        const int link = linkIdOf(a);
        if (i < 0 && link < 0) return;
        uint16_t floor = settings_.intervalFloorUnits;
        if (i >= 0 && book_.at(i).intervalUnits > floor) floor = book_.at(i).intervalUnits;
        if (minUnits > floor) floor = minUnits > kBleSlowestMidiIntervalUnits ? kBleSlowestMidiIntervalUnits : minUnits;
        const uint16_t safeLatency = latency > 30 ? 30 : latency;
        const uint16_t safeTimeout = kBleSupervisionTimeoutUnits;
        char addr[18];
        formatBleAddress(a, addr, sizeof addr);
        std::fprintf(stderr, "[ble-midi] %s asked for a %.2f ms connection interval; pinning it to %.2f ms (latency %u, timeout %u0 ms instead of %u0 ms)\n",
                     addr, minUnits * 1.25, floor * 1.25, safeLatency, safeTimeout, timeout);
        BleBond pinned;
        if (i >= 0) {
            BleBond& b = book_.at(i);
            const bool changed = b.intervalUnits != floor || b.latency != safeLatency || b.timeoutUnits != safeTimeout;
            b.intervalUnits = floor;
            b.latency = safeLatency;
            b.timeoutUnits = safeTimeout;
            pinned = b;
            if (changed) persist();
        } else {
            pinned.address = a;
            pinned.intervalUnits = floor;
            pinned.latency = safeLatency;
            pinned.timeoutUnits = safeTimeout;
        }
        loadConnectionParameters(&pinned);
        if (link >= 0) requestInterval(links_[(size_t)link], floor, safeLatency, safeTimeout);
    }

    void requestInterval(Link& l, uint16_t units, uint16_t latency, uint16_t timeout) {
        if (hciFd_ < 0 || !l.hciHandleKnown) return;
        uint8_t cmd[4 + 14] = { kHciCommandPacket, (uint8_t)(kHciLeConnectionUpdate & 0xFF), (uint8_t)(kHciLeConnectionUpdate >> 8), 14 };
        writeLe16(cmd + 4, l.hciHandle);
        writeLe16(cmd + 6, units);
        writeLe16(cmd + 8, units);
        writeLe16(cmd + 10, latency);
        writeLe16(cmd + 12, timeout);
        kernel_.send(hciFd_, cmd, sizeof cmd);
    }

    void readHci(int64_t nowUs) {
        uint8_t buf[300];
        for (;;) {
            const long got = kernel_.receive(hciFd_, buf, sizeof buf);
            if (got == -EAGAIN || got == -EINTR) return;
            if (got <= 0) { kernel_.closeFd(hciFd_); hciFd_ = -1; return; }
            if (got < 4 || buf[0] != kHciEventPacket) continue;
            if (buf[1] == kHciEncryptionChangeEvent && got >= 7) { onEncryptionChange(readLe16(buf + 4), buf[3], buf[6], nowUs); continue; }
            if (buf[1] != kHciLeMetaEvent || got < 5) continue;
            onLeEvent(buf + 3, (size_t)got - 3);
        }
    }

    static uint8_t mgmtTypeOfHci(uint8_t hciType) { return (hciType & 1) ? kMgmtAddressLeRandom : kMgmtAddressLePublic; }

    void onLeEvent(const uint8_t* p, size_t n) {
        const uint8_t sub = p[0];
        if ((sub == 0x01 || sub == 0x0A || sub == 0x29) && n >= 19 && p[1] == 0) {
            KnownConnection c;
            c.handle = (uint16_t)(readLe16(p + 2) & 0x0FFF);
            c.address.type = mgmtTypeOfHci(p[5]);
            std::memcpy(c.address.b, p + 6, 6);
            const size_t intervalAt = sub == 0x01 ? 12 : 24;
            if (n < intervalAt + 2) return;
            c.intervalUnits = readLe16(p + intervalAt);
            c.valid = true;
            remember(c);
            return;
        }
        if (sub == 0x03 && n >= 10 && p[1] == 0) {
            const uint16_t handle = (uint16_t)(readLe16(p + 2) & 0x0FFF);
            const uint16_t units = readLe16(p + 4);
            for (KnownConnection& c : connections_) if (c.valid && c.handle == handle) c.intervalUnits = units;
            for (Link& l : links_) {
                if (l.fd < 0 || !l.hciHandleKnown || l.hciHandle != handle) continue;
                l.intervalUnits = units;
                if (readLe16(p + 8) <= kBleSupervisionTimeoutUnits) l.timeoutCorrections = 0;
                else if (l.timeoutCorrections < kBleTimeoutCorrections) {
                    l.timeoutCorrections++;
                    const int bond = book_.find(l.address);
                    const uint16_t wanted = bond >= 0 ? book_.at(bond).intervalUnits : units;
                    requestInterval(l, wanted > kBleSlowestMidiIntervalUnits ? kBleSlowestMidiIntervalUnits : wanted, readLe16(p + 6) > 30 ? 30 : readLe16(p + 6), kBleSupervisionTimeoutUnits);
                }
                l.timeline.setHold(bleIntervalUs(units) + kBleStampQuantumUs);
                l.outbox.setInterval(bleIntervalUs(units));
                std::fprintf(stderr, "[ble-midi] %s connection interval now %.2f ms, de-jitter hold %.2f ms\n", l.name, units * 1.25, (bleIntervalUs(units) + kBleStampQuantumUs) / 1000.0);
            }
        }
    }

    void remember(const KnownConnection& c) {
        KnownConnection* slot = &connections_[0];
        for (KnownConnection& k : connections_) {
            if (k.valid && k.address == c.address) { slot = &k; break; }
            if (!k.valid) slot = &k;
        }
        *slot = c;
        for (Link& l : links_) if (l.fd >= 0 && sameDevice(l.address, c.address)) adoptConnection(l, c);
    }

    static bool sameDevice(const BleAddress& a, const BleAddress& b) { return std::memcmp(a.b, b.b, 6) == 0; }

    void adoptConnection(Link& l, const KnownConnection& c) {
        l.hciHandle = c.handle;
        l.hciHandleKnown = true;
        l.intervalUnits = c.intervalUnits;
        l.timeline.setHold(bleIntervalUs(c.intervalUnits) + kBleStampQuantumUs);
        l.outbox.setInterval(bleIntervalUs(c.intervalUnits));
    }

    void onEncryptionChange(uint16_t handle, uint8_t status, uint8_t enabled, int64_t nowUs) {
        handle &= 0x0FFF;
        for (Link& l : links_) {
            if (l.fd < 0 || !l.hciHandleKnown || l.hciHandle != handle || status != 0 || !enabled) continue;
            if (l.mustEncrypt) startOnceEncrypted(l, nowUs);
            else if (l.wantsWritable) retrySecured(l, nowUs);
        }
    }

    void acceptLinks(int64_t nowUs) {
        for (;;) {
            BleAddress peer;
            const int fd = kernel_.acceptAtt(listenFd_, peer);
            if (fd == -EAGAIN || fd == -EINTR) return;
            if (fd < 0) return;
            const bool expected = book_.find(peer) >= 0 || (awaitsTarget() && sameDevice(peer, pairTarget_));
            int slot = -1;
            for (int i = 0; i < kMaxBleLinks; i++) if (links_[(size_t)i].fd < 0) { slot = i; break; }
            if (!expected || slot < 0) {
                kernel_.closeFd(fd);
                continue;
            }
            Link& l = links_[(size_t)slot];
            l = Link{};
            l.fd = fd;
            l.address = peer;
            l.acceptedUs = nowUs;
            l.intervalUnits = settings_.intervalFloorUnits;
            const int bond = book_.find(peer);
            if (bond >= 0) {
                copyText(l.name, sizeof l.name, book_.at(bond).name);
                if (book_.at(bond).intervalUnits > l.intervalUnits) l.intervalUnits = book_.at(bond).intervalUnits;
            }
            l.timeline.reset(bleIntervalUs(l.intervalUnits) + kBleStampQuantumUs, settings_.dejitter);
            for (const KnownConnection& c : connections_) if (c.valid && sameDevice(c.address, peer)) adoptConnection(l, c);
            if (!l.hciHandleKnown && hciFd_ >= 0) {
                const int handle = kernel_.connectionHandle(hciFd_, peer);
                if (handle >= 0) { l.hciHandle = (uint16_t)handle; l.hciHandleKnown = true; }
            }
            char addr[18];
            formatBleAddress(peer, addr, sizeof addr);
            std::fprintf(stderr, "[ble-midi] link from %s, reading its MIDI service\n", addr);
            if (bond >= 0 && book_.at(bond).hasLtk) {
                if (kernel_.raiseSecurity(fd, false)) {
                    l.mustEncrypt = true;
                    l.securitySinceUs = nowUs;
                    startOnceEncrypted(l, nowUs);
                    continue;
                } else if (!kernel_.linkEncrypted(fd)) {
                    std::fprintf(stderr, "[ble-midi] %s cannot encrypt with its saved key: closed\n", addr);
                    kernel_.closeFd(fd);
                    l = Link{};
                    continue;
                }
            }
            l.gatt.begin(nowUs, sender(l));
        }
    }

    struct LinkSender {
        BleKernel* kernel;
        int fd;
        bool operator()(const uint8_t* p, size_t n) const { return kernel->send(fd, p, n) == (long)n; }
    };

    LinkSender sender(const Link& l) { return LinkSender{ &kernel_, l.fd }; }

    void flushOutbox(Link& l, int64_t nowUs) {
        if (l.lab) {
            l.outbox.flush(nowUs, [&](const uint8_t* packet, size_t n) {
                uint8_t frame[kLabFrameHeaderBytes + kBleLargestPacket] = { (uint8_t)(n >> 8), (uint8_t)n };
                std::memcpy(frame + kLabFrameHeaderBytes, packet, n);
                const long whole = (long)(kLabFrameHeaderBytes + n), sent = kernel_.send(l.fd, frame, (size_t)whole);
                l.lab->broken = l.lab->broken || (sent >= 0 && sent != whole);
                return sent >= 0;
            });
            return;
        }
        l.outbox.flush(nowUs, [&](const uint8_t* packet, size_t n) {
            uint8_t pdu[kAttWriteHeaderBytes + kBleLargestPacket] = { kAttWriteCommand };
            writeLe16(pdu + 1, l.gatt.midiHandle());
            std::memcpy(pdu + kAttWriteHeaderBytes, packet, n);
            return sender(l)(pdu, kAttWriteHeaderBytes + n);
        });
    }

    template <class Sink>
    void serviceLink(int i, short ev, int64_t nowUs, Sink& sink) {
        Link& l = links_[(size_t)i];
        if (l.fd < 0) return;
        if ((ev & POLLOUT) && l.wantsWritable) retrySecured(l, nowUs);
        if (l.lab) {
            if (!takeLabFrames(i, nowUs, sink)) closeLink(i, "lab link closed", nowUs, sink);
            return;
        }
        if (ev & POLLIN) {
            uint8_t pdu[kAttMaxPdu];
            for (;;) {
                const long got = kernel_.receive(l.fd, pdu, sizeof pdu);
                if (got == -EAGAIN || got == -EINTR) break;
                if (got <= 0) { closeLink(i, got == 0 ? "link closed" : "link lost", nowUs, sink); return; }
                onAttPdu(i, pdu, (size_t)got, nowUs, sink);
                if (l.fd < 0) return;
            }
        }
        if (ev & (POLLHUP | POLLERR)) closeLink(i, "link dropped", nowUs, sink);
    }

    template <class Sink>
    bool takeLabFrames(int i, int64_t nowUs, Sink& sink) {
        for (;;) {
            Link& l = links_[(size_t)i];
            LabStream& s = *l.lab;
            const long got = kernel_.receive(l.fd, s.bytes.data() + s.have, s.bytes.size() - s.have);
            if (got == -EAGAIN || got == -EINTR) return !s.broken;
            if (got <= 0) return false;
            s.have += (size_t)got;
            size_t at = 0;
            while (s.have - at >= kLabFrameHeaderBytes) {
                const size_t n = (size_t)s.bytes[at] << 8 | s.bytes[at + 1];
                if (n > kAttMaxPdu) return false;
                if (s.have - at < kLabFrameHeaderBytes + n) break;
                onMidiPacket(i, s.bytes.data() + at + kLabFrameHeaderBytes, n, nowUs, sink);
                at += kLabFrameHeaderBytes + n;
            }
            s.have -= at;
            std::memmove(s.bytes.data(), s.bytes.data() + at, s.have);
        }
    }

    template <class Sink>
    void onMidiPacket(int i, const uint8_t* packet, size_t len, int64_t nowUs, Sink& sink) {
        Link& l = links_[(size_t)i];
        l.packets++;
        auto play = [&](const BleMidiEvent& m) {
            const BleTimedEvent t = l.timeline.place(m, nowUs);
            if (t.dueUs <= nowUs && l.queue.empty()) sink.midi(i, t.bytes, t.size, t.pressUs);
            else if (!l.queue.push(t)) { deliverDue(INT64_MAX, sink); sink.midi(i, t.bytes, t.size, t.pressUs); }
        };
        l.reader.read(packet, len, play, [&](uint16_t stampMs, const uint8_t* sysex, size_t size) {
            if (size > kBleEventBytes) return;
            BleMidiEvent whole{ stampMs, {}, (uint8_t)size };
            std::memcpy(whole.bytes, sysex, size);
            play(whole);
        });
    }

    template <class Sink>
    void onAttPdu(int i, const uint8_t* pdu, size_t n, int64_t nowUs, Sink& sink) {
        Link& l = links_[(size_t)i];
        const GattEvent e = l.gatt.onPdu(pdu, n, nowUs, sender(l), [&](const uint8_t* packet, size_t len) {
            if (!l.announced) becomeReady(i, nowUs, sink);
            onMidiPacket(i, packet, len, nowUs, sink);
        });
        if (e == GattEvent::Ready && !l.announced) becomeReady(i, nowUs, sink);
        else if (e == GattEvent::NeedSecurity) askForSecurity(l, nowUs);
        else if (e == GattEvent::Failed) closeLink(i, "offers no usable MIDI service", nowUs, sink);
    }

    void askForSecurity(Link& l, int64_t nowUs) {
        l.wantsWritable = true;
        l.securitySinceUs = nowUs;
        if (!kernel_.raiseSecurity(l.fd, l.gatt.securityRequests() > 1)) std::fprintf(stderr, "[ble-midi] %s: raising link security failed\n", l.name);
        else std::fprintf(stderr, "[ble-midi] keyboard wants an encrypted link: encrypting (pairing it the first time)\n");
    }

    void startOnceEncrypted(Link& l, int64_t nowUs) {
        if (!kernel_.linkEncrypted(l.fd)) {
            l.encryptionCheckAtUs = nowUs + (nowUs - l.securitySinceUs < kBleSecond ? kBleEncryptionPollUs : kBleEncryptionSlowPollUs);
            return;
        }
        l.mustEncrypt = false;
        l.gatt.begin(nowUs, sender(l));
        l.wantsWritable = l.gatt.unsent();
    }

    void retrySecured(Link& l, int64_t nowUs) {
        if (l.gatt.resend(nowUs, sender(l))) l.wantsWritable = false;
    }

    template <class Sink>
    void becomeReady(int i, int64_t nowUs, Sink& sink) {
        Link& l = links_[(size_t)i];
        if (l.gatt.name()[0]) copyText(l.name, sizeof l.name, l.gatt.name());
        if (!l.name[0] && best_.found && sameDevice(best_.address, l.address)) copyText(l.name, sizeof l.name, best_.name);
        if (!l.name[0]) std::snprintf(l.name, sizeof l.name, "Bluetooth MIDI");
        l.streamingUs = nowUs;
        l.announced = true;
        l.timeline.reset(bleIntervalUs(l.intervalUnits) + kBleStampQuantumUs, settings_.dejitter);
        l.outbox.reset(l.gatt.mtu(), bleIntervalUs(l.intervalUnits));
        const bool newBond = book_.find(l.address) < 0;
        if (newBond && l.address.type == kMgmtAddressLeRandom) forgetEarlierAddresses(l);
        BleBond& b = book_.remember(l.address);
        const bool renamed = std::strcmp(b.name, l.name) != 0;
        copyText(b.name, sizeof b.name, l.name);
        if (b.intervalUnits < settings_.intervalFloorUnits) b.intervalUnits = settings_.intervalFloorUnits;
        book_.touch(book_.find(l.address));
        forgetEvicted();
        if (newBond || renamed) persist();
        std::fprintf(stderr, "[ble-midi] \"%s\" playing: MTU %u, interval %.2f ms, de-jitter %s (hold %.2f ms)\n", l.name, l.gatt.mtu(),
                     l.intervalUnits * 1.25, settings_.dejitter ? "on" : "off", l.timeline.holdUs() / 1000.0);
        sink.linkUp(i, l.name);
        if (awaitsTarget() && sameDevice(l.address, pairTarget_)) {
            refuseWaitingPasskey();
            forgetPasskeyAttempts();
            setPairing(BlePairing::Paired, l.name);
        }
        b.keyRefusals = 0;
        if (disconnectedBonds() == 0) stopScanTimer();
        pump(nowUs);
    }

    template <class Sink>
    void closeLink(int i, const char* why, int64_t nowUs, Sink& sink) {
        Link& l = links_[(size_t)i];
        if (l.fd < 0) return;
        std::fprintf(stderr, "[ble-midi] \"%s\" %s\n", l.name[0] ? l.name : "keyboard", why);
        const bool wasPlaying = l.announced;
        const BleAddress address = l.address;
        const int64_t playedUs = l.streamingUs ? nowUs - l.streamingUs : 0;
        l.queue.clear();
        kernel_.closeFd(l.fd);
        l.fd = -1;
        l.announced = false;
        l.lab.reset();
        if (wasPlaying) sink.linkDown(i);
        if (sameDevice(address, pairTarget_) && !wasPlaying) {
            passkeyRequestWaits_ = false;
            if (passkeyAnswered_ && blePairingUnderway(pairing_)) askForPasskey("the keyboard closed the link after the passkey, enter its own", nowUs);
            else if (pairing_ == BlePairing::Connecting && !passkeyEntered_) failPairing(why);
        }
        const int bond = book_.find(address);
        if (bond >= 0 && wasPlaying && !parting_) {
            reconnects_++;
            noteSessionLength(bond, playedUs);
        }
        if (disconnectedBonds() > 0 && powered_) setScanDuty(true, nowUs);
        pump(nowUs);
    }

    void noteSessionLength(int bond, int64_t playedUs) {
        BleBond& b = book_.at(bond);
        if (playedUs >= kBleEarlyDropUs) { b.earlyDrops = 0; return; }
        if (++b.earlyDrops < kBleEarlyDropsBeforeSlower) return;
        b.earlyDrops = 0;
        if (b.intervalUnits >= kBleSlowestMidiIntervalUnits) return;
        b.intervalUnits = (uint16_t)(b.intervalUnits + kBleIntervalStepUnits);
        if (b.intervalUnits > kBleSlowestMidiIntervalUnits) b.intervalUnits = kBleSlowestMidiIntervalUnits;
        std::fprintf(stderr, "[ble-midi] \"%s\" dropped twice within 10 s: next connections use %.2f ms\n", b.name, b.intervalUnits * 1.25);
        loadConnectionParameters(&b);
        persist();
    }

    template <class Sink>
    void onDisconnected(const BleAddress& a, uint8_t reason, int64_t nowUs, Sink& sink) {
        for (KnownConnection& c : connections_) if (c.valid && sameDevice(c.address, a)) c.valid = false;
        const int bond = book_.find(a);
        if (reason == kMgmtDisconnectAuthFailure && bond >= 0 && book_.at(bond).hasLtk) noteRefusedKey(bond, nowUs);
        const int link = linkIdOf(a);
        if (link < 0) return;
        static const char* reasons[] = { "disconnected", "lost (supervision timeout)", "disconnected here", "turned off or disconnected", "refused the encryption", "disconnected for suspend" };
        closeLink(link, reasons[reason < 6 ? reason : 0], nowUs, sink);
    }

    template <class Sink>
    void dropController(int64_t nowUs, Sink& sink) {
        for (int i = 0; i < kMaxBleLinks; i++) closeLink(i, "lost with its controller", nowUs, sink);
        for (KnownConnection& c : connections_) c.valid = false;
        kernel_.closeFd(hciFd_);
        hciFd_ = -1;
        abandonTarget();
        index_ = kMgmtNoIndex;
        leCapable_ = false;
        powered_ = false;
        commandCount_ = 0;
        commandInFlight_ = false;
        stopScanTimer();
        seeking_ = false;
        seekAtUs_ = 0;
        forgetPasskeyAttempts();
        pairTarget_ = BleAddress{};
        if (blePairingUnderway(pairing_)) setPairing(BlePairing::Failed, "controller removed");
    }

    template <class Sink>
    void tick(int64_t nowUs, Sink& sink) {
        if (mgmtFd_ < 0 && settings_.enabled && reopenAtUs_ && nowUs >= reopenAtUs_) {
            reopenAtUs_ = 0;
            openSockets(nowUs);
        }
        if (commandInFlight_ && nowUs - commandSentUs_ > kBleMgmtTimeoutUs) {
            std::fprintf(stderr, "[ble-midi] management command 0x%04x got no answer\n", commandOpcode_);
            commandInFlight_ = false;
        }
        if (pairing_ == BlePairing::Searching) {
            if (pickAtUs_ && nowUs >= pickAtUs_) connectChosen(nowUs);
            else if (nowUs >= pairDeadlineUs_) failPairing("no Bluetooth MIDI keyboard found in 30 s");
        } else if (pairing_ == BlePairing::Connecting && nowUs >= pairDeadlineUs_) {
            failPairing("the keyboard did not answer in time");
        } else if (pairing_ == BlePairing::NeedsPasskey && nowUs >= pairDeadlineUs_) {
            failPairing("no passkey was entered within 90 s");
        }
        if (scanFast_ && slowScanAtUs_ && nowUs >= slowScanAtUs_ && powered_) {
            if (disconnectedBonds() > 0) setScanDuty(false, nowUs);
            else stopScanTimer();
        }
        if (refusedRetryAtUs_ && powered_ && nowUs >= refusedRetryAtUs_) retryRefusedKeyboards(nowUs);
        for (int i = 0; i < kMaxBleLinks; i++) {
            Link& l = links_[(size_t)i];
            if (l.fd >= 0 && l.mustEncrypt) {
                if (nowUs - l.securitySinceUs > kBleSecurityTimeoutUs) closeLink(i, "never encrypted with its saved key", nowUs, sink);
                else if (nowUs >= l.encryptionCheckAtUs) startOnceEncrypted(l, nowUs);
                continue;
            }
            if (l.fd >= 0 && l.announced) flushOutbox(l, nowUs);
            if (l.lab && l.lab->broken) closeLink(i, "lab link too slow", nowUs, sink);
            if (l.fd < 0 || !l.gatt.awaitingResponse()) continue;
            if (l.gatt.unsent()) {
                if (nowUs - l.securitySinceUs > kBleSecurityTimeoutUs && !awaitsTarget()) closeLink(i, "never finished encrypting", nowUs, sink);
                else if (nowUs - l.gatt.sentUs() >= kBleSecurityRetryUs) retrySecured(l, nowUs);
            } else if (nowUs - l.gatt.sentUs() > kBleGattTimeoutUs) {
                std::fprintf(stderr, "[ble-midi] no answer while reading the %s step\n", gattStepName(l.gatt.step()));
                closeLink(i, "stopped answering", nowUs, sink);
            }
        }
        seekByName(nowUs);
        deliverDue(nowUs, sink);
        pump(nowUs);
    }
};

}

#endif
