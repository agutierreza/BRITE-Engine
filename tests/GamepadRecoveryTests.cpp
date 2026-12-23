// GamepadRecovery: when a pad raylib's GLFW let go of is looked for again, and what that may cost -- driven with a fake
// platform and a made-up clock, so it runs on every platform and with no pad (see GamepadRecovery.hpp for why it
// exists).
//
// Every case steps frames of exactly 1/128 s, a power of two, so every frame's time is exact in a double and the times
// below are worked out by hand, not by the formula under test: frame k is at k/128 s, so t = 2.0 is frame 256 and
// t = 3.0 is frame 384. Beside each case is the mutation that turns it red; it was run.

#include <Backends/Raylib/GamepadRecovery.hpp>
#include <gtest/gtest.h>

#include <functional>
#include <vector>

namespace {

using BRITE::Backends::Raylib::GamepadRecovery;
using BRITE::Backends::Raylib::GamepadRecoveryPlatform;

constexpr int FRAMES_PER_SECOND = 128; // 1/128 s frames: exact in binary

struct Read {
    double at;
    int user;
};

class FakePlatform final : public GamepadRecoveryPlatform {
  public:
    bool IsXInputUserConnected(int user) override {
        reads.push_back({now, user});
        return connected[user];
    }
    void LookForPads() override {
        looks.push_back(now);
    }

