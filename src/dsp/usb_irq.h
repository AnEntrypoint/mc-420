#ifndef ALOOP_USB_IRQ_H
#define ALOOP_USB_IRQ_H

#include <sched.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <dirent.h>
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>

#ifndef SYS_sched_setattr
#if defined(__aarch64__)
#define SYS_sched_setattr 274
#elif defined(__x86_64__)
#define SYS_sched_setattr 314
#endif
#endif

namespace aloop {

struct SchedAttr {
    uint32_t size;
    uint32_t policy;
    uint64_t flags;
    int32_t nice;
    uint32_t priority;
    uint64_t runtime;
    uint64_t deadline;
    uint64_t period;
};

inline int setFifoPriority(int tid, int priority) {
    sched_param sp{};
    sp.sched_priority = priority;
    if (sched_setscheduler(tid, SCHED_FIFO, &sp) == 0) return 0;
    SchedAttr attr{};
    attr.size = sizeof attr;
    attr.policy = SCHED_FIFO;
    attr.priority = (uint32_t)priority;
    if (syscall(SYS_sched_setattr, tid, &attr, 0) == 0) return 0;
    return -1;
}

inline std::string readWholeFile(const std::string& path) {
    std::ifstream f(path);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

inline int usbBusOfSysfsPath(const std::string& path) {
    int bus = -1;
    size_t start = 0;
    while (start <= path.size()) {
        size_t end = path.find('/', start);
        if (end == std::string::npos) end = path.size();
        const std::string part = path.substr(start, end - start);
        if (part.size() >= 4 && part.size() <= 6 && part.compare(0, 3, "usb") == 0 &&
            part.find_first_not_of("0123456789", 3) == std::string::npos)
            bus = std::stoi(part.substr(3));
        start = end + 1;
    }
    return bus;
}

inline int irqOfAction(const std::string& interrupts, const std::string& action) {
    std::istringstream lines(interrupts);
    std::string line;
    while (std::getline(lines, line)) {
        const size_t colon = line.find(':');
        if (colon == std::string::npos) continue;
        const std::string head = line.substr(0, colon);
        const size_t first = head.find_first_not_of(' ');
        if (first == std::string::npos || head.find_first_not_of("0123456789", first) != std::string::npos) continue;
        const size_t at = line.find(action, colon);
        if (at == std::string::npos) continue;
        const size_t after = at + action.size();
        if (after < line.size() && line[after] != ' ' && line[after] != '\t' && line[after] != ',') continue;
        return std::stoi(head.substr(first));
    }
    return -1;
}

inline int tidOfIrqThread(int irq, const std::string& procRoot = "/proc") {
    const std::string prefix = "irq/" + std::to_string(irq) + "-";
    DIR* dir = opendir(procRoot.c_str());
    if (!dir) return -1;
    int tid = -1;
    while (const dirent* e = readdir(dir)) {
        const std::string name = e->d_name;
        if (name.empty() || name.find_first_not_of("0123456789") != std::string::npos) continue;
        const std::string comm = readWholeFile(procRoot + "/" + name + "/comm");
        if (comm.compare(0, prefix.size(), prefix) == 0) {
            tid = std::stoi(name);
            break;
        }
    }
    closedir(dir);
    return tid;
}

}

#endif
