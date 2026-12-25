// harness/autotest/spawner_roll_drill.h -- TEST-ONLY: what the spawner roll drill's files share.
//
// The verdict and the stop between the two peers, the waits, the instrument that sees a spawner's birth and the reads
// of what stands at a place. Every wait ends on an event; a bound that runs out is INVALID and names what never came.

#pragma once

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/types.h"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace harness::autotest::spawner_roll {

template <class Fn>
void OnGameThread(Fn&& fn) {
    ue_wrap::game_thread::RunAndWait([&fn](std::atomic<int>& d) { fn(); d.store(1); });
}

// A judged line, PASS or FAIL. A FAIL is counted and tells the other peer to stop. Returns `ok`.
bool Check(bool ok, const char* what);
// Not measured: says why and tells the other peer to stop.
void Invalid(const char* fmt, ...);
// True once this peer has failed or could not measure, or the other peer has said so. Worker thread.
bool Stopped();
// This peer's tally as its signals carry it: "<fails> <1 when something was not measured, else 0>".
std::string Tally();
int Fails();
bool WasInvalid();

// Polls `pred` on the worker thread every 100 ms. False when a peer stopped, or, as INVALID, when `seconds` ran out.
template <class Pred>
bool WaitUntil(const char* what, int seconds, Pred pred) {
    for (int i = 0; i < seconds * 10; ++i) {
        if (Stopped()) return false;
        if (pred()) return true;
        ::Sleep(100);
    }
    Invalid("%s: not within %d s", what, seconds);
    return false;
}

// WaitUntil with `pred` read on the game thread.
template <class Pred>
bool WaitWorld(const char* what, int seconds, Pred pred) {
    return WaitUntil(what, seconds, [&] {
        bool ok = false;
        OnGameThread([&] { ok = pred(); });
        return ok;
    });
}

// Waits for the other peer's signal `name`; `out` receives its line.
bool AwaitPeer(const char* name, std::string& out, int seconds = 240);
bool AwaitPeer(const char* name, int seconds = 240);

// The spawners whose births the drill takes.
enum class Spawner : uint8_t { None, Cone, Hole, Eyes };

// One birth a spawner began: the product's class, the place it was begun at, and the finished actor when one was made.
struct Roll {
    std::wstring cls;
    ue_wrap::FVector at{};
    ue_wrap::CachedObjRef actor;
};

// Hooks the spawn's begin and finish. Install once this peer's world is up, so the begin hook wraps any earlier one and
// sees a birth another hook refuses.
bool InstallInstrument();
// Ticks the spawner's own ReceiveTick until the instrument has a birth of its. False when a peer stopped, or, as
// INVALID, when the world holds no such spawner or it bore nothing.
bool TakeRoll(Spawner which, Roll& out);
// One batch of those ticks on this game-thread task: true when the instrument saw a birth begun. `present` is false
// when this world holds no such spawner. Game thread.
bool TickForRoll(Spawner which, Roll& out, bool& present);

std::string Narrow(const std::wstring& w);  // a class name, ASCII both ways
std::wstring Widen(const std::string& s);
float LifeSpanLeft(void* actor);  // seconds left, 0 for one that lives for ever, -1 when it could not be asked

float Flat(const ue_wrap::FVector& a, const ue_wrap::FVector& b);
std::string Text(const ue_wrap::FVector& v);  // "x y z", as a signal carries a place
void* LocalPawn();
// The holes standing within 150 cm of `at`. Game thread.
size_t HolesNear(const ue_wrap::FVector& at);
// The live actors of exactly the class `cls` within 150 cm flat of `at`; a prop_C only under the row name the cone
// spawner gives it, so litter of the plain prop class is not counted. Game thread.
void DropsNear(const std::wstring& cls, const ue_wrap::FVector& at, std::vector<void*>& out);

// The eyes arm, both roles.
bool EyesArm();
// Sets this host's clock to a night from the day the eye ticker asks for.
void SetEyeNight();
// This peer's ticker bears an eye, the lane records it, and `mark` carries its owner and number to the other peer.
bool OwnEye(const char* mark, Roll& eye);
// Waits for `mark` and reads the owner and number it carries.
bool AwaitEyes(const char* mark, int& slot, uint16_t& seq);
// The copy arm, both roles: the host owns an eye and looks away, the client looks at its copy.
bool CopyArm();
// The judge arm, both roles: the client's forged intents.
bool JudgeArm();
// The mid-join arm: the client's roll before its world is announced, then both roles.
bool EarlyRollLeg();
bool JoinArm();

}  // namespace harness::autotest::spawner_roll
