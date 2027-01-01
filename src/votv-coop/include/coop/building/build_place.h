// coop/building/build_place.h -- a guest places walls, nails and ceiling stars: its own tool runs on its machine, and the
// piece the tool would make there is asked of the host, which makes it (ReliableKind::BuildPlaceAsk, answered by
// BuildPlaceRefused alone when the host makes none).
//
// GUEST: the wall builder's addWall, and the nailNail or attach of a nail the guest's own tool has just spawned, are cancelled
// at the script gate. The ask names the verb, the place, and for a nail which of the family's nails it is; the guest's nail ends
// at the next task of the game thread with no loose nail left. A nail another actor makes (alienJump_C, hillRollerSpawner_C)
// is told by the calling object and runs as it did. A star spawner's click is asked with the place its look gives.
// HOST: judges the sender (living, in reach, the tool in its hand now or within kToolMemoryMs: a nailgun's nail is asked when
// it lands, a hand nail ends as it is used) and makes the piece as the tool does, from the default object of the tool's class,
// a hand nail's kind being that tool's own. The piece then reaches every peer as any of the host's (building_birth).
// MTA's server creates the projectile and the object a client asks for, within a range of that player (CGame.cpp:2529-2563).
// A refused hand, gun or hammer nail comes back to the guest as one item of the class the ask named. A malformed ask is
// unanswered. Which nail a nailgun or a hammer spends is the guest's word, one of the game's nail classes. Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct BuildPlaceAskPayload;
struct BuildPlaceRefusedPayload;
}  // namespace coop::net

namespace coop::build_place {

void Install(coop::net::Session* session);
void Tick();   // the host serves the queued asks

// HOST: `slot` holds a building tool of class `base` (or a subclass of it) now, or held one a moment ago: the one window an ask
// made with a tool is judged by, the wall family's too (coop/building/wall_act). Game thread.
bool HeldLately(uint8_t slot, const wchar_t* base);

void OnAsk(int senderSlot, const coop::net::BuildPlaceAskPayload& p);      // HOST
void OnRefused(const coop::net::BuildPlaceRefusedPayload& p);              // CLIENT

void OnSessionEnd();

// [dev] The build place drill's counts, and its reds (config row build_place_red).
namespace dev {
struct Counts {
    uint32_t asked = 0;      // the guest's asks sent
    uint32_t made = 0;       // the host's pieces made for guests
    uint32_t refused = 0;    // the host's refusals
    uint8_t  reason = 0;     // the last refusal's BuildPlaceReason: the host's own, or the one a guest was told
};
Counts Read();
enum class Red : uint8_t { Off, AskOff, ToolOff, ReachOff, HeldOff, PushOff, MemoryOff, DropScopeOff, DismantleOff, SurfaceOff };
bool RedIs(Red red);
}  // namespace dev

}  // namespace coop::build_place
