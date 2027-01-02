// coop/dev/hole_drill_detail.h -- what hole_drill.cpp and its other arms (hole_drill_arms.cpp) share: the words over the
// drill marker, the step machine, and what both ask of the world. Game thread.

#pragma once

#include "coop/session/rig_verdict.h"
#include "ue_wrap/core/types.h"

#include <cstdint>
#include <vector>

namespace coop::net { class Session; }

namespace coop::dev::hole_drill::detail {

inline constexpr const char* kTag = "hole";
enum class Arm : uint8_t { Off, Open, Join, Hunt, Walk, Plain, Hide, Two };

// A token is a word in the top byte and its value below it.
// Host to slot 1: kParts with the host's parts (Parts), kWalk once the Igetis's montage is over, kStruck once a hit was sent.
// Slot 1 to the host: kSame with the parts it has, kNot with what is wrong (kWhat), kWalked, kHurt, kBoxed once its own
// controller's box met it, and kPlayed with where its walk stands, in tenths of a second, or kOver.
// In the arm `two` the host speaks to slots 1 and 2, and a guest's word carries its slot over kSlotShift. The host then
// tells where the three were sent, nine kStandAt words (x, y, z of slots 0, 1 and 2, cm over kStandZero), and a guest
// that has the other two there says kSees.
inline constexpr uint32_t kEnded = 1, kParts = 2, kWalk = 3, kStruck = 4, kSame = 5, kNot = 6, kWalked = 7, kHurt = 8,
                          kPlayed = 9, kBoxed = 10, kSees = 11, kStandAt = 12;
inline constexpr uint32_t kSlotShift = 20, kValueMask = (1u << kSlotShift) - 1;
inline constexpr int32_t kStandZero = 1 << 23;
inline constexpr uint32_t kOver = 99999, kNoWalk = 8, kNotSeen = 9;   // kNoWalk and kNotSeen are kWhat's rows
inline constexpr const char* kWhat[] = {"its parts are not the host's", "its guards ran a brain of their own",
                                        "its Igetis did not go to the device", "its Igetis threw a capsule of its own",
                                        "no shot was fired there", "no guard of its aimed at it",
                                        "a copy's own shot hurt it", "it took no hit",
                                        "it did not play the Igetis's walk",
                                        "it does not see another player in the bottom room"};
inline constexpr uint64_t kBoundMs = 240000;
inline constexpr uint64_t kSteadyMs = 6000;
inline constexpr uint32_t kSighted = 5, kInReach = 400;   // so many chances and not one taken is a FAIL
inline constexpr uint32_t kHits = 4;       // a stray shot can cross a body: so many are aim
inline constexpr uint32_t kShots = 800;

// The step each of the other arms begins at: the host's in HostArm, a guest's in GuestArm.
inline constexpr int kArmSteps = 50, kHideStep = 50, kTwoStep = 60, kGuestStep = 70;

extern bool g_ended;
extern int g_step;

Arm CurrentArm();
void Go(int step);
bool Past(uint64_t ms);
void Say(uint32_t word, uint32_t value = 0);
std::vector<uint32_t> Heard(uint32_t word);
int Live(const wchar_t* cls, void** out, int cap);
void* First(const wchar_t* cls);
// The live object at the property `name` of `obj`; null when there is none.
void* Field(void* obj, const wchar_t* name);
bool PlaceOf(const wchar_t* cls, ue_wrap::FVector& at);
// The host's own move: the game's teleport, keeping its turn.
bool MoveHost(void* me, const ue_wrap::FVector& at);
bool GuestIn(coop::net::Session& s, int slot = 1);
// While the step waits: INVALID past the bound.
void Wait(const char* what);

template <class... A>
void End(coop::rig_verdict::Outcome o, const char* fmt, A... args) {
    coop::rig_verdict::Say(kTag, o, fmt, args...);
    if (CurrentArm() != Arm::Plain) Say(kEnded);
    g_ended = true;
}

// The steps from kArmSteps on, in hole_drill_arms.cpp.
void HostArm(coop::net::Session& s, void* me);
void GuestArm();

}  // namespace coop::dev::hole_drill::detail
