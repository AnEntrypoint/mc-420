#pragma once

#include "bytes.h"

#include <cstdint>
#include <string>

namespace portal {

class Curve25519 {
public:
    static constexpr size_t kBytes = 32;

    static std::string times(const std::string& scalar, const std::string& point) {
        uint8_t k[kBytes];
        memcpy(k, scalar.data(), sizeof k);
        k[0] &= 248;
        k[31] = (uint8_t)((k[31] & 127) | 64);
        const Field x1 = read(point);
        Field x2 = { { 1 } }, z2 = {}, x3 = x1, z3 = { { 1 } };
        uint64_t swapped = 0;
        for (int t = 254; t >= 0; t--) {
            const uint64_t bit = k[t >> 3] >> (t & 7) & 1;
            exchange(x2, x3, swapped ^ bit);
            exchange(z2, z3, swapped ^ bit);
            swapped = bit;
            const Field a = plus(x2, z2), b = minus(x2, z2), aa = by(a, a), bb = by(b, b), e = minus(aa, bb);
            const Field da = by(minus(x3, z3), a), cb = by(plus(x3, z3), b), sum = plus(da, cb), apart = minus(da, cb);
            x3 = by(sum, sum);
            z3 = by(x1, by(apart, apart));
            x2 = by(aa, bb);
            z2 = by(e, plus(aa, by(e, Field{ { 121665 } })));
        }
        exchange(x2, x3, swapped);
        exchange(z2, z3, swapped);
        return written(by(x2, inverse(z2)));
    }

    static std::string publicOf(const std::string& scalar) {
        std::string base(kBytes, '\0');
        base[0] = 9;
        return times(scalar, base);
    }

private:
    struct Field { uint64_t limb[5]; };
    static constexpr uint64_t kLimb = (1ull << 51) - 1;

    static Field read(const std::string& in) {
        uint64_t word[4] = {};
        for (int i = 0; i < 32; i++) word[i / 8] |= (uint64_t)(uint8_t)in[(size_t)i] << (8 * (i % 8));
        return { { word[0] & kLimb, (word[0] >> 51 | word[1] << 13) & kLimb, (word[1] >> 38 | word[2] << 26) & kLimb, (word[2] >> 25 | word[3] << 39) & kLimb, word[3] >> 12 & kLimb } };
    }

    static void carry(Field& f) {
        for (int i = 0; i < 4; i++) { f.limb[i + 1] += f.limb[i] >> 51; f.limb[i] &= kLimb; }
        f.limb[0] += 19 * (f.limb[4] >> 51);
        f.limb[4] &= kLimb;
    }

    static std::string written(Field f) {
        for (int round = 0; round < 3; round++) carry(f);
        Field less = f;
        less.limb[0] += 19;
        for (int i = 0; i < 4; i++) { less.limb[i + 1] += less.limb[i] >> 51; less.limb[i] &= kLimb; }
        const bool wraps = less.limb[4] >> 51;
        less.limb[4] &= kLimb;
        const uint64_t* l = wraps ? less.limb : f.limb;
        const uint64_t word[4] = { l[0] | l[1] << 51, l[1] >> 13 | l[2] << 38, l[2] >> 26 | l[3] << 25, l[3] >> 39 | l[4] << 12 };
        std::string out;
        for (int i = 0; i < 32; i++) out += (char)(uint8_t)(word[i / 8] >> (8 * (i % 8)));
        return out;
    }

    static void exchange(Field& a, Field& b, uint64_t yes) {
        for (int i = 0; i < 5; i++) {
            const uint64_t t = (0 - yes) & (a.limb[i] ^ b.limb[i]);
            a.limb[i] ^= t;
            b.limb[i] ^= t;
        }
    }

    static Field plus(const Field& a, const Field& b) {
        Field out;
        for (int i = 0; i < 5; i++) out.limb[i] = a.limb[i] + b.limb[i];
        return out;
    }

    static Field minus(const Field& a, const Field& b) {
        Field out;
        for (int i = 0; i < 5; i++) out.limb[i] = a.limb[i] + 4 * (i ? kLimb : kLimb - 18) - b.limb[i];
        return out;
    }

    static Field by(const Field& a, const Field& b) {
        unsigned __int128 wide[5] = {};
        for (int i = 0; i < 5; i++)
            for (int j = 0; j < 5; j++) wide[(i + j) % 5] += (unsigned __int128)a.limb[i] * (i + j < 5 ? b.limb[j] : 19 * b.limb[j]);
        Field out;
        for (int i = 0; i < 4; i++) { wide[i + 1] += (uint64_t)(wide[i] >> 51); out.limb[i] = (uint64_t)wide[i] & kLimb; }
        const uint64_t over = (uint64_t)(wide[4] >> 51);
        out.limb[4] = (uint64_t)wide[4] & kLimb;
        out.limb[0] += 19 * over;
        out.limb[1] += out.limb[0] >> 51;
        out.limb[0] &= kLimb;
        return out;
    }

    static Field inverse(const Field& z) {
        Field out = { { 1 } };
        for (int bit = 254; bit >= 0; bit--) {
            out = by(out, out);
            if (bit != 2 && bit != 4) out = by(out, z);
        }
        return out;
    }
};

class SealedBox {
public:
    SealedBox() : secret_(rawOfHex(randomHex(Curve25519::kBytes))), shown_(hexOf(Curve25519::publicOf(secret_))) {}

    const std::string& shown() const { return shown_; }

    bool open(const std::string& token, const std::string& theirs, const std::string& sealed, std::string& text) const {
        constexpr size_t kTagChars = 64;
        if (theirs.size() != 2 * Curve25519::kBytes || sealed.size() < kTagChars || sealed.size() % 2) return false;
        const std::string shared = Curve25519::times(secret_, rawOfHex(theirs));
        if (shared.find_first_not_of('\0') == std::string::npos) return false;
        const std::string key = hmacHex(token, hexOf(shared) + theirs + shown_);
        const std::string body = sealed.substr(kTagChars);
        if (!sameBytes(hmacHex(key, "tag" + body), sealed.substr(0, kTagChars))) return false;
        text = rawOfHex(body);
        std::string stream;
        for (int block = 0; stream.size() < text.size(); block++) stream += rawOfHex(hmacHex(key, "stream" + std::to_string(block)));
        for (size_t i = 0; i < text.size(); i++) text[i] = (char)(text[i] ^ stream[i]);
        return true;
    }

private:
    std::string secret_, shown_;
};

}
