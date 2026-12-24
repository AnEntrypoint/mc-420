#pragma once

#include "http.h"
#include "store.h"

#include <dirent.h>
#include <sys/stat.h>
#include <sys/statvfs.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace portal {

inline std::string jsonOf(const aloop::JsonValue& v) {
    using Kind = aloop::JsonValue::Kind;
    switch (v.kind) {
        case Kind::Null: return "null";
        case Kind::Bool: return v.truth ? "true" : "false";
        case Kind::Number: return aloop::jsonNumber(v.num);
        case Kind::String: return jsonText(v.str);
        case Kind::Array: {
            std::string out = "[";
            for (const aloop::JsonValue& item : v.items) out += (out.size() > 1 ? "," : "") + jsonOf(item);
            return out + "]";
        }
        case Kind::Object: {
            std::string out = "{";
            for (const auto& [key, item] : v.fields) out += (out.size() > 1 ? "," : "") + jsonText(key) + ":" + jsonOf(item);
            return out + "}";
        }
    }
    return "null";
}

inline aloop::JsonValue jsonString(const std::string& s) {
    aloop::JsonValue v;
    v.kind = aloop::JsonValue::Kind::String;
    v.str = s;
    return v;
}

inline aloop::JsonValue jsonNumberValue(double n) {
    aloop::JsonValue v;
    v.kind = aloop::JsonValue::Kind::Number;
    v.num = n;
    return v;
}

inline aloop::JsonValue jsonTrue() {
    aloop::JsonValue v;
    v.kind = aloop::JsonValue::Kind::Bool;
    v.truth = true;
    return v;
}

inline std::vector<std::string> entriesOf(const std::string& dir) {
    std::vector<std::string> names;
    DIR* d = opendir(dir.c_str());
    if (!d) return names;
    while (const dirent* e = readdir(d)) if (e->d_name[0] != '.') names.push_back(e->d_name);
    closedir(d);
    std::sort(names.begin(), names.end());
    return names;
}

struct TreeFile { std::string path, name; off_t size = 0; time_t changed = 0; };

