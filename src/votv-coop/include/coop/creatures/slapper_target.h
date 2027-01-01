// coop/creatures/slapper_target.h -- a slapper hunts the player whose deed brought it (HOST).
//
// A slapper (arirSlapper_C) answers a deed: a thing with a summoner component carried off its place, a notepad used, a
// crate's alarm set off. Its graph reads "the player" as player 0. The host knows whose deed it was: the living player
// nearest the carried thing, or the slot whose act the host runs, else itself. It records the slot at the birth, and a
// guest's slapper reads that guest's puppet through coop/creatures/served_player, as does the sub-pawn that walks its
// route. The summoner's tick, which bears only near the camera it reads, reads a guest's puppet when the host is far.
// A leaver's slapper walks off. Whom it robs and punches is coop/creatures/follower_host's, which asks Hunted().
// Game thread.

#pragma once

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

// Store the session and register the watches (the summoner's tick, the follower's playerSwing), once. After
// served_player::Install. Game thread.
void Install(coop::net::Session* session);

// HOST: a slapper of a shared birth was born on `srcObj`'s run: its slot is recorded, and a guest's is served.
void OnBorn(void* slapper, void* srcObj);

// HOST: a guest's slapper or its sub-pawn not served its slot is served again; dead records go. Every pump tick.
void Tick();

// A peer left: its slappers walk off. Before served_player::OnPeerLeft.
void OnPeerLeft(uint8_t slot);

// Session end: every record goes.
void OnDisconnect();

// HOST: the slot `slapper` hunts; none when there is no record of it.
std::optional<uint8_t> Hunted(void* slapper);

}  // namespace coop::slapper_target
