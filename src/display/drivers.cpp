#include "drivers.h"
#include "text_layout.h"

#include <chrono>

namespace aloop {

namespace {
constexpr uint8_t kPcfRs = 0x01;
constexpr uint8_t kPcfEn = 0x04;
constexpr uint8_t kPcfBacklight = 0x08;
constexpr int kCfaAckMs = 250;
constexpr int kCfaTries = 3;
constexpr size_t kCfaMaxData = 22;
}

void TextDisplay::resetShadow() {
    m_shadow.assign((size_t)m_rows, std::string((size_t)m_cols, '\0'));
}

bool TextDisplay::show(const std::vector<std::string>& rows) {
    for (int r = 0; r < m_rows && r < (int)rows.size(); r++) {
        const std::string& line = rows[(size_t)r];
        std::string& old = m_shadow[(size_t)r];
        const auto shown = [&](int i) { return i < (int)line.size() ? line[(size_t)i] : ' '; };
        int a = 0, b = m_cols - 1;
        while (a < m_cols && shown(a) == old[(size_t)a]) a++;
        if (a == m_cols) continue;
        while (b > a && shown(b) == old[(size_t)b]) b--;
        if (b < (int)line.size()) {
            if (!writeSpan(a, r, line.data() + a, b - a + 1)) return false;
        } else {
            std::string padded = line;
            padded.resize((size_t)m_cols, ' ');
            if (!writeSpan(a, r, padded.data() + a, b - a + 1)) return false;
        }
        for (int i = a; i <= b; i++) old[(size_t)i] = shown(i);
    }
    return true;
}

void Hd44780Pcf8574::nibble(std::vector<uint8_t>& out, uint8_t value, bool data) const {
    const uint8_t b = (uint8_t)(((value & 0x0F) << 4) | kPcfBacklight | (data ? kPcfRs : 0));
    out.push_back((uint8_t)(b | kPcfEn));
    out.push_back(b);
}

void Hd44780Pcf8574::byte(std::vector<uint8_t>& out, uint8_t value, bool data) const {
    nibble(out, (uint8_t)(value >> 4), data);
    nibble(out, value, data);
}

bool Hd44780Pcf8574::begin() {
    const uint8_t idle = kPcfBacklight;
    if (!m_link.write(&idle, 1)) return false;
    m_link.sleepUs(50000);
    const int waits[4] = {4500, 150, 150, 150};
    const uint8_t wake[4] = {0x3, 0x3, 0x3, 0x2};
    for (int i = 0; i < 4; i++) {
        std::vector<uint8_t> out;
        nibble(out, wake[i], false);
        if (!m_link.write(out.data(), out.size())) return false;
        m_link.sleepUs(waits[i]);
    }
    std::vector<uint8_t> out;
    byte(out, m_rows > 1 ? 0x28 : 0x20, false);
    byte(out, 0x08, false);
    byte(out, 0x01, false);
    if (!m_link.write(out.data(), out.size())) return false;
    m_link.sleepUs(2000);
    out.clear();
    byte(out, 0x06, false);
    byte(out, 0x0C, false);
    byte(out, 0x40, false);
    for (int slot = 0; slot < kTextGlyphCount; slot++) {
        uint8_t rows[8];
        textGlyphRows(slot, rows);
        for (uint8_t r : rows) byte(out, r, true);
    }
    if (!m_link.write(out.data(), out.size())) return false;
    resetShadow();
    return true;
}

bool Hd44780Pcf8574::writeSpan(int col, int row, const char* text, int n) {
    const uint8_t base = (uint8_t)((row & 1 ? 0x40 : 0x00) + (row >= 2 ? m_cols : 0));
    std::vector<uint8_t> out;
    byte(out, (uint8_t)(0x80 | (base + col)), false);
    for (int i = 0; i < n; i++) byte(out, (uint8_t)text[i], true);
    return m_link.write(out.data(), out.size());
}

uint16_t crystalfontzCrc(const uint8_t* data, size_t n) {
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < n; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++) crc = (crc & 1) ? (uint16_t)((crc >> 1) ^ 0x8408) : (uint16_t)(crc >> 1);
    }
    return (uint16_t)~crc;
}

bool Crystalfontz::sizeForModel(const std::string& version, int& cols, int& rows) {
    struct Model { const char* name; int cols; int rows; };
    static const Model kModels[] = {
        {"CFA533", 16, 2}, {"CFA631", 20, 2}, {"CFA633", 16, 2},
        {"CFA635", 20, 4}, {"CFA735", 20, 4}, {"CFA835", 20, 4},
    };
    for (const Model& m : kModels)
        if (version.compare(0, 6, m.name) == 0) { cols = m.cols; rows = m.rows; return true; }
    return false;
}

