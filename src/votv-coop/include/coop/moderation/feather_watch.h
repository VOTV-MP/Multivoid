// coop/moderation/feather_watch.h -- the host notices a player who dupes feathers with a bird's nest, and owes them lightning.
//
// A nest rolls its feathers anew each time it is put into the world, so the dupe is one player pocketing it and laying it out
// over and over. Only the laying out is counted, where it already passes: a guest's drop as the host accepts it
// (coop/props/prop_drop_intent), the host's own at the return of the game's drop. Nothing is polled and no object is looked
// for. More than kFree nests by one player inside kWindowMs is the dupe: they are owed what the host's button owes
// (coop/moderation/lightning_verdict), never more than that at once, are told why in a line, and are counted anew. The host is
// a player like the others. The rule is the host's row world.feather_lightning, on by default. The nest itself is left alone.

#pragma once

#include "l10n/mark.h"

#include <array>
#include <cstdint>

namespace coop::net { class Session; }

namespace coop::feather_watch {

inline constexpr int      kFree = 5;                 // nests laid out inside the window that are nobody's business
inline constexpr uint64_t kWindowMs = 10 * 60'000;

// The line the player reads, in their own language (coop/commands/command_sync, Worded).
inline constexpr const char* kWhy = L10N_MARK("Duping is forbidden!");

// One player's latest nests, oldest first. Pure.
struct Laid {
    std::array<uint64_t, kFree> at{};
    int n = 0;
};

// A nest laid out at `now`: true when it is one too many, and the count is empty again.
bool TooMany(Laid& laid, uint64_t now);

// The subscription and the watches, once; the session is stored. Safe to call every load tick. Game thread.
void Install(coop::net::Session* session);

void OnDisconnect();

// The un-gated selftest of TooMany, once per process.
bool RunSelftest();

}  // namespace coop::feather_watch
