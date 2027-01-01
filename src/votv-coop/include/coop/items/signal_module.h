// coop/items/signal_module.h -- the signal module: an item of ours (coop/items/item_tables) that carries the walkie-talkies' radio
// from a coordinate tower. It is one of the game's wall signs, the plain prop_wallsign_C, so a player hangs it as any sign: held
// against a surface it sticks there, a grab takes it off, and the save, a joiner's snapshot and every peer's copy carry it stuck
// (coop/props/prop_stick_sync). Hung anywhere on the top platform of one of the three towers it works while that tower does: the
// tower's own fuses and puzzle are what breaks it. One a tower is enough; a second adds nothing.
//
// Each peer reads it from its own copy of the world, as it reads the radio tower. What it gives the radio is
// coop/voice/radio_signal. The mesh and the lamp are assets/paks/signal_module.pak. Game thread.

#pragma once

#include "ue_wrap/core/types.h"

namespace coop::signal_module {

// Boot, and every frame after until the tables have the rows.
void Install();
bool Installed();
// The item's words again, in the language now chosen.
void OnLanguageChanged();

struct Place { float x = 0, y = 0; };
inline constexpr int kTowers = 3;

// The towers whose module works, into `out`; how many. Walks the wall signs and the towers, and lights each module's lamp: green
// where it works, red elsewhere. For a caller that asks about once a second.
int Working(Place (&out)[kTowers]);

// [dev] Where on a tower's platform a module may be put: over its floor, `tower` being the actor.
bool PlatformOf(void* tower, ue_wrap::FVector& out);

}  // namespace coop::signal_module
