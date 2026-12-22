#ifndef ALOOP_INJECT_GATE_H
#define ALOOP_INJECT_GATE_H

#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/stat.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

namespace aloop {

inline std::string& midiInjectTokenConfig() {
    static std::string token;
    return token;
}

inline bool interfaceIsWireless(const std::string& name, const std::string& sysNet = "/sys/class/net") {
    struct stat st{};
    return stat((sysNet + "/" + name + "/wireless").c_str(), &st) == 0
        || stat((sysNet + "/" + name + "/phy80211").c_str(), &st) == 0;
}

inline std::string interfaceHolding(const in_addr& local) {
    ifaddrs* all = nullptr;
    if (getifaddrs(&all) != 0) return {};
    std::string name;
    for (ifaddrs* a = all; a; a = a->ifa_next) {
        if (!a->ifa_addr || a->ifa_addr->sa_family != AF_INET || !a->ifa_name) continue;
        if (reinterpret_cast<const sockaddr_in*>(a->ifa_addr)->sin_addr.s_addr != local.s_addr) continue;
        name = a->ifa_name;
        break;
    }
    freeifaddrs(all);
    return name;
}

inline bool connectionNeedsToken(int fd, const std::string& sysNet = "/sys/class/net") {
    sockaddr_in local{};
    socklen_t len = sizeof local;
    if (getsockname(fd, reinterpret_cast<sockaddr*>(&local), &len) != 0 || local.sin_family != AF_INET) return true;
    if ((ntohl(local.sin_addr.s_addr) >> 24) == 127) return false;
    const std::string name = interfaceHolding(local.sin_addr);
    return name.empty() || interfaceIsWireless(name, sysNet);
}

inline bool sameSecret(const std::string& given, const std::string& expected) {
    if (expected.empty() || given.size() != expected.size()) return false;
    unsigned char diff = 0;
    for (size_t i = 0; i < given.size(); i++) diff |= (unsigned char)(given[i] ^ expected[i]);
    return diff == 0;
}

class InjectGate {
public:
    static constexpr size_t kLineMax = 256;
    enum class Verdict { Waiting, Open, Refused };

    void reset(bool needsToken, const std::string& token) {
        m_line.clear();
        m_token = token;
        m_verdict = needsToken ? (token.empty() ? Verdict::Refused : Verdict::Waiting) : Verdict::Open;
        m_tokenLineMayLead = !needsToken;
    }

    Verdict verdict() const { return m_verdict; }

    template <class Pass>
    Verdict feed(const uint8_t* bytes, size_t n, Pass&& pass) {
        size_t i = 0;
        while (m_verdict == Verdict::Waiting && i < n) {
            const uint8_t raw = bytes[i++];
            const char c = (char)raw;
            if (raw >= 0x80) {
                m_verdict = Verdict::Refused;
            } else if (c == '\n') {
                if (!m_line.empty() && m_line.back() == '\r') m_line.pop_back();
                m_verdict = sameSecret(m_line, m_token) ? Verdict::Open : Verdict::Refused;
                m_line.clear();
            } else if (m_line.size() >= kLineMax) {
                m_verdict = Verdict::Refused;
            } else {
                m_line.push_back(c);
            }
        }
        while (m_verdict == Verdict::Open && m_tokenLineMayLead && i < n) {
            const uint8_t b = bytes[i];
            if (m_line.empty() && b >= 0x80) { m_tokenLineMayLead = false; break; }
            i++;
            if (b == '\n' || m_line.size() >= kLineMax) { m_tokenLineMayLead = false; m_line.clear(); }
            else m_line.push_back((char)b);
        }
        if (m_verdict == Verdict::Open && i < n) pass(bytes + i, n - i);
        return m_verdict;
    }

private:
    std::string m_line;
    std::string m_token;
    Verdict m_verdict = Verdict::Refused;
    bool m_tokenLineMayLead = false;
};

}

#endif