bool Crystalfontz::command(uint8_t type, const uint8_t* data, uint8_t n, std::vector<uint8_t>* reply) {
    if (n > kCfaMaxData) return false;
    uint8_t pkt[kCfaMaxData + 4];
    pkt[0] = type;
    pkt[1] = n;
    for (uint8_t i = 0; i < n; i++) pkt[2 + i] = data[i];
    const uint16_t crc = crystalfontzCrc(pkt, (size_t)n + 2);
    pkt[n + 2] = (uint8_t)(crc & 0xFF);
    pkt[n + 3] = (uint8_t)(crc >> 8);
    for (int attempt = 0; attempt < kCfaTries; attempt++) {
        if (!m_link.write(pkt, (size_t)n + 4)) return false;
        std::vector<uint8_t> buf;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(kCfaAckMs);
        while (std::chrono::steady_clock::now() < deadline) {
            uint8_t in[64];
            const int got = m_link.read(in, sizeof in, 20);
            if (got < 0) return false;
            buf.insert(buf.end(), in, in + got);
            while (buf.size() >= 4) {
                const size_t len = buf[1];
                if (len > kCfaMaxData) { buf.erase(buf.begin()); continue; }
                if (buf.size() < len + 4) break;
                const uint16_t want = (uint16_t)(buf[len + 2] | (buf[len + 3] << 8));
                if (crystalfontzCrc(buf.data(), len + 2) != want) { buf.erase(buf.begin()); continue; }
                const uint8_t t = buf[0];
                if (t == (uint8_t)(0x40 | type)) {
                    if (reply) reply->assign(buf.begin() + 2, buf.begin() + 2 + (long)len);
                    return true;
                }
                if (t == (uint8_t)(0xC0 | type)) return false;
                buf.erase(buf.begin(), buf.begin() + (long)len + 4);
            }
        }
    }
    return false;
}

bool Crystalfontz::begin() {
    const uint8_t ping[2] = {'a', 'l'};
    if (!command(0x00, ping, 2)) return false;
    std::vector<uint8_t> version;
    if (command(0x01, nullptr, 0, &version)) sizeForModel(std::string(version.begin(), version.end()), m_cols, m_rows);
    if (!command(0x06, nullptr, 0)) return false;
    for (int slot = kGlyphBarBase; slot <= kGlyphHollow; slot++) {
        uint8_t data[9];
        data[0] = (uint8_t)slot;
        textGlyphRows(slot, data + 1);
        if (!command(0x09, data, 9)) return false;
    }
    resetShadow();
    return true;
}

bool Crystalfontz::writeSpan(int col, int row, const char* text, int n) {
    uint8_t data[kCfaMaxData];
    if (n > (int)kCfaMaxData - 2) n = (int)kCfaMaxData - 2;
    data[0] = (uint8_t)col;
    data[1] = (uint8_t)row;
    for (int i = 0; i < n; i++) data[2 + i] = (uint8_t)text[i];
    return command(0x1F, data, (uint8_t)(n + 2));
}

bool MatrixOrbital::begin() {
    std::vector<uint8_t> out = {0xFE, 0x58, 0xFE, 0x52, 0xFE, 0x54, 0xFE, 0x42, 0x00};
    for (int slot = kGlyphBarBase; slot <= kGlyphHollow; slot++) {
        uint8_t rows[8];
        textGlyphRows(slot, rows);
        out.push_back(0xFE);
        out.push_back(0x4E);
        out.push_back((uint8_t)slot);
        out.insert(out.end(), rows, rows + 8);
    }
    if (!m_link.write(out.data(), out.size())) return false;
    resetShadow();
    return true;
}

bool MatrixOrbital::writeSpan(int col, int row, const char* text, int n) {
    std::vector<uint8_t> out = {0xFE, 0x47, (uint8_t)(col + 1), (uint8_t)(row + 1)};
    out.insert(out.end(), text, text + n);
    return m_link.write(out.data(), out.size());
}

bool MonoOled::commands(std::initializer_list<uint8_t> cmds) {
    std::vector<uint8_t> out;
    out.push_back(0x00);
    out.insert(out.end(), cmds.begin(), cmds.end());
    return m_link.write(out.data(), out.size());
}

bool MonoOled::begin() {
    const bool tall = m_height >= 64;
    if (!commands({0xAE, 0xD5, 0x80, 0xA8, (uint8_t)(m_height - 1), 0xD3, 0x00, 0x40})) return false;
    if (m_sh1106) {
        if (!commands({0xAD, 0x8B})) return false;
    } else {
        if (!commands({0x8D, 0x14, 0x20, 0x02})) return false;
    }
    if (!commands({0xA1, 0xC8, 0xDA, (uint8_t)(tall ? 0x12 : 0x02), 0x81, 0xCF, 0xD9, 0xF1, 0xDB, 0x40, 0xA4, 0xA6, 0xAF}))
        return false;
    m_shadow.clear();
    return true;
}

bool MonoOled::show(const Canvas& c) {
    const int pages = m_height / 8;
    const bool fresh = m_shadow.empty();
    if (fresh) m_shadow.assign((size_t)(128 * pages), 0);
    const int litWidth = c.width() < 128 ? c.width() : 128;
    for (int p = 0; p < pages; p++) {
        uint8_t page[128] = {};
        for (int b = 0; b < 8 && p * 8 + b < c.height(); b++) {
            const uint8_t* row = c.pixels() + (size_t)(p * 8 + b) * (size_t)c.width();
            const uint8_t bit = (uint8_t)(1u << b);
            for (int x = 0; x < litWidth; x++) page[x] |= row[x] != kBlack ? bit : 0;
        }
        uint8_t* old = &m_shadow[(size_t)(p * 128)];
        int a = 0, z = 127;
        if (!fresh) {
            while (a < 128 && page[a] == old[a]) a++;
            if (a == 128) continue;
            while (z > a && page[z] == old[z]) z--;
        }
        const int col = a + (m_sh1106 ? 2 : 0);
        if (!commands({(uint8_t)(0xB0 | p), (uint8_t)(col & 0x0F), (uint8_t)(0x10 | (col >> 4))})) return false;
        std::vector<uint8_t> out;
        out.push_back(0x40);
        out.insert(out.end(), page + a, page + z + 1);
        if (!m_link.write(out.data(), out.size())) return false;
        for (int x = a; x <= z; x++) old[x] = page[x];
    }
    return true;
}

}