inline void filesUnder(const std::string& root, const std::string& prefix, std::vector<TreeFile>& out) {
    for (const std::string& name : entriesOf(root)) {
        struct stat st{};
        const std::string path = root + "/" + name;
        if (lstat(path.c_str(), &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) filesUnder(path, prefix + name + "/", out);
        else if (S_ISREG(st.st_mode)) out.push_back({ path, prefix + name, st.st_size, st.st_mtime });
    }
}

inline std::string tarHeader(const TreeFile& f) {
    std::string h(512, '\0');
    auto put = [&h](size_t at, const std::string& s) { h.replace(at, s.size(), s); };
    auto octal = [](uint64_t v, int width) { char t[24]; snprintf(t, sizeof t, "%0*llo", width, (unsigned long long)v); return std::string(t); };
    std::string name = f.name, prefix;
    if (name.size() > 99) {
        const size_t cut = name.find('/', name.size() - 100);
        if (cut != std::string::npos && cut <= 154) { prefix = name.substr(0, cut); name = name.substr(cut + 1); }
        else name = name.substr(name.size() - 99);
    }
    put(0, name); put(100, "0000644"); put(108, "0000000"); put(116, "0000000");
    put(124, octal((uint64_t)f.size, 11)); put(136, octal((uint64_t)f.changed, 11));
    put(148, "        "); put(156, "0"); put(257, std::string("ustar\0" "00", 8)); put(345, prefix);
    unsigned sum = 0;
    for (unsigned char c : h) sum += c;
    put(148, octal(sum, 6) + std::string("\0 ", 2));
    return h;
}

inline size_t tarPadding(off_t size) { return (size_t)((512 - size % 512) % 512); }

inline void replyTar(Connection& c, const std::string& folder, const std::string& fileName) {
    std::vector<TreeFile> files;
    const std::string base = folder.substr(folder.rfind('/') + 1) + "/";
    filesUnder(folder, base, files);
    std::vector<int> open_;
    size_t total = 1024;
    std::vector<TreeFile> kept;
    for (const TreeFile& f : files) {
        if (aloop::legacyClapText(f.name)) continue;
        const int fd = open(f.path.c_str(), O_RDONLY | O_CLOEXEC);
        if (fd < 0) continue;
        kept.push_back(f);
        open_.push_back(fd);
        total += 512 + (size_t)f.size + tarPadding(f.size);
    }
    c.send(headOf(200, "application/x-tar", total, "Content-Disposition: attachment; filename=\"" + fileName + ".tar\"\r\nCache-Control: no-store\r\n"));
    for (size_t i = 0; i < kept.size(); i++) {
        c.send(tarHeader(kept[i]));
        c.sendFile(open_[i], 0, (size_t)kept[i].size);
        c.send(std::string(tarPadding(kept[i].size), '\0'));
    }
    c.send(std::string(1024, '\0'));
}

class Drive {
public:
    explicit Drive(const Places& places) : places_(places) {}

    bool mounted() const {
        return places_.driveMounted();
    }

    std::string root() const { return places_.drive + "/aloop-performances"; }

    std::string list() const {
        std::string out = std::string("{\"mounted\":") + (mounted() ? "true" : "false");
        struct statvfs fs{};
        if (statvfs(places_.drive.c_str(), &fs) == 0)
            out += ",\"free\":" + std::to_string((uint64_t)fs.f_bavail * fs.f_frsize) + ",\"size\":" + std::to_string((uint64_t)fs.f_blocks * fs.f_frsize);
        out += ",\"performances\":[";
        bool first = true;
        for (const std::string& name : entriesOf(root())) {
            std::string text;
            aloop::JsonValue m;
            if (!aloop::readTextFile(root() + "/" + name + "/performance.json", text) || !aloop::JsonValue::parse(text, m)) continue;
            std::vector<TreeFile> files;
            filesUnder(root() + "/" + name, "", files);
            uint64_t bytes = 0;
            time_t changed = 0;
            for (const TreeFile& f : files) { bytes += (uint64_t)f.size; changed = std::max(changed, f.changed); }
            out += (first ? "" : ",") + std::string("{\"name\":") + jsonText(name) + ",\"title\":" + jsonText(m["title"].str) + ",\"button\":" + std::to_string((int)m["button"].number(-1))
                 + ",\"order\":" + std::to_string((long)m["order"].number()) + ",\"bpm\":" + aloop::jsonNumber(m["tempo_bpm"].number()) + ",\"beats\":" + aloop::jsonNumber(m["beats"].number())
                 + ",\"loops\":" + std::to_string(m["loops"].items.size()) + ",\"bytes\":" + std::to_string(bytes) + ",\"changed\":" + std::to_string((long long)changed) + "}";
            first = false;
        }
        out += "],\"recordings\":[";
        first = true;
        std::vector<TreeFile> recordings;
        filesUnder(places_.drive + "/aloop-rec", "", recordings);
        for (const TreeFile& f : recordings) {
            out += (first ? "" : ",") + std::string("{\"name\":") + jsonText(f.name) + ",\"bytes\":" + std::to_string((long long)f.size) + ",\"changed\":" + std::to_string((long long)f.changed) + "}";
            first = false;
        }
        return out + "]}";
    }

    bool retitle(const std::string& name, const std::string& title, std::string& before) const {
        if (!aloop::plainFileName(name)) return false;
        const std::string path = root() + "/" + name + "/performance.json";
        std::string text;
        aloop::JsonValue m;
        if (!aloop::readTextFile(path, text) || !aloop::JsonValue::parse(text, m)) return false;
        before = m["title"].str;
        m.fields["title"] = jsonString(title);
        return writeFileWhole(path, jsonOf(m) + "\n", 0644, true);
    }

    std::string bin() const { return root() + "/.portal-bin"; }

    bool discard(const std::string& name) const {
        if (!aloop::plainFileName(name)) return false;
        mkdir(bin().c_str(), 0755);
        aloop::removeTree(bin() + "/" + name);
        return rename((root() + "/" + name).c_str(), (bin() + "/" + name).c_str()) == 0 && aloop::syncFolder(root());
    }
    bool bringBack(const std::string& name) const {
        struct stat st{};
        if (stat((root() + "/" + name).c_str(), &st) == 0) return false;
        return rename((bin() + "/" + name).c_str(), (root() + "/" + name).c_str()) == 0 && aloop::syncFolder(root());
    }
    bool emptyBin() const { return aloop::removeTree(bin()); }

    std::string downloadPath(const std::string& kind, const std::string& name) const {
        if (kind == "performance") return aloop::plainFileName(name) ? root() + "/" + name : "";
        if (kind == "kit") {
            dropLegacyClaps();
            return isKit(name) && !places_.kitsDir().empty() ? places_.kitsDir() + "/" + name : "";
        }
        if (kind == "recording") return !name.empty() && name[0] != '.' && name[0] != '/' && name.find("..") == std::string::npos ? places_.drive + "/aloop-rec/" + name : "";
        return "";
    }

    void dropLegacyClaps() const {
        const std::string dir = places_.kitsDir();
        if (dir.empty()) return;
        struct Pending { std::string kit, path; aloop::JsonValue json; };
        std::vector<Pending> pending;
        for (const char* kit : kKitNames) {
            for (const char* name : { "kit.json", "kit.json.factory" }) {
                const std::string path = dir + "/" + kit + "/" + name;
                std::string text;
                aloop::JsonValue k;
                if (!aloop::readTextFile(path, text) || !aloop::JsonValue::parse(text, k) || !aloop::legacyClapSlot(k)) continue;
                pending.push_back(Pending{ kit, path, k });
            }
        }
        if (pending.empty()) return;
        WritableMedia card(onMedia(dir) ? places_.mediaDir() : "");
        if (!card.ready()) return;
        for (Pending& p : pending)
            if (stripLegacyClap(p.json, dir, p.kit)) writeFileWhole(p.path, jsonOf(p.json) + "\n", 0644, true);
    }

    std::string kits() const {
        const std::string dir = places_.kitsDir();
        std::string out = "[";
        for (const char* kit : kKitNames) {
            aloop::JsonValue k;
            if (!readKit(dir, kit, k)) continue;
            out += (out.size() > 1 ? "," : "") + std::string("{\"kit\":") + jsonText(kit) + ",\"title\":" + jsonText(k["title"].str) + ",\"changed\":" + (k["portal_changed"].boolean() ? "true" : "false") + ",\"slots\":[";
            for (int slot = 0; slot < kSlots; slot++) {
                const aloop::JsonValue& entry = k["slots"][std::to_string(slot).c_str()];
                const bool hidden = aloop::legacyClapEntry(entry);
                out += (slot ? "," : "") + std::string("{\"file\":") + jsonText(hidden ? std::string() : entry["file"].str) + ",\"name\":" + jsonText(hidden ? std::string() : entry["name"].str) + ",\"gain\":" + aloop::jsonNumber(entry["gain"].number(1)) + "}";
            }
            out += "]}";
        }
        return out + "]";
    }

    static bool isKit(const std::string& kit) {
        for (const char* k : kKitNames) if (kit == k) return true;
        return false;
    }

    bool putSample(const std::string& kit, int slot, const std::string& from, const std::string& name, std::string& before) const {
        if (slot < 0 || slot >= kSlots || !isKit(kit) || aloop::legacyClapText(name)) return false;
        dropLegacyClaps();
        const std::string dir = places_.kitsDir();
        aloop::JsonValue k;
        WritableMedia card(onMedia(dir) ? places_.mediaDir() : "");
        if (!readKit(dir, kit, k) || !aloop::readTextFile(dir + "/" + kit + "/kit.json", before)) return false;
        aloop::JsonValue beforeKit;
        if (aloop::JsonValue::parse(before, beforeKit) && stripLegacyClap(beforeKit, dir, kit)) before = jsonOf(beforeKit) + "\n";
        if (!keepFactory(dir, kit, before)) return false;
        stripLegacyClap(k, dir, kit);
        const std::string file = "user-" + std::to_string(slot) + "-" + randomHex(4) + ".wav";
        if (runTool({ "cp", from, dir + "/" + kit + "/" + file }) != 0) return false;
        aloop::JsonValue entry;
        entry.kind = aloop::JsonValue::Kind::Object;
        entry.fields["file"] = jsonString(file);
        entry.fields["name"] = jsonString(name);
        entry.fields["gain"] = jsonNumberValue(k["slots"][std::to_string(slot).c_str()]["gain"].number(1));
        k.fields["slots"].kind = aloop::JsonValue::Kind::Object;
        k.fields["slots"].fields[std::to_string(slot)] = entry;
        k.fields["portal_changed"] = jsonTrue();
        return writeFileWhole(dir + "/" + kit + "/kit.json", jsonOf(k) + "\n", 0644, true);
    }

    bool resetKit(const std::string& kit, std::string& before) const {
        if (!isKit(kit)) return false;
        dropLegacyClaps();
        const std::string dir = places_.kitsDir();
        std::string factory;
        if (!aloop::readTextFile(dir + "/" + kit + "/kit.json.factory", factory) || !aloop::readTextFile(dir + "/" + kit + "/kit.json", before)) return false;
        aloop::JsonValue f;
        if (aloop::JsonValue::parse(factory, f) && stripLegacyClap(f, dir, kit)) factory = jsonOf(f) + "\n";
        return putKitText(kit, factory);
    }

    bool retitleKit(const std::string& kit, const std::string& title, std::string& before) const {
        if (!isKit(kit)) return false;
        dropLegacyClaps();
        const std::string dir = places_.kitsDir();
        aloop::JsonValue k;
        if (!readKit(dir, kit, k) || !aloop::readTextFile(dir + "/" + kit + "/kit.json", before)) return false;
        {
            WritableMedia card(onMedia(dir) ? places_.mediaDir() : "");
            if (!keepFactory(dir, kit, before)) return false;
        }
        k.fields["title"] = jsonString(title);
        k.fields["portal_changed"] = jsonTrue();
        return putKitText(kit, jsonOf(k) + "\n");
    }

    bool putKitText(const std::string& kit, const std::string& text) const {
        const std::string dir = places_.kitsDir();
        if (!isKit(kit) || dir.empty()) return false;
        WritableMedia card(onMedia(dir) ? places_.mediaDir() : "");
        return writeFileWhole(dir + "/" + kit + "/kit.json", text, 0644, true);
    }

private:
    static constexpr int kSlots = 25;
    static constexpr const char* kKitNames[] = { "edm", "psytrance", "lofi", "boombap", "percussive" };

    bool onMedia(const std::string& dir) const { return dir.rfind(places_.run, 0) != 0; }

    static bool stripLegacyClap(aloop::JsonValue& k, const std::string& dir, const std::string& kit) {
        const auto slots = k.fields.find("slots");
        if (slots == k.fields.end() || !slots->second.isObject()) return false;
        const auto slot = slots->second.fields.find(std::to_string(aloop::kLegacyClapDrum));
        if (slot == slots->second.fields.end() || !aloop::legacyClapEntry(slot->second)) return false;
        const std::string file = slot->second["file"].str;
        slots->second.fields.erase(slot);
        if (aloop::plainFileName(file)) unlink((dir + "/" + kit + "/" + file).c_str());
        return true;
    }

    static bool keepFactory(const std::string& dir, const std::string& kit, const std::string& text) {
        const std::string path = dir + "/" + kit + "/kit.json.factory";
        return access(path.c_str(), F_OK) == 0 || writeFileWhole(path, text, 0644, true);
    }

    static bool readKit(const std::string& dir, const std::string& kit, aloop::JsonValue& k) {
        std::string text;
        return !dir.empty() && aloop::readTextFile(dir + "/" + kit + "/kit.json", text) && aloop::JsonValue::parse(text, k);
    }

    Places places_;
};

}
