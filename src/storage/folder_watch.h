#ifndef ALOOP_FOLDER_WATCH_H
#define ALOOP_FOLDER_WATCH_H

#include <glob.h>
#include <poll.h>
#include <sys/inotify.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>

#include <string>
#include <vector>

namespace aloop {

class FolderWatch {
public:
    static constexpr uint32_t kAppearing = IN_CREATE | IN_MOVED_TO | IN_ONLYDIR;
    static constexpr int kWaitWithoutWatchMs = 1000;

    explicit FolderWatch(std::vector<std::string> patterns) : m_patterns(std::move(patterns)) {}
    FolderWatch(const FolderWatch&) = delete;
    FolderWatch& operator=(const FolderWatch&) = delete;
    ~FolderWatch() { stop(); }

    std::string firstMatch() const {
        for (const std::string& pattern : m_patterns) {
            const std::vector<std::string> found = matches(pattern);
            if (!found.empty()) return found.front();
        }
        return "";
    }

    void arm() {
        if (m_events < 0) m_events = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
        if (m_mounts < 0) m_mounts = open("/proc/self/mountinfo", O_RDONLY | O_CLOEXEC);
        if (m_events < 0) return;
        for (const std::string& pattern : m_patterns) {
            const std::string parent = parentOf(pattern);
            watch(nearestExisting(literalPrefix(parent)));
            for (const std::string& folder : matches(parent)) watch(folder);
        }
    }

    void stop() {
        if (m_events >= 0) close(m_events);
        if (m_mounts >= 0) close(m_mounts);
        m_events = m_mounts = -1;
    }

    int waitLimitMs() const { return m_events >= 0 ? -1 : kWaitWithoutWatchMs; }

    void addTo(std::vector<pollfd>& fds) const {
        if (m_events >= 0) fds.push_back(pollfd{ m_events, POLLIN, 0 });
        if (m_mounts >= 0) fds.push_back(pollfd{ m_mounts, POLLPRI, 0 });
    }

    void drain() const {
        if (m_events < 0) return;
        alignas(inotify_event) char events[4096];
        while (read(m_events, events, sizeof events) > 0) {}
    }

private:
    static std::string parentOf(const std::string& path) {
        const size_t slash = path.find_last_of('/');
        return slash == std::string::npos || slash == 0 ? "/" : path.substr(0, slash);
    }

    static std::string literalPrefix(const std::string& path) {
        const size_t wild = path.find_first_of("*?[");
        if (wild == std::string::npos) return path;
        return parentOf(path.substr(0, wild + 1));
    }

    static std::string nearestExisting(std::string path) {
        struct stat st {};
        while (path.size() > 1 && !(stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode))) path = parentOf(path);
        return path;
    }

    static std::vector<std::string> matches(const std::string& pattern) {
        std::vector<std::string> found;
        glob_t g{};
        if (glob(pattern.c_str(), 0, nullptr, &g) == 0)
            for (size_t i = 0; i < g.gl_pathc; i++) {
                struct stat st {};
                if (stat(g.gl_pathv[i], &st) == 0 && S_ISDIR(st.st_mode)) found.push_back(g.gl_pathv[i]);
            }
        globfree(&g);
        return found;
    }

    void watch(const std::string& folder) const {
        if (!folder.empty()) inotify_add_watch(m_events, folder.c_str(), kAppearing);
    }

    std::vector<std::string> m_patterns;
    int m_events = -1;
    int m_mounts = -1;
};

}

#endif
