#ifndef ALOOP_CONTROL_BIND_H
#define ALOOP_CONTROL_BIND_H

#include <algorithm>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace aloop {

inline bool namesApcKey25(const std::string& text) {
    return text.find("APC Key 25") != std::string::npos || text.find("APCKey25") != std::string::npos;
}

inline std::vector<std::string> readLines(const std::string& path) {
    std::vector<std::string> lines;
    std::ifstream f(path);
    std::string line;
    while (std::getline(f, line)) lines.push_back(line);
    return lines;
}

inline std::vector<int> rawMidiCards(const std::string& procRoot = "/proc/asound") {
    std::vector<int> out;
    for (const std::string& line : readLines(procRoot + "/devices")) {
        if (line.find("raw midi") == std::string::npos) continue;
        const size_t open = line.find('[');
        if (open == std::string::npos) continue;
        std::istringstream iss(line.substr(open + 1));
        int card = -1;
        if (iss >> card && card >= 0) out.push_back(card);
    }
    return out;
}

inline std::vector<int> apcKey25Cards(const std::string& procRoot = "/proc/asound") {
    const std::vector<int> midi = rawMidiCards(procRoot);
    const std::vector<std::string> cards = readLines(procRoot + "/cards");
    std::vector<int> out;
    for (size_t i = 0; i < cards.size(); i++) {
        if (cards[i].find('[') == std::string::npos) continue;
        std::istringstream iss(cards[i]);
        int index = -1;
        if (!(iss >> index) || index < 0) continue;
        const bool named = namesApcKey25(cards[i]) || (i + 1 < cards.size() && namesApcKey25(cards[i + 1]));
        if (named && std::find(midi.begin(), midi.end(), index) != midi.end()) out.push_back(index);
    }
    return out;
}

}

#endif
