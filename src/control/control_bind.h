#ifndef ALOOP_CONTROL_BIND_H
#define ALOOP_CONTROL_BIND_H

#include <algorithm>
#include <cctype>
#include <climits>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

namespace aloop {

inline bool namesApcKey25(std::string_view text) {
    return text.find("APC Key 25") != std::string_view::npos || text.find("APCKey25") != std::string_view::npos;
}

inline std::string readSmallFile(const std::string& path) {
    std::string text;
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return text;
    char chunk[4096];
    size_t got;
    while ((got = fread(chunk, 1, sizeof chunk, f)) > 0) text.append(chunk, got);
    fclose(f);
    return text;
}

template <typename LineFn>
inline void forEachLine(std::string_view text, LineFn&& onLine) {
    size_t start = 0;
    while (start < text.size()) {
        size_t end = text.find('\n', start);
        if (end == std::string_view::npos) end = text.size();
        onLine(text.substr(start, end - start));
        start = end + 1;
    }
}

inline std::vector<std::string> readLines(const std::string& path) {
    std::vector<std::string> lines;
    forEachLine(readSmallFile(path), [&](std::string_view line) { lines.emplace_back(line); });
    return lines;
}

inline bool leadingInt(std::string_view text, int& value) {
    size_t i = 0;
    while (i < text.size() && std::isspace((unsigned char)text[i])) i++;
    const bool negative = i < text.size() && text[i] == '-';
    if (i < text.size() && (text[i] == '-' || text[i] == '+')) i++;
    if (i >= text.size() || !std::isdigit((unsigned char)text[i])) return false;
    long long magnitude = 0;
    for (; i < text.size() && std::isdigit((unsigned char)text[i]); i++) {
        magnitude = magnitude * 10 + (text[i] - '0');
        if (magnitude > (long long)INT_MAX + 1) return false;
    }
    const long long signedValue = negative ? -magnitude : magnitude;
    if (signedValue > INT_MAX) return false;
    value = (int)signedValue;
    return true;
}

inline std::vector<int> rawMidiCards(const std::string& procRoot = "/proc/asound") {
    std::vector<int> out;
    forEachLine(readSmallFile(procRoot + "/devices"), [&](std::string_view line) {
        if (line.find("raw midi") == std::string_view::npos) return;
        const size_t open = line.find('[');
        if (open == std::string_view::npos) return;
        int card = -1;
        if (leadingInt(line.substr(open + 1), card) && card >= 0) out.push_back(card);
    });
    return out;
}

inline std::vector<int> apcKey25Cards(const std::string& procRoot = "/proc/asound") {
    const std::vector<int> midi = rawMidiCards(procRoot);
    const std::string cardsText = readSmallFile(procRoot + "/cards");
    std::vector<int> out;
    int candidate = -1;
    bool candidateNamed = false;
    auto settleCandidate = [&](bool nextLineNames) {
        if (candidate < 0) return;
        if ((candidateNamed || nextLineNames) && std::find(midi.begin(), midi.end(), candidate) != midi.end()) out.push_back(candidate);
        candidate = -1;
    };
    forEachLine(cardsText, [&](std::string_view line) {
        settleCandidate(namesApcKey25(line));
        if (line.find('[') == std::string_view::npos) return;
        int index = -1;
        if (!leadingInt(line, index) || index < 0) return;
        candidate = index;
        candidateNamed = namesApcKey25(line);
    });
    settleCandidate(false);
    return out;
}

}

#endif
