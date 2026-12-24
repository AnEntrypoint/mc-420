#include "drivers.h"
#include "text_layout.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <utility>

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

bool TextDisplay::nextChangedRun(const std::string& line, int row, int from, int& first, int& last) const {
    const std::string& old = m_shadow[(size_t)row];
    const auto changed = [&](int i) { return (i < (int)line.size() ? line[(size_t)i] : ' ') != old[(size_t)i]; };
    first = from;
    while (first < m_cols && !changed(first)) first++;
    if (first == m_cols) return false;
    last = first;
    for (int i = first + 1; i < m_cols && i - last <= cheapestGapToSkip(); i++)
        if (changed(i)) last = i;
    return true;
}

double TextDisplay::pendingUs(const std::vector<std::string>& rows, int rowCount) const {
    double us = 0.0;
    int first, last;
    for (int r = 0; r < rowCount && r < m_rows && r < (int)rows.size(); r++)
        for (int from = 0; nextChangedRun(rows[(size_t)r], r, from, first, last); from = last + 1) us += spanUs(last - first + 1);
    return us;
}

bool TextDisplay::show(const std::vector<std::string>& rows) {
    int first, last;
    for (int r = 0; r < m_rows && r < (int)rows.size(); r++) {
        std::string line = rows[(size_t)r];
        line.resize((size_t)m_cols, ' ');
        for (int from = 0; nextChangedRun(line, r, from, first, last); from = last + 1) {
            const size_t n = (size_t)(last - first + 1);
            if (!writeSpan(first, r, line.data() + first, (int)n)) return false;
            m_shadow[(size_t)r].replace((size_t)first, n, line, (size_t)first, n);
        }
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
    const auto sent = std::chrono::steady_clock::now();
    if (!command(0x1F, data, (uint8_t)(n + 2))) return false;
    const double tookUs = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - sent).count();
    const double answerUs = std::max(0.0, tookUs - (double)(kFramingBytes + n) * m_link.usPerByte());
    m_answerUs += kAnswerSmoothing * (answerUs - m_answerUs);
    return true;
}

namespace {
constexpr uint8_t kMoCommand = 0xFE;
constexpr uint8_t kMoReadModuleType = 0x37;
constexpr uint8_t kMoSetBaud = 0x39;
constexpr int kMoAnswerMs = 100;
constexpr int kMoBaudSettleUs = 50000;

struct MoSpeed { int baud; uint8_t code; };
constexpr MoSpeed kMoSpeeds[] = {{115200, 0x08}, {57600, 0x10}, {38400, 0x19}, {19200, 0x33}, {9600, 0x67}};

uint8_t moSpeedCode(int baud) {
    for (const MoSpeed& s : kMoSpeeds)
        if (s.baud == baud) return s.code;
    return 0;
}
}

bool MatrixOrbital::answersAt(int baud) {
    if (!m_link.setBaud(baud)) return false;
    uint8_t stale[64];
    while (m_link.read(stale, sizeof stale, 0) > 0) {}
    const uint8_t ask[] = {kMoCommand, kMoReadModuleType};
    uint8_t type = 0;
    return m_link.write(ask, sizeof ask) && m_link.read(&type, 1, kMoAnswerMs) == 1 && type != 0x00 && type != 0xFF;
}

int MatrixOrbital::findBaud(int likely) {
    if (answersAt(likely)) return likely;
    for (const MoSpeed& s : kMoSpeeds)
        if (s.baud != likely && answersAt(s.baud)) return s.baud;
    return 0;
}

int MatrixOrbital::raiseBaud(int wanted) {
    const uint8_t code = moSpeedCode(wanted);
    const int found = findBaud(code ? wanted : kFactoryBaud);
    if (!found) {
        m_link.setBaud(kFactoryBaud);
        return kFactoryBaud;
    }
    if (!code || found == wanted) return found;
    const uint8_t change[] = {kMoCommand, kMoSetBaud, code};
    if (!m_link.write(change, sizeof change)) return found;
    m_link.sleepUs(kMoBaudSettleUs);
    const int now = findBaud(wanted);
    if (now) return now;
    m_link.setBaud(found);
    return found;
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

void MonoOled::packPage(const Canvas& c, int page, uint8_t (&columns)[128]) const {
    std::memset(columns, 0, sizeof columns);
    const int litWidth = c.width() < 128 ? c.width() : 128;
    for (int b = 0; b < 8 && page * 8 + b < c.height(); b++) {
        const uint8_t* row = c.pixels() + (size_t)(page * 8 + b) * (size_t)c.width();
        const uint8_t bit = (uint8_t)(1u << b);
        for (int x = 0; x < litWidth; x++) columns[x] |= row[x] != kBlack ? bit : 0;
    }
}

bool MonoOled::changedColumns(const uint8_t (&columns)[128], int page, int& first, int& last) const {
    first = 0;
    last = 127;
    if (m_shadow.empty()) return true;
    const uint8_t* old = &m_shadow[(size_t)(page * 128)];
    while (first < 128 && columns[first] == old[first]) first++;
    if (first == 128) return false;
    while (last > first && columns[last] == old[last]) last--;
    return true;
}

double MonoOled::pendingUs(const Canvas& c, int pageCount) const {
    constexpr int kAddressBytesPerPage = 1 + 4 + 1 + 1;
    int bytes = 0, first, last;
    for (int p = 0; p < pageCount; p++) {
        uint8_t columns[128];
        packPage(c, p, columns);
        if (changedColumns(columns, p, first, last)) bytes += kAddressBytesPerPage + last - first + 1;
    }
    return (double)bytes * m_link.usPerByte();
}

bool MonoOled::show(const Canvas& c) {
    const int pages = m_height / 8;
    int first, last;
    std::vector<uint8_t> shown((size_t)(128 * pages));
    for (int p = 0; p < pages; p++) {
        uint8_t columns[128];
        packPage(c, p, columns);
        std::memcpy(&shown[(size_t)(p * 128)], columns, sizeof columns);
        if (!changedColumns(columns, p, first, last)) continue;
        const int col = first + (m_sh1106 ? 2 : 0);
        if (!commands({(uint8_t)(0xB0 | p), (uint8_t)(col & 0x0F), (uint8_t)(0x10 | (col >> 4))})) return false;
        std::vector<uint8_t> out;
        out.push_back(0x40);
        out.insert(out.end(), columns + first, columns + last + 1);
        if (!m_link.write(out.data(), out.size())) return false;
    }
    m_shadow = std::move(shown);
    return true;
}

}
