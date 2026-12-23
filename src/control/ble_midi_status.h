#ifndef ALOOP_BLE_MIDI_STATUS_H
#define ALOOP_BLE_MIDI_STATUS_H

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>

namespace aloop {

enum class BlePairing : uint8_t { Idle, Searching, Connecting, Paired, Failed, NeedsPasskey };
enum class BleRadio : uint8_t { Unsupported, Disabled, NoController, Unpowered, Idle, Reconnecting, Connected };

constexpr const char* blePairingName(BlePairing p) {
    return p == BlePairing::Idle ? "idle" : p == BlePairing::Searching ? "searching" : p == BlePairing::Connecting ? "connecting"
         : p == BlePairing::Paired ? "paired" : p == BlePairing::NeedsPasskey ? "needs-passkey" : "failed";
}

constexpr const char* bleRadioName(BleRadio r) {
    return r == BleRadio::Unsupported ? "unsupported" : r == BleRadio::Disabled ? "disabled" : r == BleRadio::NoController ? "no-controller" : r == BleRadio::Unpowered ? "unpowered"
         : r == BleRadio::Idle ? "idle" : r == BleRadio::Reconnecting ? "reconnecting" : "connected";
}

constexpr bool blePairingUnderway(BlePairing p) {
    return p == BlePairing::Searching || p == BlePairing::Connecting || p == BlePairing::NeedsPasskey;
}

constexpr size_t kPlainNameLength = 31;

inline std::string plainName(const char* raw) {
    std::string plain;
    for (const char* p = raw; *p && plain.size() < kPlainNameLength; p++) {
        const bool printable = *p >= 0x20 && *p < 0x7F && *p != '|';
        if (printable && *p == ' ' && plain.empty()) continue;
        plain += printable ? *p : '?';
    }
    while (!plain.empty() && plain.back() == ' ') plain.pop_back();
    return plain.empty() ? "Keyboard" : plain;
}

constexpr int kMaxBleBonds = 8;
constexpr int kMaxBleNearby = 12;

struct BleKeyboard {
    uint8_t address[6] = {};
    uint8_t addressType = 0;
    bool connected = false;
    char name[48] = {};
};

struct BleMidiStatus {
    BleRadio radio = BleRadio::Unsupported;
    BlePairing pairing = BlePairing::Idle;
    uint8_t links = 0;
    uint8_t bonds = 0;
    uint32_t intervalUs = 0;
    uint32_t holdUs = 0;
    uint32_t maxHeldUs = 0;
    uint32_t late = 0;
    uint32_t onTime = 0;
    uint32_t packets = 0;
    uint32_t reconnects = 0;
    bool stampsTrusted = true;
    char name[48] = {};
    BleKeyboard keyboards[kMaxBleBonds];
    uint8_t nearbyCount = 0;
    BleKeyboard nearby[kMaxBleNearby];
};

inline void writeBleStatusField(const BleMidiStatus& s, char* out, size_t capacity) {
    out[0] = 0;
    if (s.radio == BleRadio::Unsupported) return;
    std::snprintf(out, capacity,
        "\"ble_midi\":{\"radio\":\"%s\",\"pairing\":\"%s\",\"links\":%u,\"remembered\":%u,\"interval_us\":%u,\"hold_us\":%u,\"max_held_us\":%u,"
        "\"late\":%u,\"on_time\":%u,\"packets\":%u,\"reconnects\":%u,\"stamps_trusted\":%s,\"name\":\"%s\"},",
        bleRadioName(s.radio), blePairingName(s.pairing), s.links, s.bonds, s.intervalUs, s.holdUs, s.maxHeldUs,
        s.late, s.onTime, s.packets, s.reconnects, s.stampsTrusted ? "true" : "false", s.name);
}

struct BleMidiConfig {
    bool enabled = true;
    bool dejitter = true;
    bool clockToKeyboard = false;
    uint16_t intervalFloorUnits = 6;
};

inline BleMidiConfig& bleMidiConfig() {
    static BleMidiConfig config;
    return config;
}

inline bool readOnOff(const char* value, bool& out) {
    auto is = [&](const char* w) { const char* a = value; const char* b = w; while (*a && *b && *a == *b) { a++; b++; } return !*b && (!*a || *a == ' ' || *a == '\t' || *a == '\r' || *a == '\n'); };
    if (is("on") || is("yes") || is("true") || is("1")) { out = true; return true; }
    if (is("off") || is("no") || is("false") || is("0")) { out = false; return true; }
    return false;
}

inline bool parseBleMidiConfigLine(const char* line, BleMidiConfig& config) {
    while (*line == ' ' || *line == '\t') line++;
    auto value = [&](const char* key) -> const char* {
        const char* a = line;
        const char* k = key;
        while (*k && *a == *k) { a++; k++; }
        if (*k) return nullptr;
        while (*a == ' ' || *a == '\t') a++;
        if (*a != '=') return nullptr;
        a++;
        while (*a == ' ' || *a == '\t') a++;
        return a;
    };
    if (const char* v = value("keyboard_follows_our_clock")) return readOnOff(v, config.clockToKeyboard);
    if (const char* v = value("ble_midi_dejitter")) return readOnOff(v, config.dejitter);
    if (const char* v = value("ble_midi_interval_ms")) {
        double ms = 0;
        int whole = 0, frac = 0, fracDigits = 0;
        const char* p = v;
        while (*p >= '0' && *p <= '9') whole = whole * 10 + (*p++ - '0');
        if (*p == '.') { p++; while (*p >= '0' && *p <= '9' && fracDigits < 3) { frac = frac * 10 + (*p++ - '0'); fracDigits++; } }
        ms = whole;
        double scale = 1.0;
        for (int i = 0; i < fracDigits; i++) scale *= 10.0;
        ms += frac / scale;
        const int units = (int)(ms / 1.25 + 0.5);
        config.intervalFloorUnits = (uint16_t)(units < 6 ? 6 : units > 12 ? 12 : units);
        return true;
    }
    if (const char* v = value("ble_midi")) return readOnOff(v, config.enabled);
    return false;
}

}

#endif
