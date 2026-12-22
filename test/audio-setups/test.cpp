#include <cctype>
#include <cstdio>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "../../src/dsp/audio_setups.h"

using namespace aloop;

static int failures = 0;

static void expect(bool ok, const std::string& what) {
    if (!ok) {
        failures++;
        std::fprintf(stderr, "FAIL %s\n", what.c_str());
    }
}

static std::vector<std::string> readLines(const std::string& path) {
    std::ifstream in(path);
    std::vector<std::string> lines;
    std::string line;
    while (std::getline(in, line)) lines.push_back(line);
    return lines;
}

static bool allDigits(const std::string& text) {
    if (text.empty()) return false;
    for (char c : text)
        if (!std::isdigit(static_cast<unsigned char>(c))) return false;
    return true;
}

static bool kconfigSymbol(const std::string& text) {
    if (text.empty() || text.rfind("CONFIG_", 0) == 0) return false;
    for (char c : text)
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_') return false;
    return true;
}

static bool overlayName(const std::string& text) {
    if (text.empty()) return false;
    for (char c : text)
        if (!std::islower(static_cast<unsigned char>(c)) && !std::isdigit(static_cast<unsigned char>(c)) && c != '-' &&
            c != ',' && c != '=' && c != '_')
            return false;
    return true;
}

static const std::set<std::string>& alsaFormatNames() {
    static const std::set<std::string> names = {"S16_LE", "S24_LE", "S24_3LE", "S20_3LE", "S32_LE", "FLOAT_LE",
                                                "IEC958_SUBFRAME_LE"};
    return names;
}

static void rawTableIsWellFormed(const std::vector<std::string>& lines) {
    expect(!lines.empty() && lines[0] == kAudioSetupsHeader, "header is exactly " + std::string(kAudioSetupsHeader));
    std::set<std::string> names;
    std::set<std::string> boards(audioSetupBoardNames().begin(), audioSetupBoardNames().end());
    for (std::size_t i = 1; i < lines.size(); i++) {
        const std::string where = "line " + std::to_string(i + 1) + " ";
        const std::string& line = lines[i];
        expect(!line.empty() && line[0] != '#', where + "is a row, not a comment or a blank");
        const std::vector<std::string> f = splitAudioSetupField(line, '|');
        expect(f.size() == 12, where + "has 12 fields");
        if (f.size() != 12) continue;
        const std::string row = where + f[0] + " ";
        expect(names.insert(f[0]).second, row + "name is unique");
        for (const std::string& board : splitAudioSetupField(f[1], ','))
            expect(boards.count(board) == 1, row + "board " + board + " is one of pi3,pi4,pi5,pi-zero2,opi-prime");
        if (f[2] != "-")
            for (const std::string& overlay : splitAudioSetupField(f[2], ';'))
                expect(overlayName(overlay), row + "overlay " + overlay + " is a dtoverlay name");
        expect(allDigits(f[6]), row + "capture is a number");
        expect(allDigits(f[7]), row + "playback is a number");
        for (const std::string& format : splitAudioSetupField(f[8], ','))
            expect(alsaFormatNames().count(format) == 1, row + "format " + format + " is an ALSA format name");
        const std::vector<std::string> rates = splitAudioSetupField(f[9], ',');
        expect(!rates.empty() && rates[0] == "48000", row + "rates start with 48000");
        for (const std::string& rate : rates) expect(allDigits(rate), row + "rate " + rate + " is a number");
        if (f[10] != "-")
            for (const std::string& pair : splitAudioSetupField(f[10], ';')) {
                const std::size_t equals = pair.find('=');
                expect(equals != std::string::npos && equals > 0 && equals + 1 < pair.size(),
                       row + "mixer pair '" + pair + "' is Control Name=value");
            }
        for (const std::string& symbol : splitAudioSetupField(f[11], ','))
            expect(kconfigSymbol(symbol), row + "kconfig " + symbol + " is a symbol without CONFIG_");
    }
}

static void parsedTableAgrees(const AudioSetupTable& table, std::size_t rowLines) {
    expect(table.ok(), "table parses: " + table.error);
    expect(table.rows.size() == rowLines, "every row line becomes a row");
    for (const AudioSetup& row : table.rows) {
        expect(!row.rates.empty() && row.rates.front() == 48000, row.name + " prefers 48000");
        expect(row.captureChannels > 0 || row.playbackChannels > 0, row.name + " records or plays");
        for (const MixerSetting& setting : row.mixer)
            expect(setting.control.find('=') == std::string::npos && !setting.value.empty(),
                   row.name + " mixer '" + setting.control + "' splits at the first =");
    }
}

