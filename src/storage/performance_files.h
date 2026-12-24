#ifndef ALOOP_PERFORMANCE_FILES_H
#define ALOOP_PERFORMANCE_FILES_H

#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace aloop {

class JsonValue {
public:
    enum class Kind : uint8_t { Null, Bool, Number, String, Array, Object };

    Kind kind = Kind::Null;
    bool truth = false;
    double num = 0.0;
    std::string str;
    std::vector<JsonValue> items;
    std::map<std::string, JsonValue> fields;

    const JsonValue& operator[](const char* key) const {
        const auto it = fields.find(key);
        return it == fields.end() ? null() : it->second;
    }
    double number(double fallback = 0.0) const { return kind == Kind::Number ? num : fallback; }
    bool boolean(bool fallback = false) const { return kind == Kind::Bool ? truth : fallback; }
    bool isObject() const { return kind == Kind::Object; }

    static bool parse(const std::string& text, JsonValue& out) {
        Reader r{ text.c_str(), text.c_str() + text.size() };
        JsonValue v;
        if (!r.value(v, 0)) return false;
        r.space();
        if (r.at != r.end) return false;
        out = std::move(v);
        return true;
    }

private:
    static const JsonValue& null() {
        static const JsonValue v;
        return v;
    }

    struct Reader {
        const char* at;
        const char* end;
        static constexpr int kMaxDepth = 16;

        void space() { while (at < end && (*at == ' ' || *at == '\n' || *at == '\r' || *at == '\t')) at++; }
        bool take(char c) {
            space();
            if (at >= end || *at != c) return false;
            at++;
            return true;
        }
        bool word(const char* w) {
            const size_t n = std::strlen(w);
            if ((size_t)(end - at) < n || std::memcmp(at, w, n) != 0) return false;
            at += n;
            return true;
        }
        bool hex4(unsigned& code) {
            if (end - at < 4) return false;
            code = 0;
            for (int i = 0; i < 4; i++) {
                const char c = *at++;
                const int digit = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
                if (digit < 0) return false;
                code = code * 16 + (unsigned)digit;
            }
            return true;
        }
        static void utf8(unsigned code, std::string& out) {
            if (code < 0x80) { out += (char)code; return; }
            if (code < 0x800) { out += (char)(0xC0 | code >> 6); out += (char)(0x80 | (code & 0x3F)); return; }
            out += (char)(0xE0 | code >> 12);
            out += (char)(0x80 | (code >> 6 & 0x3F));
            out += (char)(0x80 | (code & 0x3F));
        }
        bool text(std::string& out) {
            if (!take('"')) return false;
            while (at < end && *at != '"') {
                if (*at != '\\') { out += *at++; continue; }
                if (++at >= end) return false;
                const char c = *at++;
                unsigned code = 0;
                switch (c) {
                    case 'n': out += '\n'; break;
                    case 't': out += '\t'; break;
                    case 'r': out += '\r'; break;
                    case 'b': out += '\b'; break;
                    case 'f': out += '\f'; break;
                    case 'u': if (!hex4(code)) return false; utf8(code, out); break;
                    default: out += c;
                }
            }
            if (at >= end) return false;
            at++;
            return true;
        }
        bool value(JsonValue& v, int depth) {
            space();
            if (at >= end || depth > kMaxDepth) return false;
            if (*at == '{') {
                at++;
                v.kind = Kind::Object;
                if (take('}')) return true;
                do {
                    std::string key;
                    if (!text(key) || !take(':') || !value(v.fields[key], depth + 1)) return false;
                } while (take(','));
                return take('}');
            }
            if (*at == '[') {
                at++;
                v.kind = Kind::Array;
                if (take(']')) return true;
                do {
                    v.items.emplace_back();
                    if (!value(v.items.back(), depth + 1)) return false;
                } while (take(','));
                return take(']');
            }
            if (*at == '"') { v.kind = Kind::String; return text(v.str); }
            if (word("null")) return true;
            if (word("true")) { v.kind = Kind::Bool; v.truth = true; return true; }
            if (word("false")) { v.kind = Kind::Bool; return true; }
            char* after = nullptr;
            v.num = std::strtod(at, &after);
            if (after == at || after > end || !std::isfinite(v.num)) return false;
            v.kind = Kind::Number;
            at = after;
            return true;
        }
    };
};

inline std::string jsonNumber(double v) {
    char text[40];
    snprintf(text, sizeof text, "%.17g", std::isfinite(v) ? v : 0.0);
    return text;
}

inline bool plainFileName(const std::string& name) {
    return !name.empty() && name[0] != '.' && name.find('/') == std::string::npos;
}

inline constexpr int kLegacyClapDrum = 3;

inline bool legacyClapText(const std::string& text) {
    std::string lower;
    lower.reserve(text.size());
    for (const unsigned char c : text) lower += (char)std::tolower(c);
    return lower.find("clap") != std::string::npos;
}

inline bool legacyClapEntry(const JsonValue& entry) {
    if (!entry.isObject()) return false;
    if (legacyClapText(entry["file"].str) || legacyClapText(entry["sound"].str) || legacyClapText(entry["name"].str)) return true;
    for (const JsonValue& source : entry["sources"].items) if (legacyClapText(source.str)) return true;
    return false;
}

inline bool legacyClapSlot(const JsonValue& kit) {
    const JsonValue& slots = kit["slots"];
    if (!slots.isObject()) return false;
    const auto it = slots.fields.find(std::to_string(kLegacyClapDrum));
    return it != slots.fields.end() && legacyClapEntry(it->second);
}

inline bool readTextFile(const std::string& path, std::string& out, size_t cap = 1u << 20) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    out.clear();
    char buf[4096];
    size_t n = 0;
    while (out.size() <= cap && (n = fread(buf, 1, sizeof buf, f)) > 0) out.append(buf, n);
    const bool ok = !ferror(f) && out.size() <= cap;
    fclose(f);
    return ok;
}

inline bool syncFolder(const std::string& path) {
    const int fd = open(path.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0) return false;
    const bool ok = fsync(fd) == 0;
    close(fd);
    return ok;
}

inline bool removeTree(const std::string& path) {
    struct stat st{};
    if (lstat(path.c_str(), &st) != 0) return errno == ENOENT;
    if (!S_ISDIR(st.st_mode)) return unlink(path.c_str()) == 0;
    DIR* d = opendir(path.c_str());
    if (!d) return false;
    std::vector<std::string> names;
    while (const dirent* e = readdir(d)) {
        const std::string name = e->d_name;
        if (name != "." && name != "..") names.push_back(name);
    }
    closedir(d);
    bool ok = true;
    for (const std::string& name : names) ok = removeTree(path + "/" + name) && ok;
    return rmdir(path.c_str()) == 0 && ok;
}

}

#endif