    double now = 0.0;
    bool connected[GamepadRecovery::XINPUT_USERS] = {false, false, false, false};
    std::vector<Read> reads;
    std::vector<double> looks;
};

/// Steps the frames from `fromFrame` up to and including `toFrame`, the pad available where `available(t)` says.
void StepFrames(GamepadRecovery& recovery, FakePlatform& platform, int fromFrame, int toFrame,
                const std::function<bool(double)>& available) {
    for (int k = fromFrame; k <= toFrame; ++k) {
        platform.now = static_cast<double>(k) / FRAMES_PER_SECOND;
        recovery.Update(platform.now, available(platform.now), platform);
    }
}

int FrameAt(double seconds) {
    return static_cast<int>(seconds * FRAMES_PER_SECOND);
}

const auto PadUntilTwoSeconds = [](double t) { return t < 2.0; };

// Mutations: Update does nothing (the engine before this piece) -- no look; the first read due at the loss itself
// instead of a read interval later -- the read lands at 2.0, not 3.0.
TEST(GamepadRecovery, APadLostWhileThePlatformHoldsItIsLookedForAtTheFirstRead) {
    GamepadRecovery recovery;
    FakePlatform platform;
    platform.connected[0] = true; // the platform still has the pad GLFW let go of
    StepFrames(recovery, platform, 0, FrameAt(3.5), PadUntilTwoSeconds);

    // The pad is there for frames 0..255 and gone from frame 256, t = 2.0: the loss starts there. Its first read is one
    // READ_INTERVAL_SECONDS (1 s) later, t = 3.0, frame 384, and asks user 0 first; user 0 is connected, and no look
    // has been made this loss, so the look is made in that same frame. Nothing else is due by t = 3.5.
    ASSERT_EQ(platform.reads.size(), 1u);
    EXPECT_EQ(platform.reads[0].at, 3.0);
    EXPECT_EQ(platform.reads[0].user, 0);
    ASSERT_EQ(platform.looks.size(), 1u);
    EXPECT_EQ(platform.looks[0], 3.0);
    EXPECT_TRUE(recovery.InLoss());
}

// Mutation: the loss not ended when the pad is available again -- InLoss() stays true. The reads do not go on (a frame
// with the pad available returns before any read), so the counts below still pass under it; InLoss() is what kills it.
TEST(GamepadRecovery, APadThatIsBackEndsTheLoss) {
    GamepadRecovery recovery;
    FakePlatform platform;
    platform.connected[0] = true;
    // Gone at t = 2.0, looked for at t = 3.0 (the case above), and back from the next frame, t = 3 + 1/128 s.
    StepFrames(recovery, platform, 0, FrameAt(30.0), [](double t) { return t < 2.0 || t > 3.0; });

    // From t = 3 + 1/128 s the pad is available: the loss is over, and nothing more is read or looked for.
    EXPECT_EQ(platform.reads.size(), 1u);
    EXPECT_EQ(platform.looks.size(), 1u);
    EXPECT_FALSE(recovery.InLoss());
}

// Mutation: a loss started by a pad that was never seen -- the never-a-pad half reads at 1, 2, 3, ...
TEST(GamepadRecovery, NothingIsReadWhileThePadIsThereOrWhenThereNeverWasOne) {
    GamepadRecovery recovery;
    FakePlatform platform;
    platform.connected[0] = true;
    StepFrames(recovery, platform, 0, FrameAt(60.0), [](double) { return true; });
    EXPECT_TRUE(platform.reads.empty());

    GamepadRecovery neverAPad;
    FakePlatform none;
    none.connected[0] = true;
    StepFrames(neverAPad, none, 0, FrameAt(60.0), [](double) { return false; });
    EXPECT_TRUE(none.reads.empty());
    EXPECT_TRUE(none.looks.empty());
    EXPECT_FALSE(neverAPad.InLoss());
}

// Mutations: no interval between reads (a read every frame); the users not taken in turn (user 0 every time); a look
// made without a connected user (a look at 3.0 with every user empty).
TEST(GamepadRecovery, ALossReadsOneUserASecondInTurn) {
    GamepadRecovery recovery;
    FakePlatform platform; // every user empty: the pad was really unplugged
    StepFrames(recovery, platform, 0, FrameAt(10.0), PadUntilTwoSeconds);

    // Lost at t = 2.0; a read each second from t = 3.0: 3, 4, 5, 6, 7, 8, 9, 10 -- 8 reads by t = 10.0, each exactly on
    // its second (every due time is a whole second, a frame of its own), users 0, 1, 2, 3, then round again. Every user
    // is empty, so no look.
    const std::vector<double> at = {3.0, 4.0, 5.0, 6.0, 7.0, 8.0, 9.0, 10.0};
    const std::vector<int> users = {0, 1, 2, 3, 0, 1, 2, 3};
    ASSERT_EQ(platform.reads.size(), at.size());
    for (size_t i = 0; i < at.size(); ++i) {
        EXPECT_EQ(platform.reads[i].at, at[i]) << "read " << i;
        EXPECT_EQ(platform.reads[i].user, users[i]) << "read " << i;
    }
    EXPECT_TRUE(platform.looks.empty());
}

// Mutations: no spacing between looks (a look at every read that finds user 2: 5, 9, 13, ...); no limit of looks a loss
// (a fourth look at 41.0); an arrival counted at every read that finds a user connected, not only after a read that
// found it not connected (a fourth look at 41.0); one "last read not connected" for all the users instead of one each
// (user 1's empty read at 4 makes user 2's at 5 an arrival: a fourth look at 41.0); the reads stopped once the
// looks are spent (the last read at 29.0, 27 reads).
TEST(GamepadRecovery, ALossThatLookingDoesNotMendCostsThreeLooksTenSecondsApart) {
    GamepadRecovery recovery;
    FakePlatform platform;
    platform.connected[2] = true; // the platform claims a pad on user 2, and GLFW never takes it back
    StepFrames(recovery, platform, 0, FrameAt(120.0), PadUntilTwoSeconds);

    // Reads from t = 3.0, one a second, users in turn from 0, so user 2 is read at t = 5, 9, 13, 17, 21, 25, 29, ...
    //   t = 5:  connected, no look yet this loss    -> look 1; the next look no sooner than 5 + 10 = 15
    //   t = 9, 13: before 15                         -> none
    //   t = 17: at or after 15                       -> look 2; the next no sooner than 27
    //   t = 21, 25: before 27                        -> none
    //   t = 29: at or after 27                       -> look 3, the last of LOOKS_PER_LOSS = 3
    // The reads go on after the third look, but no user ever changes -- 0, 1, 3 always empty, 2 always connected -- so
    // no read is an arrival and no look is given back: three looks in all.
    const std::vector<double> looks = {5.0, 17.0, 29.0};
    EXPECT_EQ(platform.looks, looks);
    // 3.0 .. 120.0 one a second, to the end: 118 reads, the last at t = 120.0.
    ASSERT_EQ(platform.reads.size(), 118u);
    EXPECT_EQ(platform.reads.back().at, 120.0);
}

// Mutations: the reads stopped once the looks are spent (the draft rule before this case: no look after 29.0); an
// arrival giving back one look, not LOOKS_PER_LOSS (no look after 63.0).
TEST(GamepadRecovery, APadThatComesBackAfterTheLastLookIsLookedForAgain) {
    GamepadRecovery recovery;
    FakePlatform platform;
    platform.connected[2] = true; // a claim GLFW never takes, which spends the loss's looks (the case above)
    // User 0 is empty until t = 60.0 -- the pad off for a minute -- and connected from then on, with no arrival sent to
    // GLFW: the pad stays unavailable to the end.
    StepFrames(recovery, platform, 0, FrameAt(60.0) - 1, PadUntilTwoSeconds);
    platform.connected[0] = true;
    StepFrames(recovery, platform, FrameAt(60.0), FrameAt(120.0), PadUntilTwoSeconds);

    // Looks 1-3 at t = 5, 17, 29 on user 2, as above; then none left. User 0 is read at t = 3 + 4k: 3, 7, ..., 59, all
    // empty, then at t = 63 connected -- an arrival: the loss has LOOKS_PER_LOSS = 3 looks again. The last look was at
    // 29, so the next may be at 39 or later; 63 is, so look 4 at 63, and the next no sooner than 73.
    //   user 2 at 65, 69 and user 0 at 67, 71: before 73  -> none
    //   t = 73, user 2:  at or after 73                    -> look 5; the next no sooner than 83
    //   75, 77, 79, 81 (users 0, 2): before 83             -> none
    //   t = 83, user 0:  at or after 83                    -> look 6, the third since the arrival
    // No user changes after t = 63, so no more looks by t = 120.
    const std::vector<double> looks = {5.0, 17.0, 29.0, 63.0, 73.0, 83.0};
    EXPECT_EQ(platform.looks, looks);
    EXPECT_TRUE(recovery.InLoss());
}

// Mutation: an arrival looked for at once, the spacing or not (a look at 35.0, 6 s after the one at 29.0).
TEST(GamepadRecovery, AnArrivalIsStillLookedForTenSecondsAfterTheLastLook) {
    GamepadRecovery recovery;
    FakePlatform platform;
    platform.connected[2] = true;
    // User 0 is empty until t = 32.0 and connected from then on.
    StepFrames(recovery, platform, 0, FrameAt(32.0) - 1, PadUntilTwoSeconds);
    platform.connected[0] = true;
    StepFrames(recovery, platform, FrameAt(32.0), FrameAt(60.0), PadUntilTwoSeconds);

    // Looks 1-3 at t = 5, 17, 29 on user 2. User 0 is read at 3, 7, ..., 31, empty, and at t = 35 connected: an
    // arrival, three looks again -- but the last look was at 29, so the next waits for 39.
    //   t = 35, user 0:  before 39                -> none
    //   t = 37, user 2:  before 39                -> none
    //   t = 39, user 0:  at or after 39           -> look 4; the next no sooner than 49
    //   t = 49, user 2:  (41 .. 47 before 49)     -> look 5; the next no sooner than 59
    //   t = 59, user 0:  (51 .. 57 before 59)     -> look 6, the third since the arrival
    const std::vector<double> looks = {5.0, 17.0, 29.0, 39.0, 49.0, 59.0};
    EXPECT_EQ(platform.looks, looks);
}

// Mutations: a user not yet read in this loss counted as NOT connected (then user 2's first read, at 33.0, is an
// arrival and gives the looks back: a fourth look at 61.0); the users' last reads not forgotten when a new loss starts
// (then user 2, read empty in the first loss, is an arrival at 33.0 in the second: a fourth look at 61.0).
TEST(GamepadRecovery, AUserNotYetReadThisLossCountsAsConnected) {
    GamepadRecovery recovery;
    FakePlatform platform;
    const auto available = [](double t) { return t < 2.0 || (t >= 20.0 && t < 30.0); };
    // The first loss, from t = 2.0 to 20.0, reads every user empty: users 0-3 at 3-6, 7-10, 11-14, 15-18, and user 0
    // again at 19.
    StepFrames(recovery, platform, 0, FrameAt(20.0) - 1, available);
    // The pad is back from t = 20.0 to 30.0, and meanwhile the platform comes to claim pads on users 0 and 2, for good.
    platform.connected[0] = true;
    platform.connected[2] = true;
    StepFrames(recovery, platform, FrameAt(20.0), FrameAt(90.0), available);

    // The second loss starts at t = 30.0 with its own three looks and every user unread. Reads from t = 31: user 0 at
    // 31, 35, 39, ...; user 2 at 33, 37, 41, ... -- connected at their first read of this loss, so not an arrival.
    //   t = 31, user 0:  connected, no look yet this loss    -> look 1; the next no sooner than 41
    //   t = 33 .. 39:    before 41                           -> none (and user 2's first read at 33 gives nothing back)
    //   t = 41, user 2:  at or after 41                      -> look 2; the next no sooner than 51
    //   t = 51, user 0:  (43 .. 49 before 51)                -> look 3, the last of this loss
    // No user changes in this loss, so nothing is given back: three looks by t = 90.
    const std::vector<double> looks = {31.0, 41.0, 51.0};
    EXPECT_EQ(platform.looks, looks);
}

// Mutation: the looks a loss may ask for not given back when the pad returns -- the second loss makes no look.
TEST(GamepadRecovery, ASecondLossGetsItsOwnLooks) {
    GamepadRecovery recovery;
    FakePlatform platform;
    platform.connected[2] = true;
    // Gone at 2.0 (three looks, the case above, at 5, 17, 29), back from 40.0, gone again from 50.0.
    StepFrames(recovery, platform, 0, FrameAt(60.0), [](double t) { return t < 2.0 || (t >= 40.0 && t < 50.0); });

    // The second loss starts at t = 50.0 with its users from 0 again: reads at 51 (user 0), 52 (user 1), 53 (user 2,
    // connected) -> a look at 53, its first.
    const std::vector<double> looks = {5.0, 17.0, 29.0, 53.0};
    EXPECT_EQ(platform.looks, looks);
}

// Mutation: the look spacing carried from one loss to the next (the new loss's m_nextLookSeconds left at the last
// loss's 3.0 + 10 = 13.0, not set to its start) -- the second loss makes no look by 12.0: one look, not two.
TEST(GamepadRecovery, APadThatKeepsDroppingCostsAtMostALookASecond) {
    GamepadRecovery recovery;
    FakePlatform platform;
    platform.connected[0] = true; // the platform holds the pad throughout; GLFW keeps letting go of it
    // Gone at t = 2.0 and looked for at t = 3.0 (frame 384, the first case); the look brings it back for ONE frame,
    // frame 385 (t = 3 + 1/128 s), and it is gone again from frame 386 (t = 3 + 2/128 s) to the end: the soonest a
    // pad can come back and drop again.
    const double backForOneFrame = 385.0 / FRAMES_PER_SECOND;
    StepFrames(recovery, platform, 0, FrameAt(12.0), [&](double t) { return t < 2.0 || t == backForOneFrame; });

    // Loss 1 starts at frame 256 (t = 2.0): user 0 read at frame 384 (t = 3.0), connected, the loss's first look ->
    // look 1 at 3.0. The pad is available at frame 385: loss 1 ends. Gone at frame 386, t = 3 + 2/128 = 3.015625: loss
    // 2 starts, with its own looks and no spacing from loss 1. Its first read is one interval later, t = 4.015625
    // (frame 514), user 0, connected, no look yet in THIS loss -> look 2 at 4.015625, only 1 s + 2 frames after look 1
    // although look 1's spacing ran to 13.0. Then users 1, 2, 3 are empty at 5.015625 to 7.015625 and again at 9.015625
    // to 11.015625, and user 0 at 8.015625 is before this loss's next look (4.015625 + 10 = 14.015625): no more looks
    // by t = 12.0. Two looks 1.015625 s apart, one interval and two frames: the closest two looks can ever be, so never
    // more than one a second.
    const std::vector<double> looks = {3.0, 4.015625};
    EXPECT_EQ(platform.looks, looks);
    EXPECT_TRUE(recovery.InLoss());
}

} // namespace
