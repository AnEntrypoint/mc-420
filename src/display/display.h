#ifndef ALOOP_DISPLAY_DISPLAY_H
#define ALOOP_DISPLAY_DISPLAY_H

#include <string>

namespace aloop {

class AudioThread;

struct DisplayConfig {
    bool enabled = true;
    std::string i2cBus = "/dev/i2c-1";
    int lcdCols = 16;
    int lcdRows = 2;
    bool sh1106 = false;
    int oledHeight = 64;
    std::string matrixOrbital;
    int matrixOrbitalBaud = 0;
    double screenLagMs = 0.0;
    std::string framebuffer = "/dev/fb0";
    int core = -1;
};

bool parseDisplayConfigLine(const char* line, DisplayConfig& cfg);

class Displays {
public:
    void start(const DisplayConfig& cfg, const AudioThread* audio);
    void stop();
};

}

#endif