struct CardsLine {
    const char* line;
    const char* row;
};

static const CardsLine observedCardsLines[] = {
    {" 1 [sndrpihifiberry]: RPi-simple - snd_rpi_hifiberry_dac", "pcm5102"},
    {" 0 [sndrpihifiberry]: HifiberryDacp - snd_rpi_hifiberry_dacplus", "hifiberry-dacplus"},
    {" 2 [USB            ]: USB-Audio - Scarlett 18i8 USB", "usb"},
    {" 0 [Headphones     ]: bcm2835_headpho - bcm2835 Headphones", "onboard-jack"},
    {"card 0: Zero [RPi Codec Zero], device 0: Raspberry Pi Codec Zero HiFi da7213-hifi-0", "codec-zero"},
    {"card 1: IQaudIOCODEC [IQaudIOCODEC], device 0: IQaudIO CODEC HiFi v1.2 da7213-hifi-0", "codec-zero"},
};

static const CardsLine derivedCardsLines[] = {
    {" 0 [Zero           ]: RPi_Codec_Zero - RPi Codec Zero", "codec-zero"},
    {" 0 [IQaudIOCODEC   ]: IQaudIOCODEC - IQaudIOCODEC", "codec-zero"},
    {" 1 [USB            ]: USB-Audio - Scarlett 2i2 USB", "usb"},
    {" 0 [sndrpihifiberry]: HifiberryDacpAdc - snd_rpi_hifiberry_dacplusadc", "hifiberry-dacplusadc"},
    {" 0 [sndrpihifiberry]: HifiberryDacpAdcPro - snd_rpi_hifiberry_dacplusadcpro", "hifiberry-dacplusadcpro"},
    {" 0 [sndrpihifiberry]: RPi-WM8804 - snd_rpi_hifiberry_digi", "hifiberry-digi"},
    {" 0 [DAC            ]: RPi_DAC_ - RPi DAC+", "rpi-dacplus"},
    {" 0 [IQaudIODAC     ]: IQaudIODAC - IQaudIODAC", "rpi-dacplus"},
    {" 0 [Pro            ]: RPi_DAC_Pro - RPi DAC Pro", "rpi-dacpro"},
    {" 0 [DigiAMP        ]: RPi_DigiAMP_ - RPi DigiAMP+", "rpi-digiampplus"},
    {" 0 [MAX98357A      ]: simple-card - MAX98357A", "max98357a"},
    {" 0 [wm8960soundcard]: simple-card - wm8960-soundcard", "wm8960"},
    {" 0 [Audio          ]: Fe-Pi_Audio - Fe-Pi Audio", "fe-pi"},
    {" 0 [audioinjectorpi]: audioinjector-p - audioinjector-pi-soundcard", "audioinjector-stereo"},
    {" 0 [audioinjectoroc]: audioinjector-o - audioinjector-octo-soundcard", "audioinjector-octo"},
    {" 0 [pisound        ]: pisound - pisound", "pisound"},
    {" 0 [adau7002       ]: simple-card - adau7002", "i2s-mic"},
    {" 0 [vc4hdmi        ]: vc4-hdmi - vc4-hdmi", "hdmi"},
    {" 1 [vc4hdmi0       ]: vc4-hdmi - vc4-hdmi-0", "hdmi"},
    {" 2 [vc4hdmi1       ]: vc4-hdmi - vc4-hdmi-1", "hdmi"},
    {" 0 [Codec          ]: H3_Audio_Codec - H3 Audio Codec", "opi-codec"},
};

static const char* const unmatchedCardsLines[] = {
    " 2 [UAC2Gadget     ]: UAC2_Gadget - UAC2_Gadget",
    " 2 [Loopback       ]: Loopback - Loopback",
    "",
};

