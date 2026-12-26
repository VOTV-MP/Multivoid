// coop/dev/rows_drill_fur_internal.h -- what the murder kerfur's steps of the creature rows' drill share (src-local):
// its classes, what a machine reads of its own kerfur, its spike over a window of readings, the grave stood and dug,
// the achievement watch, and the host's reading of the kerfur's attacks. Defined in rows_drill_fur.cpp. See
// coop/dev/rows_drill.h.

#pragma once

#include "rows_drill_internal.h"  // what the halves share (src-local)

#include "ue_wrap/core/cached_obj_ref.h"

#include <cstdint>
#include <sstream>
#include <string>
#include <vector>

namespace coop::dev::rows_drill::detail::fur {

inline constexpr wchar_t kFurCls[] = L"murderKerfur_C";
inline constexpr wchar_t kDigCls[] = L"murderKerfuroDig_C";
inline constexpr wchar_t kDigPath[] = L"/Game/objects/murderKerfuroDig.murderKerfuroDig_C";
inline constexpr wchar_t kHoleCls[] = L"prop_C";  // the dug-through grave's hole is a prop of this list_props name
inline constexpr wchar_t kHoleItem[] = L"dirthole";
inline constexpr int kDigSteps = 7;  // the step whose tick bears the kerfur

// What this machine has of its murder kerfur: how many live here, and the first one's fields. Game thread.
struct Kerfur {
    int   count = 0;
    bool  active = false;     // false while it rises and while it is stunned
    bool  attacking = false;  // `anim`
    bool  hunting = false;    // `targetPlayer`
    int   stage = -1;
    float health = -1.f;  // physicsImpact.health
};
void*  One();  // the first live murder kerfur here, or null. Game thread
Kerfur Read();

// The spike at its longest over the readings taken, and where it pointed then: the longest is the `Billboard`'s own
// scale up its axis, the aim the `Arrow`'s relative turn.
struct Spike {
    float top = 0.f, yaw = 0.f, pitch = 0.f;
    void Take(void* kerfur);  // game thread
};

void*    StandGrave(void* ahead);  // a grave 12 m ahead of the actor `ahead`, or null. Game thread
bool     Dig(void* grave);         // one `digOut` of the grave. Game thread
uint32_t Holes();                  // the dirt holes here. Game thread
// The grave dug `kDigSteps` times, each dig with frames after it. False, and said, when one did not run. `lastStep`,
// when given, is the step the last dig left, read in the call's own task.
bool DigThrough(const ue_wrap::CachedObjRef& grave, int* lastStep);

// `progressAchievement` watched and cancelled on this machine while the drill runs, proven live by a name the game has
// no row for. False when the watch is not live. Game thread.
bool HoldAchievements();
void ReleaseAchievements();

// ---- the host's reading of the kerfur ----

// An attack starts at the rising edge of the kerfur's `anim`.
struct Attack {
    uint64_t at = 0;
    int      slot = -1;  // whom it hunted
    uint32_t refused = 0, delivered = 0;  // the host's hits on puppets refused and sent, before this attack's
    float    hostCm = -1.f, guestCm = -1.f;
    bool     hurtHost = false;
    Spike    spike;  // over the attack and until the next
};

void Forget();    // the attacks read so far, and the host heals no more. Game thread
void HealHost();  // from now on the host heals after each reading. Game thread
void Sample();    // one reading of the kerfur and the host's player. Game thread
const std::vector<Attack>& Attacks();  // game thread

// `pred` after each reading until it holds; false, and said, when what it waits for never came.
template <class Pred>
bool Wait(const char* what, int seconds, Pred pred) {
    if (TU::Poll(what, seconds, [&] {
            Sample();
            return pred();
        }))
        return true;
    TU::Invalid("%hs never came", what);
    return false;
}

// The guest's answer to `command`, the host reading on while it is awaited. False once a verdict is said.
bool Ask(const std::string& command, int seconds, std::string& text);
// The first two attacks that began after `since`, once the second has begun.
bool TwoAttacks(uint64_t since, Attack& first, Attack& second);
bool Move(void* (*of)(), float cm);  // the kerfur alone moved to `cm` aside of the actor `of` answers

}  // namespace coop::dev::rows_drill::detail::fur
