#ifndef ALOOP_LINK_NETWORK_H
#define ALOOP_LINK_NETWORK_H

#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cstdint>
#include <cstring>

namespace aloop {

struct ReachableNetworks {
    uint32_t preferredAddress = 0;
    bool     anotherHasAddress = false;
    bool     multicastRouted = false;
};

class LinkMembership {
public:
    static constexpr int kPollsWithoutAddressBeforeLeaving = 2;

    explicit LinkMembership(int preferredOnlySeconds) : m_preferredOnlySeconds(preferredOnlySeconds) {}

    bool poll(const ReachableNetworks& seen, int64_t secondsSinceStart) {
        const bool preferred = seen.preferredAddress != 0;
        if (m_joined) {
            const bool anyAddress = preferred || seen.anotherHasAddress;
            m_pollsWithout = anyAddress ? 0 : m_pollsWithout + 1;
            const bool preferredIsNew = preferred && seen.preferredAddress != m_joinedWithAddress;
            if (preferredIsNew || m_pollsWithout >= kPollsWithoutAddressBeforeLeaving) m_joined = false;
            return m_joined;
        }
        const bool mayUseAnother = seen.anotherHasAddress && secondsSinceStart >= m_preferredOnlySeconds;
        if (!seen.multicastRouted || !(preferred || mayUseAnother)) return false;
        m_joined = true;
        m_joinedWithAddress = seen.preferredAddress;
        m_pollsWithout = 0;
        return true;
    }

private:
    int      m_preferredOnlySeconds;
    bool     m_joined = false;
    uint32_t m_joinedWithAddress = 0;
    int      m_pollsWithout = 0;
};

inline bool linkMulticastRouted() {
    const int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return false;
    sockaddr_in dst{};
    dst.sin_family = AF_INET;
    dst.sin_port = htons(20808);
    inet_pton(AF_INET, "224.76.78.75", &dst.sin_addr);
    const bool routed = connect(fd, (sockaddr*)&dst, sizeof dst) == 0;
    close(fd);
    return routed;
}

inline ReachableNetworks reachableNetworks(const char* preferredInterface) {
    ReachableNetworks seen;
    ifaddrs* list = nullptr;
    if (getifaddrs(&list) != 0) return seen;
    for (const ifaddrs* p = list; p; p = p->ifa_next) {
        if (!p->ifa_addr || !p->ifa_name || p->ifa_addr->sa_family != AF_INET) continue;
        if (!(p->ifa_flags & IFF_UP)) continue;
        if (std::strcmp(p->ifa_name, preferredInterface) == 0) {
            sockaddr_in address;
            std::memcpy(&address, p->ifa_addr, sizeof address);
            seen.preferredAddress = address.sin_addr.s_addr;
        } else if (!(p->ifa_flags & IFF_LOOPBACK)) {
            seen.anotherHasAddress = true;
        }
    }
    freeifaddrs(list);
    if (seen.preferredAddress != 0 || seen.anotherHasAddress) seen.multicastRouted = linkMulticastRouted();
    return seen;
}

}

#endif
