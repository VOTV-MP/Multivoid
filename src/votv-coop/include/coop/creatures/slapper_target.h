// coop/creatures/slapper_target.h -- a slapper hunts the player whose deed brought it (HOST).
//
// A slapper (arirSlapper_C) answers a deed: a thing with a summoner component carried off its place, a notepad used, a
// crate's alarm set off. Its graph reads "the player" as player 0. The host knows whose deed it was: the living player
// nearest the carried thing, or the slot whose act the host runs, else itself. It records the slot at the birth, and a
// guest's slapper reads that guest's puppet through coop/creatures/served_player, as does the sub-pawn that walks its
// route. A slapper born of no deed (the spawn menu's, the fuelling Ariral's) gets no record and meets whoever it can.
// The summoner's tick, which bears only near the camera it reads, reads a guest's puppet when the host is far. The
// thing goes back by that tick or by the slapper's `finished`; the host streams the move, so it goes back on every
// screen. A leaver's slapper walks off. Whom it robs and punches is coop/creatures/follower_host's, which asks
// Hunted(). Game thread.

#pragma once

#include "coop/session/disconnect_edge.h"

#include <cstdint>
#include <optional>

namespace coop::net { class Session; }

namespace coop::slapper_target {

// The slot whose act the host runs now; nested, the inner one holds and the outer returns. A slapper born under one,
// and by no summoner's tick, hunts that slot.
class DeedScope {
public:
    explicit DeedScope(uint8_t slot);
    ~DeedScope();
    DeedScope(const DeedScope&) = delete;
    DeedScope& operator=(const DeedScope&) = delete;

private:
    int outer_;
};

// Store the session and register the watches (the summoner's tick, the slapper's finish, the follower's playerSwing),
// once. After served_player::Install. Game thread.
void Install(coop::net::Session* session);

// HOST: a slapper of a shared birth was born on `srcObj`'s run: a deed's slot is recorded, and a guest's is served.
void OnBorn(void* slapper, void* srcObj);

// HOST: a guest's slapper or its sub-pawn not served its slot is served again; dead records go. Every pump tick.
void Tick();

// A peer left: its slappers walk off. Before served_player::OnPeerLeft.
void OnPeerLeft(uint8_t slot);

// A session's end: every record goes. LastPeerLeft: the session and the host's slappers' records stay.
void OnDisconnect(coop::subsystems::DisconnectEdge edge);

// HOST: the slot `slapper` hunts; none when there is no record of it.
std::optional<uint8_t> Hunted(void* slapper);

}  // namespace coop::slapper_target
