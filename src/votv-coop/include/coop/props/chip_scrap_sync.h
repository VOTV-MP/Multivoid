// coop/props/chip_scrap_sync.h -- a shovel's or a rake's scoop of a trash pile is the host's.
//
// The shovel's dig (mainPlayer_C's montage notify) and the rake run the pile's own actorChipPile_C::turnIntoScrap, which
// mints the pile's scrap (a prop) and destroys the pile. A client ran it on its own copy alone: it saw the scrap and
// the pile gone, and every other player kept the pile. CLIENT: its turnIntoScrap is cancelled and asked of the host
// (ChipScrapAsk: the pile's element id, kInvalidId for a pile with none, and its place). HOST: the ask is queued per
// sender and judged (the sender alive and in its world, holding a shovel or a rake, in reach of a live pile; an element
// that is gone is refused, never replaced by a neighbour) and the pile's turnIntoScrap runs on its own copy, inside the
// sender's requester-feedback scope, so the dig sound the body plays (a 2D cue, the digger's own) is heard by the sender
// and not by the host. A refusal the sender could not foresee (no pile, out of reach, no tool) is answered with the
// game's own use_deny cue, through the same scope. The scrap and the pile's end cross as props. Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct ChipScrapAskPayload;
}  // namespace coop::net

namespace coop::chip_scrap_sync {

void Install(coop::net::Session* session);

// The watch, retried until registered; on the host, one queued ask a sender is judged. Game thread, once a tick.
void Tick();

// HOST: one client's ask, from the dispatch. Queued; a full queue or a place that is not a number refuses it.
void OnAsk(uint8_t senderSlot, const coop::net::ChipScrapAskPayload& p);

void OnDisconnect();

// Test hook of coop/dev/chipscrap_kind_drill: the pile the host would give an ask with no element at this place (the
// nearest within reach, over the pile classes), or null. Game thread.
void* DebugResolvePlace(float x, float y, float z);

// Why the host refused an ask: each reason is counted under its own name.
enum class Why : uint8_t {
    BadPlace, QueueFull, NotWorldReady, Dead, SeamsRefused, NoPile, OutOfReach, NoTarget, NoTool, DevRefuse, NotRun, kCount
};
const char* WhyName(Why w);

// What this peer has done with scoops since the process began, for the pile drill (coop/dev/chipscrap_drill): `asked`,
// the scoops a client cancelled and sent; `ran`, the host's turnIntoScrap runs for a client; `refused`, the host's
// refusals of any kind, and `refusedBy` each under its reason.
struct Counts {
    uint32_t asked = 0;
    uint32_t ran = 0;
    uint32_t refused = 0;
    uint32_t refusedBy[static_cast<int>(Why::kCount)] = {};
};
Counts GetCounts();

}  // namespace coop::chip_scrap_sync
