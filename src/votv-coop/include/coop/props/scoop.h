// coop/props/scoop.h -- a shovel's or a rake's scoop of a trash pile, and its dig at a murder kerfur's grave, are the
// host's. Game thread.
//
// A client's actorChipPile_C::turnIntoScrap, which mints the pile's scrap and destroys the pile, is cancelled and asked
// of the host (ScoopAsk: the pile's element id, kInvalidId for a pile with none, and its place). The host judges the ask
// (the sender alive and in its world, a shovel or a rake in its hand, a live pile in its reach; an element that is gone
// is refused, never replaced by a neighbour) and runs turnIntoScrap on its own copy, so the scrap and the pile's end
// cross as props. The sender alone hears the dig sound, or the game's use_deny cue for a refusal it could not foresee.
//
// A client's dig at a grave is cancelled by coop/world/murderfur_grave and asked here with the grave's fixture number.
// The host judges it as a scoop, refuses a grave dug through, holds a dig that follows the sender's last too closely,
// and runs the grave's own digOut. Its step crosses by coop/world/ambient_fixture_sync.

#pragma once

#include "ue_wrap/core/types.h"

#include <cstdint>

namespace coop::net {
class Session;
struct ScoopAskPayload;
}  // namespace coop::net

namespace coop::scoop {

void Install(coop::net::Session* session);

// The watch, retried until registered; on the host, one queued ask a sender is judged. Game thread, once a tick.
void Tick();

// HOST: one client's ask, from the dispatch. Queued; a full queue or a place that is not a number refuses it.
void OnAsk(uint8_t senderSlot, const coop::net::ScoopAskPayload& p);

// CLIENT: ask the host to dig its grave `number`, which stands at `place`.
void AskGrave(uint32_t number, const ue_wrap::FVector& place);

void OnDisconnect();

// Test hook of coop/dev/chipscrap_kind_drill: the pile the host would give an ask with no element at this place (the
// nearest within reach, over the pile classes), or null. Game thread.
void* DebugResolvePlace(float x, float y, float z);

// Why the host refused an ask: each reason is counted under its own name.
enum class Why : uint8_t {
    BadPlace, QueueFull, NotWorldReady, Dead, SeamsRefused, NoPile, OutOfReach, NoTarget, NoTool, DevRefuse, NotRun,
    NoGrave, Finished, kCount
};
const char* WhyName(Why w);

// What this peer has done with scoops and grave digs since the process began, for the pile drill
// (coop/dev/chipscrap_drill): `asked`, the ones a client cancelled and sent; `ran`, the host's runs for a client;
// `refused`, the host's refusals of any kind, and `refusedBy` each under its reason.
struct Counts {
    uint32_t asked = 0;
    uint32_t ran = 0;
    uint32_t refused = 0;
    uint32_t refusedBy[static_cast<int>(Why::kCount)] = {};
};
Counts GetCounts();

}  // namespace coop::scoop