static void cardsLinesFindTheirRows(const AudioSetupTable& table) {
    auto check = [&](const CardsLine& sample) {
        const AudioSetup* row = audioSetupByCardLine(table, sample.line);
        expect(row && row->name == sample.row,
               std::string("'") + sample.line + "' finds " + sample.row + ", got " + (row ? row->name : "nothing"));
    };
    for (const CardsLine& sample : observedCardsLines) check(sample);
    for (const CardsLine& sample : derivedCardsLines) check(sample);
    for (const char* line : unmatchedCardsLines)
        expect(audioSetupByCardLine(table, line) == nullptr, std::string("'") + line + "' finds no row");
    for (const AudioSetup& row : table.rows)
        for (const std::string& name : row.cardNames) {
            const AudioSetup* found = audioSetupByCardLine(table, " 0 [x              ]: x - " + name);
            bool sameCard = false;
            if (found)
                for (const std::string& each : found->cardNames) sameCard = sameCard || each == name;
            expect(sameCard, row.name + " card name '" + name + "' resolves to a row with that card name");
        }
}

static void hatProductsFindTheirRows(const AudioSetupTable& table) {
    const std::pair<std::string, const char*> products[] = {
        {std::string("Amp4\0", 5), "hifiberry-amp"},
        {"DAC+ ADC Pro", "hifiberry-dacplusadcpro"},
        {"DAC2 ADC Pro\n", "hifiberry-dacplusadcpro"},
        {"DAC+ ADC", "hifiberry-dacplusadc"},
        {"Pi-DAC PRO", "rpi-dacpro"},
    };
    for (const auto& [product, name] : products) {
        const AudioSetup* row = audioSetupByHatProduct(table, product);
        expect(row && row->name == name, "HAT '" + hatProductText(product) + "' finds " + name);
    }
    expect(audioSetupByHatProduct(table, "DAC+") == nullptr, "a HAT product matches whole, not as a prefix");
    for (const AudioSetup& owner : table.rows)
        for (const std::string& product : owner.hatProducts) {
            const AudioSetup* firstContained = nullptr;
            for (const AudioSetup& row : table.rows) {
                for (const std::string& name : row.hatProducts)
                    if (!firstContained && product.find(name) != std::string::npos) firstContained = &row;
                if (firstContained) break;
            }
            expect(firstContained == &owner, "HAT '" + product + "' finds " + owner.name +
                                                 " also when the first row naming a part of it wins, as image/audio-setup.sh reads it");
        }
    expect(audioSetupByHatProduct(table, std::string("\0", 1)) == nullptr, "an empty HAT product finds no row");
}

static void boardsListTheirRows(const AudioSetupTable& table) {
    auto names = [&](const std::string& board) {
        std::set<std::string> out;
        for (const AudioSetup* row : audioSetupsForBoard(table, board)) out.insert(row->name);
        return out;
    };
    const std::string usbIsPeripheralOnly = "pi-zero2";
    for (const std::string& board : audioSetupBoardNames())
        if (board != usbIsPeripheralOnly) expect(names(board).count("usb") == 1, board + " lists usb");
    expect(names(usbIsPeripheralOnly).count("usb") == 0, "pi-zero2 does not list usb: its only USB port is the UAC2 gadget");
    expect(names(usbIsPeripheralOnly).count("codec-zero") == 1, "pi-zero2 lists the Codec Zero");
    expect(names("opi-prime") == std::set<std::string>{"usb", "opi-codec"}, "opi-prime lists usb and opi-codec only");
    expect(names("pi4").count("onboard-jack") == 1, "pi4 lists the onboard jack");
    expect(names("pi5").count("onboard-jack") == 0, "pi5 has no onboard jack");
    expect(names("pi-zero2").count("onboard-jack") == 0, "pi-zero2 has no onboard jack");
    expect(names("pi5").count("opi-codec") == 0, "pi5 does not list the Orange Pi codec");
    expect(audioSetupsForBoard(table, "pi9").empty(), "an unknown board lists nothing");
    expect(audioSetupByName(table, "codec-zero") != nullptr, "finds codec-zero by name");
    expect(audioSetupByName(table, "nothing") == nullptr, "an unknown name finds nothing");
}

static std::string parseError(const std::string& text) {
    std::istringstream in(text);
    return parseAudioSetups(in).error;
}

