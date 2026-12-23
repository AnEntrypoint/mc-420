#ifndef ALOOP_DEVICE_PASSWORD_H
#define ALOOP_DEVICE_PASSWORD_H

#include "remote_token.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>

namespace aloop {

constexpr const char* kDefaultDevicePassword = "mc420";
constexpr const char* kPublishedRootHash = "$6$rounds=200000$mc420default$w9La0JYClkF/g3A8sEA9./BXdZQQK49JJFbVVaFdjMJ3GrydFfE9UlD27ku/jJxvw.oP2zjPM.s537DTly0HM/";
constexpr uint32_t kPasswordRounds = 200000;
constexpr size_t kFewestPasswordChars = 8;
constexpr size_t kMostPasswordBytes = 128;

class Sha512 {
public:
    void add(const void* data, size_t bytes) {
        const uint8_t* in = static_cast<const uint8_t*>(data);
        m_total += bytes;
        while (bytes > 0) {
            const size_t room = sizeof m_block - m_filled;
            const size_t take = bytes < room ? bytes : room;
            std::memcpy(m_block + m_filled, in, take);
            m_filled += take;
            in += take;
            bytes -= take;
            if (m_filled == sizeof m_block) {
                compress();
                m_filled = 0;
            }
        }
    }
    void add(const std::string& text) { add(text.data(), text.size()); }

    std::string raw() {
        const uint64_t bits = m_total * 8u;
        const uint8_t marker = 0x80, zero = 0;
        uint8_t length[16] = {};
        for (int i = 0; i < 8; i++) length[8 + i] = (uint8_t)(bits >> (56 - 8 * i));
        add(&marker, 1);
        while (m_filled != sizeof m_block - sizeof length) add(&zero, 1);
        add(length, sizeof length);
        std::string out;
        for (const uint64_t word : m_state)
            for (int shift = 56; shift >= 0; shift -= 8) out += (char)(uint8_t)(word >> shift);
        return out;
    }

private:
    static uint64_t turn(uint64_t x, int n) { return (x >> n) | (x << (64 - n)); }

