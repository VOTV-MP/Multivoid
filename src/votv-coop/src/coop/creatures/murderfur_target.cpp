// coop/creatures/murderfur_target.cpp -- see coop/creatures/murderfur_target.h.

#include "coop/creatures/murderfur_target.h"

#include "coop/player/players_registry.h"

namespace coop::murderfur_target {
namespace {

static_assert(kHostSlot == coop::players::kPeerIdHost, "the rule's host slot is the registry's");

bool Has(const PlayerView* v) { return v && v->alive && v->distanceCm >= 0.f; }

const PlayerView* ViewOf(const PlayerView* players, size_t n, uint8_t slot) {
    for (size_t i = 0; i < n; ++i)
        if (players[i].slot == slot) return &players[i];
    return nullptr;
}

// The nearest player the stage lets the kerfur take: one it sees, or from the chase stage any it can have. Else null.
const PlayerView* Nearest(int stage, const PlayerView* players, size_t n) {
    const PlayerView* best = nullptr;
    for (size_t i = 0; i < n; ++i) {
        const PlayerView& v = players[i];
        if (!(stage >= kChaseStage ? Has(&v) : Sees(v, stage))) continue;
        if (best && v.distanceCm >= best->distanceCm) continue;
        best = &v;
    }
    return best;
}

}  // namespace

bool Sees(const PlayerView& v, int stage) {
    if (!Has(&v) || v.distanceCm > (stage >= 1 ? kLaterSightCm : kSightCm)) return false;
    return stage != 0 || v.clearLine;
}

// MTA's syncer is kept while it stays near and chosen again only when lost
// (reference/mtasa-blue/Server/mods/deathmatch/logic/CPedSync.cpp:106-139); Source chooses a new enemy when the old one
// is lost from sight or a threat is nearer (reference/source-sdk-2013/src/game/server/ai_basenpc.cpp:10144-10204). The
// kerfur takes the first: a nearer player does not take it over, the touch of its attack sphere does
// (coop/creatures/murderfur_hunt).
Choice Decide(const Hunt& now, int stage, const PlayerView* players, size_t n) {
    Reason why = Reason::Seen;
    if (now.target != kNoTarget) {
        const PlayerView* const current = ViewOf(players, n, now.target);
        if (!Has(current)) {
            why = Reason::Gone;
        } else if (stage >= kChaseStage) {
            return {Hunt{now.target, 0}, Reason::Kept};
        } else {
            const int unseen = Sees(*current, stage) ? 0 : now.unseen + 1;
            if (unseen < kLooksToLose) return {Hunt{now.target, static_cast<uint8_t>(unseen)}, Reason::Kept};
            why = Reason::Lost;
        }
    }
    if (const PlayerView* const next = Nearest(stage, players, n)) {
        if (why == Reason::Seen && !Sees(*next, stage)) why = Reason::Nearest;
        return {Hunt{next->slot, 0}, why};
    }
    return {Hunt{}, now.target == kNoTarget ? Reason::Kept : why};
}

}  // namespace coop::murderfur_target
