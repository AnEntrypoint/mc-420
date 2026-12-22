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
    virtual bool setBaud(int baud) { (void)baud; return false; }
    virtual double usPerByte() const { return 0.0; }
};

class TextDisplay {
public:
    virtual ~TextDisplay() = default;
    virtual bool begin() = 0;
    bool show(const std::vector<std::string>& rows);
    double pendingUs(const std::vector<std::string>& rows, int rowCount) const;
    double pendingUs(const std::vector<std::string>& rows) const { return pendingUs(rows, m_rows); }
    int cols() const { return m_cols; }
    int rows() const { return m_rows; }

protected:
    TextDisplay(ByteLink& link, int cols, int rows) : m_link(link), m_cols(cols), m_rows(rows) {}
    virtual bool writeSpan(int col, int row, const char* text, int n) = 0;
    virtual double spanUs(int n) const = 0;
    virtual int cheapestGapToSkip() const = 0;
    void resetShadow();
    bool nextChangedRun(const std::string& line, int row, int from, int& first, int& last) const;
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
    double spanUs(int n) const override { return (double)(kBusAddressBytes + 4 * (1 + n)) * m_link.usPerByte(); }
    int cheapestGapToSkip() const override { return 2; }
    static constexpr int kBusAddressBytes = 1;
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
    double spanUs(int n) const override { return (double)(kFramingBytes + n) * m_link.usPerByte() + m_answerUs; }
    int cheapestGapToSkip() const override { return 20; }
    static constexpr int kFramingBytes = 6;
    static constexpr double kAnswerSmoothing = 0.1;
    double m_answerUs = 1000.0;
    bool command(uint8_t type, const uint8_t* data, uint8_t n, std::vector<uint8_t>* reply = nullptr);
};

class MatrixOrbital : public TextDisplay {
public:
    static constexpr int kFactoryBaud = 19200;
    static constexpr int kFastestBaud = 115200;

    MatrixOrbital(ByteLink& link, int cols, int rows) : TextDisplay(link, cols, rows) {}
    bool begin() override;
    int raiseBaud(int wanted);

private:
    static constexpr int kCursorBytes = 4;
    bool writeSpan(int col, int row, const char* text, int n) override;
    double spanUs(int n) const override { return (double)(kCursorBytes + n) * m_link.usPerByte(); }
    int cheapestGapToSkip() const override { return kCursorBytes; }
    bool answersAt(int baud);
    int findBaud(int likely);
};

class MonoOled {
public:
    MonoOled(ByteLink& link, bool sh1106, int height) : m_link(link), m_sh1106(sh1106), m_height(height) {}
    bool begin();
    bool show(const Canvas& c);
    double pendingUs(const Canvas& c, int pageCount) const;
    double pendingUs(const Canvas& c) const { return pendingUs(c, m_height / 8); }
    int width() const { return 128; }
    int height() const { return m_height; }

private:
    bool commands(std::initializer_list<uint8_t> cmds);
    void packPage(const Canvas& c, int page, uint8_t (&columns)[128]) const;
    bool changedColumns(const uint8_t (&columns)[128], int page, int& first, int& last) const;
    ByteLink& m_link;
    bool m_sh1106;
    int m_height;
    std::vector<uint8_t> m_shadow;
};

}

#endif
