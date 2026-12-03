#include "display/drivers.h"
#include "display/text_layout.h"

#include <cstdio>
#include <cstring>
#include <deque>
#include <string>
#include <vector>

using namespace aloop;

namespace {

int g_failures = 0;

void check(bool ok, const char* what) {
    std::printf("%-64s %s\n", what, ok ? "PASS" : "FAIL");
    if (!ok) g_failures++;
}

class FakeLink : public ByteLink {
public:
    std::vector<std::vector<uint8_t>> writes;
    std::deque<uint8_t> pending;
    std::string version = "CFA633:h1.4,k1.9";
    bool crystalfontz = false;

    bool write(const uint8_t* data, size_t n) override {
        writes.emplace_back(data, data + n);
        if (crystalfontz) answer(data, n);
        return true;
    }
    int read(uint8_t* data, size_t n, int) override {
        size_t k = 0;
        while (k < n && !pending.empty()) { data[k++] = pending.front(); pending.pop_front(); }
        return (int)k;
    }
    void sleepUs(int) override {}

private:
    void queue(uint8_t type, const std::string& payload) {
        std::vector<uint8_t> p = {type, (uint8_t)payload.size()};
        p.insert(p.end(), payload.begin(), payload.end());
        const uint16_t crc = crystalfontzCrc(p.data(), p.size());
        p.push_back((uint8_t)(crc & 0xFF));
        p.push_back((uint8_t)(crc >> 8));
        pending.insert(pending.end(), p.begin(), p.end());
    }
    void answer(const uint8_t* data, size_t n) {
        if (n < 4) return;
        const uint16_t crc = crystalfontzCrc(data, n - 2);
        if (data[n - 2] != (crc & 0xFF) || data[n - 1] != (crc >> 8)) return;
        queue(0x80, std::string("\x01", 1));
        queue((uint8_t)(0x40 | data[0]), data[0] == 0x01 ? version : (data[0] == 0x00 ? std::string((const char*)data + 2, data[1]) : ""));
    }
};

std::vector<std::pair<bool, uint8_t>> decodePcf(const std::vector<uint8_t>& w) {
    std::vector<std::pair<bool, uint8_t>> out;
    std::vector<uint8_t> nibbles;
    bool rs = false;
    for (uint8_t b : w) {
        if (!(b & 0x04)) continue;
        rs = b & 0x01;
        nibbles.push_back((uint8_t)(b >> 4));
        if (nibbles.size() == 2) {
            out.push_back({rs, (uint8_t)((nibbles[0] << 4) | nibbles[1])});
            nibbles.clear();
        }
    }
    return out;
}

}

