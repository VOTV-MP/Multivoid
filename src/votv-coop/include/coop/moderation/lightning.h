// coop/moderation/lightning.h -- /lightning: the host strikes a player with the game's own lightning, once or up to ten
// times.
//
// A run is the strikes one order asked for. The first falls at once and the rest from Tick, one every kPaceMs, each where
// the player stands then; a strike of the host's world is shown to every client as any other is
// (coop/world/weather_lightning). A run stands for one pace after its last strike, so single strikes ordered one after
// another keep the pace too. It ends, its rest dropped, when the player leaves or the slot changes hands, dies,
// is on another map, the cheats are switched off, a strike cannot be made, or the session ends. One run a player: a
// second order while one runs is Busy. A strike is a moment and not a state: who joins during a run sees the strikes that
// fall after, and nothing is owed. A run has no target but a guest, so a host alone runs none. Host only, game thread.

#pragma once

#include "coop/moderation/moderation.h"

#include <cstdint>

namespace coop::moderation::lightning {

inline constexpr int      kMost = 10;        // strikes in one order
inline constexpr uint64_t kPaceMs = 1500;    // between two strikes of a run

enum class Result : uint8_t { Started, NoSession, Gone, Joining, NotHere, NotAlive, Busy, NoStrike };

// The first strike at `target` now and `count` - 1 more from Tick. `count` is 1 to kMost: the caller judges it.
Result Start(const PlayerToken& target, int count);

// The strikes that have come due, and the runs that end. One compare while none runs.
void Tick();

// The session ended, or the last guest left: every run ends with its line.
void OnDisconnect();

// [dev] what coop/dev/lightning_drill reads. Game thread.
namespace dev {
struct Ended {
    uint32_t runs = 0;    // the runs that have ended
    int      struck = 0;  // the strikes the last of them made
};
Ended LastEnded();
}  // namespace dev

}  // namespace coop::moderation::lightning