    void compress() {
        static const uint64_t rounds[80] = {
            0x428a2f98d728ae22ull, 0x7137449123ef65cdull, 0xb5c0fbcfec4d3b2full, 0xe9b5dba58189dbbcull, 0x3956c25bf348b538ull,
            0x59f111f1b605d019ull, 0x923f82a4af194f9bull, 0xab1c5ed5da6d8118ull, 0xd807aa98a3030242ull, 0x12835b0145706fbeull,
            0x243185be4ee4b28cull, 0x550c7dc3d5ffb4e2ull, 0x72be5d74f27b896full, 0x80deb1fe3b1696b1ull, 0x9bdc06a725c71235ull,
            0xc19bf174cf692694ull, 0xe49b69c19ef14ad2ull, 0xefbe4786384f25e3ull, 0x0fc19dc68b8cd5b5ull, 0x240ca1cc77ac9c65ull,
            0x2de92c6f592b0275ull, 0x4a7484aa6ea6e483ull, 0x5cb0a9dcbd41fbd4ull, 0x76f988da831153b5ull, 0x983e5152ee66dfabull,
            0xa831c66d2db43210ull, 0xb00327c898fb213full, 0xbf597fc7beef0ee4ull, 0xc6e00bf33da88fc2ull, 0xd5a79147930aa725ull,
            0x06ca6351e003826full, 0x142929670a0e6e70ull, 0x27b70a8546d22ffcull, 0x2e1b21385c26c926ull, 0x4d2c6dfc5ac42aedull,
            0x53380d139d95b3dfull, 0x650a73548baf63deull, 0x766a0abb3c77b2a8ull, 0x81c2c92e47edaee6ull, 0x92722c851482353bull,
            0xa2bfe8a14cf10364ull, 0xa81a664bbc423001ull, 0xc24b8b70d0f89791ull, 0xc76c51a30654be30ull, 0xd192e819d6ef5218ull,
            0xd69906245565a910ull, 0xf40e35855771202aull, 0x106aa07032bbd1b8ull, 0x19a4c116b8d2d0c8ull, 0x1e376c085141ab53ull,
            0x2748774cdf8eeb99ull, 0x34b0bcb5e19b48a8ull, 0x391c0cb3c5c95a63ull, 0x4ed8aa4ae3418acbull, 0x5b9cca4f7763e373ull,
            0x682e6ff3d6b2b8a3ull, 0x748f82ee5defb2fcull, 0x78a5636f43172f60ull, 0x84c87814a1f0ab72ull, 0x8cc702081a6439ecull,
            0x90befffa23631e28ull, 0xa4506cebde82bde9ull, 0xbef9a3f7b2c67915ull, 0xc67178f2e372532bull, 0xca273eceea26619cull,
            0xd186b8c721c0c207ull, 0xeada7dd6cde0eb1eull, 0xf57d4f7fee6ed178ull, 0x06f067aa72176fbaull, 0x0a637dc5a2c898a6ull,
            0x113f9804bef90daeull, 0x1b710b35131c471bull, 0x28db77f523047d84ull, 0x32caab7b40c72493ull, 0x3c9ebe0a15c9bebcull,
            0x431d67c49c100d4cull, 0x4cc5d4becb3e42b6ull, 0x597f299cfc657e2aull, 0x5fcb6fab3ad6faecull, 0x6c44198c4a475817ull };
        uint64_t w[80];
        for (int i = 0; i < 16; i++) {
            w[i] = 0;
            for (int b = 0; b < 8; b++) w[i] = w[i] << 8 | m_block[8 * i + b];
        }
        for (int i = 16; i < 80; i++) {
            const uint64_t s0 = turn(w[i - 15], 1) ^ turn(w[i - 15], 8) ^ (w[i - 15] >> 7);
            const uint64_t s1 = turn(w[i - 2], 19) ^ turn(w[i - 2], 61) ^ (w[i - 2] >> 6);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint64_t a = m_state[0], b = m_state[1], c = m_state[2], d = m_state[3];
        uint64_t e = m_state[4], f = m_state[5], g = m_state[6], h = m_state[7];
        for (int i = 0; i < 80; i++) {
            const uint64_t t1 = h + (turn(e, 14) ^ turn(e, 18) ^ turn(e, 41)) + ((e & f) ^ (~e & g)) + rounds[i] + w[i];
            const uint64_t t2 = (turn(a, 28) ^ turn(a, 34) ^ turn(a, 39)) + ((a & b) ^ (a & c) ^ (b & c));
            h = g; g = f; f = e; e = d + t1;
            d = c; c = b; b = a; a = t1 + t2;
        }
        m_state[0] += a; m_state[1] += b; m_state[2] += c; m_state[3] += d;
        m_state[4] += e; m_state[5] += f; m_state[6] += g; m_state[7] += h;
    }

    uint64_t m_state[8] = { 0x6a09e667f3bcc908ull, 0xbb67ae8584caa73bull, 0x3c6ef372fe94f82bull, 0xa54ff53a5f1d36f1ull,
                            0x510e527fade682d1ull, 0x9b05688c2b3e6c1full, 0x1f83d9abfb41bd6bull, 0x5be0cd19137e2179ull };
    uint8_t m_block[128] = {};
    size_t m_filled = 0;
    uint64_t m_total = 0;
};

constexpr const char* kCryptAlphabet = "./0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";

struct RootHash {
    static constexpr size_t kSaltChars = 16, kDigestChars = 86;
    static constexpr uint32_t kUnnamedRounds = 5000, kFewestRounds = 1000, kMostRounds = 1000000;
    uint32_t rounds = kUnnamedRounds;
    std::string salt, digest;

