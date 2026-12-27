#pragma once

#include "storage/sha256.h"

#include <fcntl.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdint>
#include <cstring>
#include <ctime>
#include <string>
#include <string_view>
#include <vector>

namespace portal {

inline int64_t monotonicUs() {
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

inline std::string hexOf(const std::string& raw) {
    static const char* digits = "0123456789abcdef";
    std::string out;
    for (unsigned char c : raw) { out += digits[c >> 4]; out += digits[c & 15]; }
    return out;
}

inline std::string rawOfHex(std::string_view hex) {
    auto digit = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : 0; };
    std::string out;
    for (size_t i = 0; i + 1 < hex.size(); i += 2) out += (char)(digit(hex[i]) << 4 | digit(hex[i + 1]));
    return out;
}

inline std::string randomHex(size_t bytes) {
    std::string raw(bytes, '\0');
    size_t have = 0;
    while (have < bytes) {
        const ssize_t got = getrandom(raw.data() + have, bytes - have, 0);
        if (got > 0) have += (size_t)got;
    }
    return hexOf(raw);
}

inline std::string sha256Raw(const std::string& data) {
    aloop::Sha256 h;
    h.add(data.data(), data.size());
    return rawOfHex(h.hex());
}

inline std::string hmacHex(std::string key, const std::string& message) {
    constexpr size_t kBlock = 64;
    if (key.size() > kBlock) key = sha256Raw(key);
    key.resize(kBlock, '\0');
    std::string inner = key, outer = key;
    for (char& c : inner) c ^= 0x36;
    for (char& c : outer) c ^= 0x5c;
    return hexOf(sha256Raw(outer + sha256Raw(inner + message)));
}

inline bool sameBytes(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    unsigned char diff = 0;
    for (size_t i = 0; i < a.size(); i++) diff |= (unsigned char)(a[i] ^ b[i]);
    return diff == 0;
}

inline std::string sha1Raw(const std::string& data) {
    uint32_t h[5] = { 0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0 };
    std::string m = data;
    const uint64_t bits = (uint64_t)data.size() * 8;
    m += (char)0x80;
    while (m.size() % 64 != 56) m += '\0';
    for (int i = 7; i >= 0; i--) m += (char)(bits >> (8 * i));
    auto turn = [](uint32_t x, int n) { return x << n | x >> (32 - n); };
    for (size_t at = 0; at < m.size(); at += 64) {
        uint32_t w[80];
        for (int i = 0; i < 16; i++) {
            const unsigned char* p = (const unsigned char*)m.data() + at + 4 * i;
            w[i] = (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
        }
        for (int i = 16; i < 80; i++) w[i] = turn(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
        for (int i = 0; i < 80; i++) {
            const uint32_t f = i < 20 ? (b & c) | (~b & d) : i < 40 ? b ^ c ^ d : i < 60 ? (b & c) | (b & d) | (c & d) : b ^ c ^ d;
            const uint32_t k = i < 20 ? 0x5A827999 : i < 40 ? 0x6ED9EBA1 : i < 60 ? 0x8F1BBCDC : 0xCA62C1D6;
            const uint32_t t = turn(a, 5) + f + e + k + w[i];
            e = d; d = c; c = turn(b, 30); b = a; a = t;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
    }
    std::string out;
    for (uint32_t v : h) for (int s = 24; s >= 0; s -= 8) out += (char)(v >> s);
    return out;
}

inline std::string base64(const std::string& raw) {
    static const char* set = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    for (size_t i = 0; i < raw.size(); i += 3) {
        uint32_t v = 0;
        int have = 0;
        for (int k = 0; k < 3; k++) { v <<= 8; if (i + k < raw.size()) { v |= (unsigned char)raw[i + k]; have++; } }
        for (int k = 0; k < 4; k++) out += k <= have ? set[v >> (18 - 6 * k) & 63] : '=';
    }
    return out;
}

inline size_t utf8Length(std::string_view s, size_t at) {
    const unsigned char a = (unsigned char)s[at];
    if (a < 0x80) return 1;
    const size_t n = a >= 0xC2 && a <= 0xDF ? 2 : a >= 0xE0 && a <= 0xEF ? 3 : a >= 0xF0 && a <= 0xF4 ? 4 : 0;
    if (!n || at + n > s.size()) return 0;
    const unsigned char b = (unsigned char)s[at + 1];
    if (b < (a == 0xE0 ? 0xA0 : a == 0xF0 ? 0x90 : 0x80) || b > (a == 0xED ? 0x9F : a == 0xF4 ? 0x8F : 0xBF)) return 0;
    for (size_t i = 2; i < n; i++)
        if (((unsigned char)s[at + i] & 0xC0) != 0x80) return 0;
    return n;
}

inline std::string clipped(std::string s, size_t most) {
    if (s.size() <= most) return s;
    while (most && ((unsigned char)s[most] & 0xC0) == 0x80) most--;
    s.resize(most);
    return s;
}

inline std::string jsonText(std::string_view s) {
    std::string out = "\"";
    char esc[8];
    for (size_t at = 0; at < s.size();) {
        const size_t n = utf8Length(s, at);
        if (n != 1) {
            if (n) out.append(s.substr(at, n));
            else out += "\xEF\xBF\xBD";
            at += n ? n : 1;
            continue;
        }
        const char c = s[at++];
        if (c == '"' || c == '\\') { out += '\\'; out += c; }
        else if (c == '\n') out += "\\n";
        else if ((unsigned char)c < 0x20) { snprintf(esc, sizeof esc, "\\u%04x", c); out += esc; }
        else out += c;
    }
    return out + '"';
}

inline std::string trimmed(std::string_view s) {
    const size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string_view::npos) return {};
    return std::string(s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1));
}

inline std::vector<std::string> linesOf(const std::string& text) {
    std::vector<std::string> out;
    size_t at = 0;
    while (at < text.size()) {
        size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        out.push_back(text.substr(at, end - at));
        at = end + 1;
    }
    return out;
}

inline bool writeFileWhole(const std::string& path, const std::string& text, mode_t mode = 0644, bool durable = false) {
    const std::string fresh = path + ".new";
    const int fd = open(fresh.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, mode);
    if (fd < 0) return false;
    size_t done = 0;
    while (done < text.size()) {
        const ssize_t put = write(fd, text.data() + done, text.size() - done);
        if (put <= 0) { close(fd); unlink(fresh.c_str()); return false; }
        done += (size_t)put;
    }
    const bool ok = (!durable || fsync(fd) == 0);
    close(fd);
    if (ok && rename(fresh.c_str(), path.c_str()) == 0) return true;
    unlink(fresh.c_str());
    return false;
}

}
