#ifndef ALOOP_PEER_MEETING_H
#define ALOOP_PEER_MEETING_H

namespace aloop {

class PeerMeeting {
public:
    enum class Step { KeepOurs, KeepOursAndTellLink, FollowSession };

    static constexpr int kTicksUntilPeersSettle = 2;
    static constexpr int kTicksToAgree = 10;

    struct Seen {
        int  peers = 0;
        bool loopsAreOurs = false;
        bool sameTempo = true;
        bool samePhase = true;
    };

    Step tick(const Seen& seen) {
        const bool peersChanged = seen.peers != m_peers;
        m_peers = seen.peers;
        if (seen.peers == 0) {
            const bool sessionIsStale = peersChanged && !(seen.sameTempo && seen.samePhase);
            m_stance = Stance::Alone;
            return sessionIsStale ? Step::KeepOursAndTellLink : Step::KeepOurs;
        }
        if (!seen.loopsAreOurs) return follow();
        if (peersChanged) {
            m_stance = Stance::Meeting;
            m_ticks = 0;
            m_told = false;
        }
        if (m_stance == Stance::Together) {
            const bool peerMayBeArriving = !seen.samePhase && !m_jumpSeen;
            m_jumpSeen = peerMayBeArriving;
            return peerMayBeArriving ? Step::KeepOurs : Step::FollowSession;
        }
        m_ticks++;
        const bool agreed = seen.sameTempo && seen.samePhase;
        if (agreed && (m_stance == Stance::Apart || m_ticks >= kTicksToAgree)) return follow();
        if (m_stance == Stance::Apart) return Step::KeepOurs;
        if (m_ticks >= kTicksToAgree) {
            m_stance = Stance::Apart;
            return Step::KeepOurs;
        }
        if (agreed || m_told || m_ticks < kTicksUntilPeersSettle) return Step::KeepOurs;
        m_told = true;
        return Step::KeepOursAndTellLink;
    }

    bool apart() const { return m_stance == Stance::Apart; }

private:
    enum class Stance { Alone, Meeting, Together, Apart };

    Step follow() {
        m_stance = Stance::Together;
        m_jumpSeen = false;
        return Step::FollowSession;
    }

    Stance m_stance = Stance::Alone;
    int    m_peers = 0;
    int    m_ticks = 0;
    bool   m_told = false;
    bool   m_jumpSeen = false;
};

}

#endif