    static bool parse(const std::string& text, RootHash& out) {
        if (text.compare(0, 3, "$6$") != 0) return false;
        size_t at = 3;
        if (text.compare(at, 7, "rounds=") == 0) {
            const size_t end = text.find('$', at);
            const std::string count = end == std::string::npos ? std::string() : text.substr(at + 7, end - at - 7);
            if (count.empty() || count.size() > 7 || count.find_first_not_of("0123456789") != std::string::npos) return false;
            out.rounds = (uint32_t)strtoul(count.c_str(), nullptr, 10);
            if (out.rounds < kFewestRounds || out.rounds > kMostRounds) return false;
            at = end + 1;
        }
        const size_t end = text.find('$', at);
        if (end == std::string::npos) return false;
        out.salt = text.substr(at, end - at);
        out.digest = text.substr(end + 1);
        return !out.salt.empty() && out.salt.size() <= kSaltChars && out.digest.size() == kDigestChars && out.salt.find_first_not_of(kCryptAlphabet) == std::string::npos
            && out.digest.find_first_not_of(kCryptAlphabet) == std::string::npos;
    }
};

inline bool isRootHash(const std::string& text) {
    RootHash parts;
    return RootHash::parse(text, parts);
}

inline std::string sha512CryptDigest(const std::string& password, const std::string& salt, uint32_t rounds) {
    const auto stretched = [](const std::string& block, size_t bytes) {
        std::string out;
        while (out.size() < bytes) out += block.substr(0, bytes - out.size());
        return out;
    };
    Sha512 mixer;
    mixer.add(password); mixer.add(salt); mixer.add(password);
    const std::string mixed = mixer.raw();
    Sha512 first;
    first.add(password); first.add(salt); first.add(stretched(mixed, password.size()));
    for (size_t bits = password.size(); bits > 0; bits >>= 1) first.add(bits & 1 ? mixed : password);
    std::string state = first.raw();
    Sha512 ofPassword;
    for (size_t i = 0; i < password.size(); i++) ofPassword.add(password);
    const std::string p = stretched(ofPassword.raw(), password.size());
    Sha512 ofSalt;
    for (int i = 0; i < 16 + (int)(uint8_t)state[0]; i++) ofSalt.add(salt);
    const std::string s = stretched(ofSalt.raw(), salt.size());
    for (uint32_t i = 0; i < rounds; i++) {
        Sha512 h;
        h.add(i & 1 ? p : state);
        if (i % 3) h.add(s);
        if (i % 7) h.add(p);
        h.add(i & 1 ? state : p);
        state = h.raw();
    }
    std::string out;
    const auto put = [&out](uint32_t bits, int chars) {
        for (; chars > 0; chars--, bits >>= 6) out += kCryptAlphabet[bits & 63u];
    };
    const auto byteAt = [&state](int i) { return (uint32_t)(uint8_t)state[(size_t)i]; };
    int a = 0, b = 21, c = 42;
    for (int i = 0; i < 21; i++) {
        put(byteAt(a) << 16 | byteAt(b) << 8 | byteAt(c), 4);
        const int next = b + 1;
        b = c + 1;
        c = a + 1;
        a = next;
    }
    put(byteAt(63), 2);
    return out;
}

inline std::string rootHashOf(const std::string& password, const std::string& salt, uint32_t rounds = kPasswordRounds) {
    return "$6$rounds=" + std::to_string(rounds) + "$" + salt + "$" + sha512CryptDigest(password, salt, rounds);
}

inline bool opensRootHash(const std::string& password, const std::string& hash) {
    RootHash parts;
    return RootHash::parse(hash, parts) && sameSecret(sha512CryptDigest(password, parts.salt, parts.rounds), parts.digest);
}

inline std::string rootHashIn(const std::string& shadow) {
    for (size_t at = 0; at < shadow.size();) {
        const size_t end = std::min(shadow.find('\n', at), shadow.size());
        if (shadow.compare(at, 5, "root:") == 0) {
            const std::string rest = shadow.substr(at + 5, end - at - 5);
            return rest.substr(0, rest.find(':'));
        }
        at = end + 1;
    }
    return {};
}

inline std::string withRootHash(const std::string& shadow, const std::string& hash) {
    std::string out;
    bool found = false;
    for (size_t at = 0; at < shadow.size();) {
        const size_t end = std::min(shadow.find('\n', at), shadow.size());
        const std::string line = shadow.substr(at, end - at);
        const size_t colon = line.compare(0, 5, "root:") == 0 ? line.find(':', 5) : std::string::npos;
        out += colon == std::string::npos ? line : "root:" + hash + line.substr(colon);
        out += '\n';
        found = found || colon != std::string::npos;
        at = end + 1;
    }
    return found ? out : "root:" + hash + ":19000:0:::::\n" + out;
}

inline std::string whyNotAPassword(const std::string& password) {
    size_t chars = 0;
    for (const char c : password) {
        if ((unsigned char)c < 0x20 || c == 0x7F) return "a password holds no line breaks or control characters";
        chars += ((unsigned char)c & 0xC0) != 0x80;
    }
    if (chars < kFewestPasswordChars) return "the new password needs at least 8 characters";
    if (password.size() > kMostPasswordBytes) return "the new password is too long";
    return {};
}

}

#endif
