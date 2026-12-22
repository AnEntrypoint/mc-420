#pragma once

#include <cctype>
#include <cstddef>
#include <istream>
#include <set>
#include <string>
#include <utility>
#include <vector>

#ifdef ALOOP_HAVE_ALSA
#include <alsa/asoundlib.h>
#include <cstdio>
#endif

namespace aloop {

inline constexpr const char* kAudioSetupsHeader =
    "name|boards|overlay|dtparams|card|hat|capture|playback|formats|rates|mixer|kconfig";
inline constexpr std::size_t kAudioSetupFieldCount = 12;
inline constexpr const char* kAudioSetupNone = "-";

inline const std::vector<std::string>& audioSetupBoardNames() {
    static const std::vector<std::string> boards = {"pi3", "pi4", "pi5", "pi-zero2", "opi-prime"};
    return boards;
}

struct MixerSetting {
    std::string control;
    std::string value;
};

struct AudioSetup {
    std::string name;
    std::vector<std::string> boards;
    std::vector<std::string> overlays;
    std::vector<std::string> dtparams;
    std::vector<std::string> cardNames;
    std::vector<std::string> hatProducts;
    int captureChannels = 0;
    int playbackChannels = 0;
    std::vector<std::string> formats;
    std::vector<int> rates;
    std::vector<MixerSetting> mixer;
    std::vector<std::string> kconfig;

    bool runsOn(const std::string& board) const {
        for (const std::string& each : boards)
            if (each == board) return true;
        return false;
    }
};

struct AudioSetupTable {
    std::vector<AudioSetup> rows;
    std::string error;