int main() {
    const uint8_t check9[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
    check(crystalfontzCrc(check9, 9) == 0x906E, "Crystalfontz CRC is CRC-16/X-25 (check value 0x906E)");

    {
        FakeLink link;
        link.crystalfontz = true;
        Crystalfontz cfa(link);
        check(cfa.begin(), "Crystalfontz handshake skips the key report and reads each ack");
        check(cfa.cols() == 16 && cfa.rows() == 2, "Crystalfontz CFA633 version string selects 16x2");
        link.writes.clear();
        check(cfa.show({"PLAY  3/8  120.0", "DUB"}), "Crystalfontz first frame");
        const auto& p = link.writes.front();
        check(p[0] == 0x1F && p[2] == 0 && p[3] == 0 && std::memcmp(&p[4], "PLAY", 4) == 0, "Crystalfontz row 0 is command 31 at col 0 row 0");
        link.writes.clear();
        cfa.show({"PLAY  3/8  120.0", "DUB"});
        check(link.writes.empty(), "Crystalfontz unchanged frame sends nothing");
        cfa.show({"PLAY  4/8  120.0", "DUB"});
        check(link.writes.size() == 1 && link.writes[0][1] == 3 && link.writes[0][2] == 6 && link.writes[0][4] == '4', "Crystalfontz one changed character sends a 1-character span");
        int c = 0, r = 0;
        check(Crystalfontz::sizeForModel("CFA635:h1.5,u2.6", c, r) && c == 20 && r == 4, "Crystalfontz CFA635 is 20x4");
    }

    {
        FakeLink link;
        Hd44780Pcf8574 lcd(link, 20, 4);
        check(lcd.begin(), "HD44780 init");
        check(link.writes[0].size() == 1 && link.writes[0][0] == 0x08, "HD44780 starts with the backlight on and enable low");
        link.writes.clear();
        std::vector<std::string> rows(4, std::string(20, ' '));
        rows[2] = "R" + std::string(19, '.');
        lcd.show(rows);
        bool sawRow2 = false;
        for (const auto& w : link.writes) {
            const auto bytes = decodePcf(w);
            if (!bytes.empty() && !bytes[0].first && bytes[0].second == (0x80 | 0x14) && bytes.size() > 1 && bytes[1].first && bytes[1].second == 'R') sawRow2 = true;
        }
        check(sawRow2, "HD44780 20x4 row 2 starts at DDRAM 0x14 with RS high for data");
        link.writes.clear();
        lcd.show(rows);
        check(link.writes.empty(), "HD44780 unchanged frame sends nothing");
    }

    {
        FakeLink link;
        MonoOled oled(link, false, 64);
        check(oled.begin() && link.writes[0][0] == 0x00 && link.writes[0][1] == 0xAE, "SSD1306 init is a command stream starting display-off");
        link.writes.clear();
        Canvas c(128, 64);
        c.fill(0, 0, 128, 64, kBlack);
        oled.show(c);
        check(link.writes.size() == 16 && link.writes[1].size() == 129 && link.writes[1][0] == 0x40, "SSD1306 first frame writes 8 full pages");
        link.writes.clear();
        oled.show(c);
        check(link.writes.empty(), "SSD1306 unchanged frame sends nothing");
        c.fill(10, 20, 1, 1, kWhite);
        oled.show(c);
        check(link.writes.size() == 2 && link.writes[0][1] == 0xB2 && link.writes[0][2] == 0x0A && link.writes[1].size() == 2 && link.writes[1][1] == 0x10,
              "SSD1306 one pixel at (10,20) rewrites page 2 column 10 bit 4 only");
    }

    {
        FakeLink link;
        MonoOled oled(link, true, 64);
        oled.begin();
        bool pump = false;
        for (const auto& w : link.writes)
            for (size_t i = 1; i + 1 < w.size(); i++) if (w[i] == 0xAD && w[i + 1] == 0x8B) pump = true;
        check(pump, "SH1106 enables its DC-DC with 0xAD 0x8B");
        link.writes.clear();
        Canvas c(128, 64);
        oled.show(c);
        check(link.writes[0][2] == 0x02 && link.writes[0][3] == 0x10, "SH1106 pages start at column 2");
    }

    {
        FakeLink link;
        MatrixOrbital mo(link, 20, 4);
        mo.begin();
        check(link.writes[0][0] == 0xFE && link.writes[0][1] == 0x58, "Matrix Orbital init clears the screen");
        std::vector<std::string> rows(4, std::string(20, ' '));
        mo.show(rows);
        link.writes.clear();
        rows[1] = "    X";
        mo.show(rows);
        check(link.writes.size() == 1 && link.writes[0][0] == 0xFE && link.writes[0][1] == 0x47 && link.writes[0][2] == 5 && link.writes[0][3] == 2 && link.writes[0][4] == 'X',
              "Matrix Orbital span is 0xFE 0x47 col row (1-based) then text");
    }

    {
        uint8_t rows[8];
        textGlyphRows(kGlyphBarBase, rows);
        bool one = rows[0] == 0x10;
        textGlyphRows(kGlyphFull, rows);
        check(one && rows[7] == 0x1F, "bar glyphs fill from the left, 1 to 5 columns");
    }

    std::printf("display-drivers: %s\n", g_failures ? "FAIL" : "PASS");
    return g_failures ? 1 : 0;
}
