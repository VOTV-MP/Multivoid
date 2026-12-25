// coop/dev/drill_creature_stage.h -- [dev] what a two-peer creature drill stages over coop/dev/drill_turns: both
// players stood ready and guarded, a low sun, a creature raised with its element, and the guest's axe striking it.
// Src-local, for the drills of what creatures show. Every wait ends on an event; a bound only says INVALID.

#pragma once

#include "ue_wrap/core/types.h"

#include <string>

namespace coop::dev::drill_stage {

inline constexpr float kMeleeCm = 300.f;   // creature_hit_drill's reach
inline constexpr float kRangedCm = 600.f;  // octa_drill's near spawn, inside the Octa's sphere
inline constexpr wchar_t kStuckTimer[] = L"timer_checkForStuck";
inline constexpr wchar_t kAxeItem[] = L"axe";

void* Puppet();                           // on the host, the guest's puppet, or null
bool Frames(int n);                       // waits for n presented frames; the drill has started frame_gaps
bool GuestReady();                        // on the guest: its player stands and its join is done. Game thread
void* MirrorOf(const std::wstring& cls);  // on the guest, the mirror of `cls` nearest this player. Game thread

// The guest's turns every creature drill takes: `guard`, `unguard`, `axe`, `swing <cls>`, `backswing <cls>` (looking
// away); empty for any other command.
std::string GuestCommand(const std::string& command);

// This machine's player held invincible (startInvinc), or put back. False when the hold does not stand. Game thread.
bool GuardSelf(bool on);

bool HostUp();      // the host's player in a settled world, or a verdict is said
bool GuestAlive();  // the guest ready in the world and saying hello, or a verdict is said
bool Night();       // a time of day with the sun low, or a verdict is said

// Game thread: the place `cm` from `of`, `turn` degrees off its front, on the NavMesh where one is near. False when `of`
// cannot be read.
bool PlaceAhead(void* of, float cm, ue_wrap::FVector& out, float turn = 0.f);

// Game thread: `cls`, loaded from `path`, stood at `want` on the host. `beforeFinish`, when given, runs on the begun
// actor before its BeginPlay, `spawned` between the spawn and the drain that enrols it. `actor` is the body when one
// was spawned; true when it has its element too.
bool StandAt(const wchar_t* cls, const wchar_t* path, const ue_wrap::FVector& want, void*& actor,
             void (*spawned)(void* actor) = nullptr, void (*beforeFinish)(void* actor) = nullptr);

// One hit of the guest's axe on its mirror of `cls` that the host applied; false, and said, when none was.
bool Strike(const wchar_t* cls, const char* what);

}  // namespace coop::dev::drill_stage
