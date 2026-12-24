#pragma once

// GETTING A LOST GAMEPAD BACK -- when raylib's GLFW has let go of a pad the platform still holds.
//
// Why it is needed. On Windows, the GLFW that raylib builds in closes an XInput pad the first time XInputGetState
// answers "not connected" (win32_joystick.c, its poll), and it looks for pads again only when its hidden helper window
// is sent a device ARRIVAL (WM_DEVICECHANGE, DBT_DEVICEARRIVAL; win32_init.c). A real unplug and replug sends one, so
// the pad comes back. A pad that drops out for one read without ever leaving the system's device tree sends none: the
// pad is gone, its stick and every button, until the program restarts, while the system reads it perfectly well. One
// injected "not connected" read reproduces it on a real pad. What makes such a read in the field is not known: perhaps
// a wireless hiccup, perhaps a resume from sleep.
//
// What this piece decides, and nothing else: WHEN to read the platform's own pad users, and WHEN to ask GLFW to look
// for pads again. It is platform-free and reads no clock of its own, so a test drives it with a fake platform and a
// made-up time. The platform's half (GamepadRecoveryPlatform) is a thin layer: on Windows, XInputGetState and the
// arrival sent to GLFW's helper window (GamepadRecoveryWin32.cpp); everywhere else, none, and nothing here runs.
//
// What it costs, measured on a laptop with one XInput pad. One XInputGetState read: ~0.33 ms on an empty user (worst
// ~0.7 ms), ~0.03 ms on a connected one. ONE LOOK FOR PADS: ~41 ms (worst ~45 ms), spent on the thread that polls
// input -- the frame's thread, so the frame a look is made in is that much longer -- because GLFW enumerates
// DirectInput devices too. Looks are made only while a pad is lost: at most LOOKS_PER_LOSS of them when the loss starts
// and again after each arrival, and WITHIN ONE LOSS never more than one per LOOK_SPACING_SECONDS (below).
//
// The spacing does not carry from one loss to the next: a pad that is gone again is a pad really gone, and each loss
// needs its look, so each loss may look at its first read that finds a user connected. That read comes
// READ_INTERVAL_SECONDS after the loss starts at the soonest, and a loss starts only at a frame after one where the pad
// was available. So a pad that drops, is brought back by a look and drops again, over and over, costs at worst one look
// every READ_INTERVAL_SECONDS plus two frames -- after the look's frame, one frame at least with the pad back (ending
// the loss), then the frame it is gone again (starting the next), whose first read is an interval later: under one
// ~41 ms look a second, about 4% of the frame thread's time, for as long as the pad keeps dropping.
//
// The rule:
//   - Nothing at all is read while the pad is there, or while no pad was ever seen: only a pad that WENT starts a loss.
//   - During a loss, ONE user is read every READ_INTERVAL_SECONDS, users in turn, so each of the XINPUT_USERS is read
//     every 4 s; never a read every frame. The reads go on for as long as the loss lasts: about 0.33 ms a second.
//   - A look is made only at a read that finds its user connected, LOOK_SPACING_SECONDS after this loss's last look at
//     the soonest (a loss's first look may be at its first read), and only while the loss has looks left:
//     LOOKS_PER_LOSS when it starts.
//   - An ARRIVAL gives the loss its LOOKS_PER_LOSS looks back (still LOOK_SPACING_SECONDS apart): a user read as not
//     connected, then read as connected at a later read of the same user in the same loss -- a pad arriving, in
//     XInput's eyes. It is seen at that user's next read, up to 4 s after the pad came.
//   - A user not yet read in this loss counts as CONNECTED, so its first read is never an arrival. Whatever XInput held
//     when the loss began is what the loss's own looks are for; counting the unread as not connected would hand out a
//     fresh set of looks at each user's first read with no pad having come. It costs a pad nothing: every user is read
//     once in the loss's first XINPUT_USERS reads, before a second look can be made, so a pad connected at its first
//     read still has looks to come.
// So a platform that keeps claiming a pad GLFW will not open costs LOOKS_PER_LOSS looks and then only the reads; a pad
// that goes and comes back, however long it was away, is looked for again; and a user that flickers in and out during
// one loss costs at most one look every LOOK_SPACING_SECONDS. A loss ends the moment the pad is available again,
// whoever brought it back (a look, or a replug's own arrival), and the next loss starts afresh: its own looks, every
// user unread, and no spacing carried over from the last loss's looks.

#include <memory>

namespace BRITE {
namespace Backends {
namespace Raylib {

/// The platform's half: what GamepadRecovery asks of it. Every call is made from the thread that polls input.
class GamepadRecoveryPlatform {
  public:
    virtual ~GamepadRecoveryPlatform() = default;
    /// Whether the platform's own pad API holds a pad on this user (0 .. GamepadRecovery::XINPUT_USERS - 1).
    virtual bool IsXInputUserConnected(int user) = 0;
    /// Asks GLFW to look for pads again. Fails safe: when it cannot ask, nothing happens.
    virtual void LookForPads() = 0;
};

class GamepadRecovery {
  public:
    /// The users XInput has (XUSER_MAX_COUNT).
    static constexpr int XINPUT_USERS = 4;
    /// During a loss, one user is read this often, users in turn.
    static constexpr double READ_INTERVAL_SECONDS = 1.0;
    /// Looks for pads one loss may ask for when it starts, and again after each arrival ...
    static constexpr int LOOKS_PER_LOSS = 3;
    /// ... and how far apart.
    static constexpr double LOOK_SPACING_SECONDS = 10.0;

    /// Once a frame, from the input backend's poll: the time (seconds, any steady origin) and whether the pad it reads
    /// is available this frame.
    void Update(double nowSeconds, bool padAvailable, GamepadRecoveryPlatform& platform);

    /// Whether a pad went and has not come back (for tests and logs).
    bool InLoss() const {
        return m_inLoss;
    }

  private:
    bool m_padSeen = false; // a pad was available since the last loss ended (or since the start)
    bool m_inLoss = false;
    double m_nextReadSeconds = 0.0;
    double m_nextLookSeconds = 0.0;
    int m_nextUser = 0;
    int m_looksLeft = 0;
    // Per user: its last read in this loss found it not connected. A user not yet read in this loss counts as
    // connected (false here), so its first read is never an arrival (see the rule above).
    bool m_readNotConnected[XINPUT_USERS] = {};
};

/// This system's platform half, or null where there is none to ask (every platform but Windows): then the backend never
/// runs GamepadRecovery at all.
std::unique_ptr<GamepadRecoveryPlatform> MakeSystemGamepadRecoveryPlatform();

} // namespace Raylib
} // namespace Backends
} // namespace BRITE
