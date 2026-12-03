#ifndef ALOOP_DISPLAY_DRIVERS_H
#define ALOOP_DISPLAY_DRIVERS_H

#include "canvas.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace aloop {

class ByteLink {
public:
    virtual ~ByteLink() = default;
    virtual bool write(const uint8_t* data, size_t n) = 0;
    virtual int read(uint8_t* data, size_t n, int timeoutMs) { (void)data; (void)n; (void)timeoutMs; return 0; }
    virtual void sleepUs(int us) = 0;
};

class TextDisplay {
public:
    virtual ~TextDisplay() = default;
    virtual bool begin() = 0;
    bool show(const std::vector<std::string>& rows);
    int cols() const { return m_cols; }
    int rows() const { return m_rows; }

protected:
    TextDisplay(ByteLink& link, int cols, int rows) : m_link(link), m_cols(cols), m_rows(rows) {}
    virtual bool writeSpan(int col, int row, const char* text, int n) = 0;
    void resetShadow();
    ByteLink& m_link;
    int m_cols, m_rows;
    std::vector<std::string> m_shadow;
};

class Hd44780Pcf8574 : public TextDisplay {
public:
    Hd44780Pcf8574(ByteLink& link, int cols, int rows) : TextDisplay(link, cols, rows) {}
    bool begin() override;

private:
    bool writeSpan(int col, int row, const char* text, int n) override;
    void nibble(std::vector<uint8_t>& out, uint8_t value, bool data) const;
    void byte(std::vector<uint8_t>& out, uint8_t value, bool data) const;
};

uint16_t crystalfontzCrc(const uint8_t* data, size_t n);

class Crystalfontz : public TextDisplay {
public:
    explicit Crystalfontz(ByteLink& link) : TextDisplay(link, 20, 4) {}
    bool begin() override;
    static bool sizeForModel(const std::string& version, int& cols, int& rows);

private:
    bool writeSpan(int col, int row, const char* text, int n) override;
    bool command(uint8_t type, const uint8_t* data, uint8_t n, std::vector<uint8_t>* reply = nullptr);
};

class MatrixOrbital : public TextDisplay {
public:
    MatrixOrbital(ByteLink& link, int cols, int rows) : TextDisplay(link, cols, rows) {}
    bool begin() override;

private:
    bool writeSpan(int col, int row, const char* text, int n) override;
};

class MonoOled {
public:
    MonoOled(ByteLink& link, bool sh1106, int height) : m_link(link), m_sh1106(sh1106), m_height(height) {}
    bool begin();
    bool show(const Canvas& c);
    int width() const { return 128; }
    int height() const { return m_height; }

private:
    bool commands(std::initializer_list<uint8_t> cmds);
    ByteLink& m_link;
    bool m_sh1106;
    int m_height;
    std::vector<uint8_t> m_shadow;
};

}

#endif
