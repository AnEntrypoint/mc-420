#pragma once

#include <link.h>

#include <cstring>
#include <string>

namespace aloop {

inline std::string buildIdOfThisBinary() {
    std::string id;
    dl_iterate_phdr([](dl_phdr_info* object, size_t, void* out) {
        for (int i = 0; i < object->dlpi_phnum; i++) {
            const ElfW(Phdr)& segment = object->dlpi_phdr[i];
            if (segment.p_type != PT_NOTE) continue;
            const char* at = reinterpret_cast<const char*>(object->dlpi_addr + segment.p_vaddr);
            const char* const end = at + segment.p_memsz;
            while (at + sizeof(ElfW(Nhdr)) <= end) {
                ElfW(Nhdr) note;
                std::memcpy(&note, at, sizeof note);
                const char* const name = at + sizeof note;
                const char* const value = name + ((note.n_namesz + 3u) & ~3u);
                const char* const next = value + ((note.n_descsz + 3u) & ~3u);
                if (next > end) break;
                if (note.n_type == NT_GNU_BUILD_ID && note.n_namesz == 4 && std::memcmp(name, "GNU", 4) == 0) {
                    static const char kHex[] = "0123456789abcdef";
                    std::string& text = *static_cast<std::string*>(out);
                    for (unsigned b = 0; b < note.n_descsz; b++) {
                        text += kHex[(unsigned char)value[b] >> 4];
                        text += kHex[(unsigned char)value[b] & 15];
                    }
                    return 1;
                }
                at = next;
            }
        }
        return 1;
    }, &id);
    return id;
}

inline std::string recordedField(const std::string& record, const char* name) {
    const std::string key = std::string("\"") + name + "\": \"";
    const size_t at = record.find(key);
    if (at == std::string::npos) return {};
    const size_t from = at + key.size();
    const std::string value = record.substr(from, record.find('"', from) - from);
    return value.find_first_not_of("0123456789abcdef") == std::string::npos ? value : std::string();
}

inline std::string commitOfBuild(const std::string& record, const std::string& buildId) {
    return !buildId.empty() && recordedField(record, "build_id") == buildId ? recordedField(record, "commit") : std::string();
}

}
