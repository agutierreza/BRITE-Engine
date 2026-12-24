// Getting a lost gamepad back -- see GamepadRecovery.hpp.

#include "Backends/Raylib/GamepadRecovery.hpp"

namespace BRITE {
namespace Backends {
namespace Raylib {

void GamepadRecovery::Update(double nowSeconds, bool padAvailable, GamepadRecoveryPlatform& platform) {
    if (padAvailable) {
        // There, or back (by a look, or by a replug's own arrival): whatever loss there was is over.
        m_padSeen = true;
        m_inLoss = false;
        return;
    }
    if (!m_inLoss) {
        if (!m_padSeen)
            return; // no pad was ever seen: nothing went, nothing to read
        // The pad has just gone. Its first read waits an interval: a pad unplugged is not back this frame, and a pad
        // that dropped out for one read is the platform's again well within it.
        m_padSeen = false;
        m_inLoss = true;
        m_nextReadSeconds = nowSeconds + READ_INTERVAL_SECONDS;
        m_nextLookSeconds = nowSeconds; // no spacing carried from the last loss: this one may look at its first read
        m_nextUser = 0;
        m_looksLeft = LOOKS_PER_LOSS;
        for (bool& notConnected : m_readNotConnected)
            notConnected = false; // every user unread in this loss: counts as connected
        return;
    }
    if (nowSeconds < m_nextReadSeconds)
        return; // the next read is not due; reads go on, one an interval, for as long as the loss lasts
    m_nextReadSeconds = nowSeconds + READ_INTERVAL_SECONDS;
    const int user = m_nextUser;
    m_nextUser = (m_nextUser + 1) % XINPUT_USERS;
    const bool connected = platform.IsXInputUserConnected(user);
    if (connected && m_readNotConnected[user])
        m_looksLeft = LOOKS_PER_LOSS; // an arrival: not connected at this user's last read, connected now
    m_readNotConnected[user] = !connected;
    if (!connected || m_looksLeft == 0 || nowSeconds < m_nextLookSeconds)
        return;
    --m_looksLeft;
    m_nextLookSeconds = nowSeconds + LOOK_SPACING_SECONDS;
    platform.LookForPads();
}

} // namespace Raylib
} // namespace Backends
} // namespace BRITE