    bool ok() const { return error.empty(); }
};

inline std::vector<std::string> splitAudioSetupField(const std::string& text, char separator) {
    std::vector<std::string> parts;
    std::size_t start = 0;
    while (true) {
        const std::size_t end = text.find(separator, start);
        parts.push_back(text.substr(start, end == std::string::npos ? std::string::npos : end - start));
        if (end == std::string::npos) return parts;
        start = end + 1;
    }
}

inline bool audioSetupListOrNone(const std::string& field, char separator, std::vector<std::string>& out) {
    out.clear();
    if (field == kAudioSetupNone) return true;
    if (field.empty()) return false;
    for (const std::string& item : splitAudioSetupField(field, separator)) {
        if (item.empty() || item == kAudioSetupNone) return false;
        out.push_back(item);
    }
    return true;
}

inline bool parseAudioSetupCount(const std::string& text, int& value) {
    if (text.empty() || text.size() > 6) return false;
    value = 0;
    for (char c : text) {
        if (!std::isdigit(static_cast<unsigned char>(c))) return false;
        value = value * 10 + (c - '0');
    }
    return true;
}

inline bool parseMixerSettings(const std::string& field, std::vector<MixerSetting>& out) {
    out.clear();
    std::vector<std::string> pairs;
    if (!audioSetupListOrNone(field, ';', pairs)) return false;
    for (const std::string& pair : pairs) {
        const std::size_t equals = pair.find('=');
        if (equals == std::string::npos || equals == 0 || equals + 1 == pair.size()) return false;
        out.push_back({pair.substr(0, equals), pair.substr(equals + 1)});
    }
    return true;
}

inline std::string parseAudioSetupRow(const std::string& line, AudioSetup& row) {
    const std::vector<std::string> fields = splitAudioSetupField(line, '|');
    if (fields.size() != kAudioSetupFieldCount)
        return "has " + std::to_string(fields.size()) + " fields, wants " + std::to_string(kAudioSetupFieldCount);
    row = AudioSetup{};
    row.name = fields[0];
    if (row.name.empty() || row.name == kAudioSetupNone) return "has no name";
    if (!audioSetupListOrNone(fields[1], ',', row.boards) || row.boards.empty()) return "boards field is empty";
    for (const std::string& board : row.boards) {
        bool known = false;
        for (const std::string& each : audioSetupBoardNames()) known = known || each == board;
        if (!known) return "names unknown board " + board;
    }
    if (!audioSetupListOrNone(fields[2], ';', row.overlays)) return "overlay field is malformed";
    if (!audioSetupListOrNone(fields[3], ';', row.dtparams)) return "dtparams field is malformed";
    if (!audioSetupListOrNone(fields[4], ',', row.cardNames) || row.cardNames.empty()) return "card field is empty";
    if (!audioSetupListOrNone(fields[5], ',', row.hatProducts)) return "hat field is malformed";
    if (!parseAudioSetupCount(fields[6], row.captureChannels)) return "capture is not a channel count";
    if (!parseAudioSetupCount(fields[7], row.playbackChannels)) return "playback is not a channel count";
    if (row.captureChannels == 0 && row.playbackChannels == 0) return "has neither capture nor playback";
    if (!audioSetupListOrNone(fields[8], ',', row.formats) || row.formats.empty()) return "formats field is empty";
    std::vector<std::string> rateTexts;
    if (!audioSetupListOrNone(fields[9], ',', rateTexts) || rateTexts.empty()) return "rates field is empty";
    for (const std::string& text : rateTexts) {
        int rate = 0;
        if (!parseAudioSetupCount(text, rate) || rate == 0) return "rate " + text + " is not a sample rate";
        row.rates.push_back(rate);
    }
    if (!parseMixerSettings(fields[10], row.mixer)) return "mixer field is not 'Control Name=value' pairs";
    if (!audioSetupListOrNone(fields[11], ',', row.kconfig)) return "kconfig field is malformed";
    return {};
}

inline AudioSetupTable parseAudioSetups(std::istream& in) {
    AudioSetupTable table;
    std::string line;
    if (!std::getline(in, line) || line != kAudioSetupsHeader) {
        table.error = "line 1: header is not " + std::string(kAudioSetupsHeader);
        return table;
    }
    std::set<std::string> names;
    int lineNumber = 1;
    while (std::getline(in, line)) {
        lineNumber++;
        if (line.empty()) {
            table.error = "line " + std::to_string(lineNumber) + ": is empty";
            return table;
        }
        AudioSetup row;
        const std::string problem = parseAudioSetupRow(line, row);
        if (!problem.empty()) {
            table.error = "line " + std::to_string(lineNumber) + ": " + problem;
            return table;
        }
        if (!names.insert(row.name).second) {
            table.error = "line " + std::to_string(lineNumber) + ": name " + row.name + " is repeated";
            return table;
        }
        table.rows.push_back(std::move(row));
    }
    if (table.rows.empty()) table.error = "has no rows";
    return table;
}

inline const AudioSetup* audioSetupByName(const AudioSetupTable& table, const std::string& name) {
    for (const AudioSetup& row : table.rows)
        if (row.name == name) return &row;
    return nullptr;
}

inline std::size_t longestCardNameInLine(const std::string& line, const std::vector<std::string>& cardNames) {
    std::size_t longest = 0;
    for (const std::string& name : cardNames)
        if (name.size() > longest && line.find(name) != std::string::npos) longest = name.size();
    return longest;
}

inline const AudioSetup* audioSetupByCardLine(const AudioSetupTable& table, const std::string& cardsLine) {
    const AudioSetup* best = nullptr;
    std::size_t bestLength = 0;
    for (const AudioSetup& row : table.rows) {
        const std::size_t length = longestCardNameInLine(cardsLine, row.cardNames);
        if (length > bestLength) {
            best = &row;
            bestLength = length;
        }
    }
    return best;
}

inline std::string hatProductText(const std::string& raw) {
    std::size_t end = raw.size();
    while (end > 0 && (raw[end - 1] == '\0' || std::isspace(static_cast<unsigned char>(raw[end - 1])))) end--;
    return raw.substr(0, end);
}

inline const AudioSetup* audioSetupByHatProduct(const AudioSetupTable& table, const std::string& product) {
    const std::string wanted = hatProductText(product);
    if (wanted.empty()) return nullptr;
    for (const AudioSetup& row : table.rows)
        for (const std::string& each : row.hatProducts)
            if (each == wanted) return &row;
    return nullptr;
}

inline std::vector<const AudioSetup*> audioSetupsForBoard(const AudioSetupTable& table, const std::string& board) {
    std::vector<const AudioSetup*> rows;
    for (const AudioSetup& row : table.rows)
        if (row.runsOn(board)) rows.push_back(&row);
    return rows;
}

#ifdef ALOOP_HAVE_ALSA

inline bool mixerValueIsKnownBoolean(const std::string& value) {
    for (const std::string& part : splitAudioSetupField(value, ',')) {
        if (part.empty()) continue;
        bool digits = true;
        for (char c : part) digits = digits && std::isdigit(static_cast<unsigned char>(c));
        if (digits) continue;
        std::string lower;
        for (char c : part) lower += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (lower != "on" && lower != "off" && lower != "yes" && lower != "no" && lower != "up" && lower != "down" &&
            lower != "toggle")
            return false;
    }
    return true;
}

inline bool mixerValueNamesEnumItems(snd_ctl_t* ctl, snd_ctl_elem_info_t* info, const std::string& value) {
    const int items = static_cast<int>(snd_ctl_elem_info_get_items(info));
    std::size_t at = 0;
    while (at < value.size()) {
        if (value[at] == ',') {
            at++;
            continue;
        }
        std::size_t matched = 0;
        for (int item = 0; item < items && matched == 0; item++) {
            snd_ctl_elem_info_set_item(info, static_cast<unsigned int>(item));
            if (snd_ctl_elem_info(ctl, info) < 0) return false;
            const std::string itemName = snd_ctl_elem_info_get_item_name(info);
            const std::size_t after = at + itemName.size();
            if (value.compare(at, itemName.size(), itemName) == 0 && (after == value.size() || value[after] == ','))
                matched = itemName.size();
        }
        if (matched == 0) {
            std::size_t digitsEnd = at;
            while (digitsEnd < value.size() && std::isdigit(static_cast<unsigned char>(value[digitsEnd]))) digitsEnd++;
            if (digitsEnd == at || (digitsEnd < value.size() && value[digitsEnd] != ',')) return false;
            matched = digitsEnd - at;
        }
        at += matched;
    }
    return true;
}

inline bool applyMixerSetting(snd_ctl_t* ctl, const std::string& setupName, const MixerSetting& setting) {
    auto fail = [&](const char* what, int err) {
        std::fprintf(stderr, "[audio-setups] %s: '%s=%s' %s%s%s\n", setupName.c_str(), setting.control.c_str(),
                     setting.value.c_str(), what, err < 0 ? ": " : "", err < 0 ? snd_strerror(err) : "");
        return false;
    };
    if (setting.control.find('"') != std::string::npos) return fail("names a control with a double quote", 0);
    snd_ctl_elem_id_t* id;
    snd_ctl_elem_info_t* info;
    snd_ctl_elem_value_t* value;
    snd_ctl_elem_id_alloca(&id);
    snd_ctl_elem_info_alloca(&info);
    snd_ctl_elem_value_alloca(&value);
    snd_ctl_elem_id_set_interface(id, SND_CTL_ELEM_IFACE_MIXER);
    const std::string idText = "name=\"" + setting.control + "\"";
    if (snd_ctl_ascii_elem_id_parse(id, idText.c_str()) < 0) return fail("is not a control identifier", 0);
    snd_ctl_elem_info_set_id(info, id);
    int err = snd_ctl_elem_info(ctl, info);
    if (err < 0) return fail("names no control on this card", err);
    snd_ctl_elem_info_get_id(info, id);
    const snd_ctl_elem_type_t type = snd_ctl_elem_info_get_type(info);
    if (type == SND_CTL_ELEM_TYPE_BOOLEAN && !mixerValueIsKnownBoolean(setting.value))
        return fail("is not on, off or a number", 0);
    if (type == SND_CTL_ELEM_TYPE_ENUMERATED && !mixerValueNamesEnumItems(ctl, info, setting.value))
        return fail("names no item of this control", 0);
    snd_ctl_elem_value_set_id(value, id);
    if ((err = snd_ctl_elem_read(ctl, value)) < 0) return fail("cannot be read", err);
    if ((err = snd_ctl_ascii_value_parse(ctl, value, info, setting.value.c_str())) < 0) return fail("does not parse", err);
    if ((err = snd_ctl_elem_write(ctl, value)) < 0) return fail("cannot be written", err);
    return true;
}

inline int applyMixer(int cardIndex, const AudioSetup& setup) {
    if (setup.mixer.empty()) return 0;
    const std::string device = "hw:" + std::to_string(cardIndex);
    snd_ctl_t* ctl = nullptr;
    const int err = snd_ctl_open(&ctl, device.c_str(), 0);
    if (err < 0) {
        std::fprintf(stderr, "[audio-setups] %s: cannot open %s: %s\n", setup.name.c_str(), device.c_str(), snd_strerror(err));
        return 0;
    }
    int applied = 0;
    for (const MixerSetting& setting : setup.mixer)
        if (applyMixerSetting(ctl, setup.name, setting)) applied++;
    snd_ctl_close(ctl);
    return applied;
}

#endif

}
