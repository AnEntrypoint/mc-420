#ifndef ALOOP_BOOT_MEDIA_H
#define ALOOP_BOOT_MEDIA_H

#include <algorithm>
#include <glob.h>
#include <string>
#include <unistd.h>
#include <vector>

namespace aloop {

constexpr const char* kMediaRoot = "/media";
constexpr const char* kUsualBootMedia[] = { "mmcblk0p1", "mmcblk1p1", "sda1" };
constexpr const char* kPossibleBootMedia[] = { "mmcblk*", "sd*", "nvme*" };

inline bool holdsBootFiles(const std::string& dir) {
    return access((dir + "/aloop.apkovl.tar.gz").c_str(), F_OK) == 0 || access((dir + "/audio-setup.txt").c_str(), F_OK) == 0;
}

inline std::vector<std::string> bootMediaDirs(const std::string& root = kMediaRoot) {
    std::vector<std::string> dirs;
    for (const char* name : kUsualBootMedia) dirs.push_back(root + "/" + name);
    for (const char* pattern : kPossibleBootMedia) {
        glob_t found{};
        if (glob((root + "/" + pattern).c_str(), 0, nullptr, &found) == 0)
            for (size_t i = 0; i < found.gl_pathc; i++) {
                const std::string dir = found.gl_pathv[i];
                if (holdsBootFiles(dir) && std::find(dirs.begin(), dirs.end(), dir) == dirs.end()) dirs.push_back(dir);
            }
        globfree(&found);
    }
    return dirs;
}

}

#endif