static void badTablesAreRefused() {
    const std::string header = std::string(kAudioSetupsHeader) + "\n";
    const std::string good = "x|pi4|-|-|card|-|2|2|S16_LE|48000|-|-\n";
    expect(parseError(header + good).empty(), "a minimal row parses");
    expect(!parseError("").empty(), "an empty table is refused");
    expect(!parseError(header).empty(), "a table without rows is refused");
    expect(!parseError("name|boards\n" + good).empty(), "a wrong header is refused");
    expect(!parseError(header + "x|pi4|-|-|card|-|2|2|S16_LE|48000|-\n").empty(), "11 fields are refused");
    expect(!parseError(header + "x|pi4|-|-|card|-|2|2|S16_LE|48000|-|-|extra\n").empty(), "13 fields are refused");
    expect(!parseError(header + good + good).empty(), "a repeated name is refused");
    expect(!parseError(header + "x|pi6|-|-|card|-|2|2|S16_LE|48000|-|-\n").empty(), "an unknown board is refused");
    expect(!parseError(header + "x|pi4|-|-|card|-|two|2|S16_LE|48000|-|-\n").empty(), "a word for capture is refused");
    expect(!parseError(header + "x|pi4|-|-|card|-|0|0|S16_LE|48000|-|-\n").empty(), "no channels at all is refused");
    expect(!parseError(header + "x|pi4|-|-|card|-|2|2|S16_LE|48k|-|-\n").empty(), "a rate that is not a number is refused");
    expect(!parseError(header + "x|pi4|-|-|card|-|2|2|S16_LE|48000|Volume|-\n").empty(), "a mixer pair without = is refused");
    expect(!parseError(header + "x|pi4|-|-|card|-|2|2|S16_LE|48000|=1|-\n").empty(), "a mixer pair without a name is refused");
    expect(!parseError(header + "x|pi4|-|-|card|-|2|2|S16_LE|48000|A=1;;B=2|-\n").empty(), "an empty mixer pair is refused");
    expect(!parseError(header + "x|pi4|-|-|-|-|2|2|S16_LE|48000|-|-\n").empty(), "a row without a card is refused");
    expect(!parseError(header + good + "\n").empty(), "a blank line is refused");
    std::istringstream in(header + "x|pi4,pi5|a;b,slave|i2s=on|one,two|-|2|0|S32_LE|48000,44100|Mode=x=y;Gain=3|A,B\n");
    const AudioSetupTable table = parseAudioSetups(in);
    expect(table.ok(), "a full row parses: " + table.error);
    if (!table.ok()) return;
    const AudioSetup& row = table.rows[0];
    expect(row.overlays == std::vector<std::string>{"a", "b,slave"}, "overlays split on ; and keep their parameters");
    expect(row.dtparams == std::vector<std::string>{"i2s=on"}, "dtparams split on ;");
    expect(row.cardNames == std::vector<std::string>{"one", "two"}, "card names split on ,");
    expect(row.mixer.size() == 2 && row.mixer[0].control == "Mode" && row.mixer[0].value == "x=y",
           "a mixer pair splits at its first =");
    expect(row.rates == std::vector<int>{48000, 44100}, "rates are numbers in order");
    expect(row.captureChannels == 2 && row.playbackChannels == 0, "channel counts are numbers");
}

static void mixerWriterReportsAMissingCard(const AudioSetupTable& table) {
#ifdef ALOOP_HAVE_ALSA
    const AudioSetup* row = audioSetupByName(table, "codec-zero");
    expect(row && applyMixer(31, *row) == 0, "applyMixer on a card that is not there sets nothing");
    const AudioSetup* withoutMixer = audioSetupByName(table, "usb");
    expect(withoutMixer && applyMixer(0, *withoutMixer) == 0, "a row without mixer settings sets nothing");
#else
    (void)table;
#endif
}

int main(int argc, char** argv) {
    const std::string path = argc > 1 ? argv[1] : "config/audio-setups.conf";
    const std::vector<std::string> lines = readLines(path);
    expect(lines.size() > 1, path + " has rows");
    rawTableIsWellFormed(lines);
    std::ifstream in(path);
    const AudioSetupTable table = parseAudioSetups(in);
    parsedTableAgrees(table, lines.empty() ? 0 : lines.size() - 1);
    if (table.ok()) {
        cardsLinesFindTheirRows(table);
        hatProductsFindTheirRows(table);
        boardsListTheirRows(table);
        mixerWriterReportsAMissingCard(table);
    }
    badTablesAreRefused();
    if (failures) {
        std::fprintf(stderr, "%d audio-setups checks failed\n", failures);
        return 1;
    }
    std::printf("audio-setups: %zu rows, all checks passed\n", table.rows.size());
    return 0;
}
