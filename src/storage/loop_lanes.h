#ifndef ALOOP_LOOP_LANES_H
#define ALOOP_LOOP_LANES_H

#include "performance_files.h"

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

namespace aloop {

struct StoredLane {
    static constexpr size_t kMostCells = 6144;

    int looper = 0;
    std::string name;
    float stands = 0.0f;
    float under = 1.0f;
    std::vector<float> cells;
    bool operator==(const StoredLane& o) const { return looper == o.looper && name == o.name && stands == o.stands && under == o.under && cells == o.cells; }
};

inline std::string laneNumber(float v) {
    char text[24];
    snprintf(text, sizeof text, "%.9g", (double)v);
    return text;
}

inline std::string lanesJson(const std::vector<StoredLane>& lanes) {
    std::string out = "{\n  \"moves\": [";
    for (size_t k = 0; k < lanes.size(); k++) {
        const StoredLane& lane = lanes[k];
        out += std::string(k ? ",\n" : "\n") + "    {\"looper\": " + std::to_string(lane.looper) + ", \"name\": \"" + lane.name + "\", \"stands\": " + laneNumber(lane.stands)
             + ", \"under\": " + laneNumber(lane.under) + ", \"value_and_count\": [";
        for (size_t c = 0; c < lane.cells.size();) {
            size_t end = c + 1;
            while (end < lane.cells.size() && lane.cells[end] == lane.cells[c]) end++;
            out += std::string(c ? ", " : "") + laneNumber(lane.cells[c]) + ", " + std::to_string(end - c);
            c = end;
        }
        out += "]}";
    }
    return out + (lanes.empty() ? "" : "\n  ") + "]\n}\n";
}

inline bool lanesFrom(const std::string& text, int loopers, std::vector<StoredLane>& out) {
    JsonValue file;
    if (!JsonValue::parse(text, file)) return false;
    const auto share = [](const JsonValue& v) { return (float)std::clamp(v.number(), 0.0, 1.0); };
    for (const JsonValue& entry : file["moves"].items) {
        StoredLane lane;
        const double looper = entry["looper"].number(-1.0);
        if (!(looper >= 0.0 && looper < (double)loopers)) return false;
        lane.looper = (int)looper;
        lane.name = entry["name"].str;
        lane.stands = share(entry["stands"]);
        lane.under = share(entry["under"]);
        const std::vector<JsonValue>& runs = entry["value_and_count"].items;
        for (size_t k = 0; k + 1 < runs.size(); k += 2) {
            const double count = runs[k + 1].number();
            if (!(count >= 1.0 && count <= (double)(StoredLane::kMostCells - lane.cells.size()))) return false;
            lane.cells.insert(lane.cells.end(), (size_t)count, share(runs[k]));
        }
        out.push_back(std::move(lane));
    }
    return true;
}

}

#endif
