// coop/shots/shot_copies.h -- the show copies of shot actors: the rocket, the crossbow's bolt and its zeus bolt, held by
// (shooter slot, shot number). A copy is a mirror spawn marked before it finishes, so no prop lane takes it for a world
// prop; its tick, physics and collision go off right after, and one that does not turn off is destroyed at once. An RPG
// copy is moved by its shooter's poses (shot_show_rpg.cpp); the others fly the launch aim or the bolt's fall here, tracing
// ahead to stop at a strike. A copy ends on SPENT, at its row's life, when evicted or gone, and an RPG copy after 5 s with
// no pose. The kinematic red (shots_show_kinematic_off) leaves a copy's own Blueprint running and watches it tick.
// It knows neither the cues nor the show above it. Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
struct ShotCuePayload;
}  // namespace coop::net
namespace coop::shots {
struct Row;
}  // namespace coop::shots

namespace coop::shots::copies {

extern const char* const kWhyGone;
extern const char* const kWhyEnd;

bool KinematicOff();
// The copy's tick, physics and collision off; the step that did not take, or null.
const char* TurnOff(void* actor);
// A copy not made: counted, said for the first lines. Returns false.
bool Failed(const net::ShotCuePayload& p, const wchar_t* name, const char* step);
bool Spawn(const net::ShotCuePayload& p, const Row& row);
// The slot's RPG copy of `seq`; `held` says whether a copy is held for it at all (its actor may be gone).
void* RpgActor(uint8_t slot, uint16_t seq, bool* held = nullptr);
void Posed(uint8_t slot, uint16_t seq);  // a pose or a replay came for that copy
void EndRpg(uint8_t slot, uint16_t seq, const char* why);
void EndRpgOf(int slot, const char* why);
bool EndBySpent(uint8_t slot, uint16_t seq);
// Whether the slot's shot `seq` had a copy that ended in the last 10 s.
bool EndedRecently(uint8_t slot, uint16_t seq);

// Move the copies, end the ones past their life, struck or gone. Cheap while none is held; every tick, after the RPG's poses
// (rpg_sync.h), so a copy whose poses waited out a long frame is not taken for a silent one.
void Tick();

// Whether `actor` is one of these copies, held now. The censuses and the join sweep ask it to leave a copy alone.
bool IsCopy(void* actor);

// A new world: the copies belong to the world that ended.
void OnWorldChange();
void OnDisconnect();

}  // namespace coop::shots::copies
