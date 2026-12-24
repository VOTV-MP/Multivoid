// harness/autotest/fixture_stage.h -- TEST-ONLY: the scene of a drill whose peers act on one prop that stands in front of a
// player: the drill's one place a verdict is said, the waits that end at another peer's abort, the readiness of the two
// kinds of peer, the fixture spawned in front of a player's body, and the camera turned onto it. The peers order their
// steps through harness/autotest/peer_signal (VOTVCOOP_CAN_DIR); a signal that will not come ends every wait at once.

#pragma once

#include "harness/autotest/peer_signal.h"

#include "coop/session/rig_verdict.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/types.h"

#include <atomic>
#include <string>

namespace harness::autotest::fixture_stage {

namespace RV = coop::rig_verdict;

inline constexpr int kStepSec = 120;

template <class Fn>
void OnGameThread(Fn&& fn) {
    ue_wrap::game_thread::RunAndWait([&fn](std::atomic<int>& d) { fn(); d.store(1); });
}

// Names this process's drill for its verdicts, `rig: VERDICT <tag> ... -- <arm>: ...`. Both strings stay alive.
void Begin(const char* tag, const char* arm);

// The one place this drill says a verdict. A FAIL or an INVALID also tells the other peers to stop.
void Verdict(RV::Outcome outcome, const char* fmt, ...);

// Whether a peer said FAIL or INVALID.
bool Aborted();

// Polls an event every 100 ms; a bound passed says INVALID (peer_signal) and stops the other peers; another peer's abort
// ends the wait at once and says INVALID with its reason.
template <class Pred>
bool Wait(const char* what, int seconds, Pred pred);

// Waits for the signal `name` of another peer; `out` receives its line.
bool WaitText(const char* name, std::string& out, int seconds = kStepSec);

// HOST: its player stands and its world has settled, so what the drill acts on is not taken back by the load.
bool HostWorldUp();

// CLIENT: its world is announced, the host's puppet stands here, and the join's reconcile window is over (rig: READY
// joined), whose churn a client's births and destroys sit out.
bool HostPuppetUp();

struct Target {
    std::wstring cls, key;
    ue_wrap::FVector at{};
};

std::string Encode(const Target& t);
bool Decode(const std::string& s, Target& t);

// The live prop of the target, by class and key, or null. Game thread.
void* FindProp(const Target& t);
bool StillThere(const Target& t);

// HOST: the class at `classPath` spawned on level ground about 120 cm in front of the body of the player in `slot` (0 the
// host's own, else that client's puppet), facing it; waits for the body with a pose and for the prop's key. False after a
// verdict: a wall or no floor says INVALID.
bool SpawnInFront(int slot, const wchar_t* classPath, Target& t);

// The camera of the local player is turned through the director's aim fan until its own interaction trace takes the prop.
// False after a verdict.
bool AimAt(const Target& t);

// HOST: its hand takes the target as its use key would, and `t` receives where the target then is. False after a verdict.
bool HostTakes(Target& t);
// Whether the host's own grab or hold is on the target.
bool HostHolds(const Target& t);

template <class Pred>
bool Wait(const char* what, int seconds, Pred pred) {
    bool byPeer = false;
    const bool ok = peer_signal::WaitFor(what, seconds, [&] {
        if (pred()) return true;
        byPeer = Aborted();
        return byPeer;
    });
    if (!ok) {
        peer_signal::Mark("abort", std::string(what) + " not within " + std::to_string(seconds) + "s");
        return false;
    }
    if (!byPeer && !Aborted()) return true;
    std::string why;
    peer_signal::Peek("abort", why);
    Verdict(RV::Outcome::Invalid, "another peer gave up while this one waited for %s: %s", what, why.c_str());
    return false;
}

}  // namespace harness::autotest::fixture_stage
