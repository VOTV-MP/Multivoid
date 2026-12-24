// coop/props/pack_handover.h -- a backpack a guest puts on reaches it through its stored profile. The host writes the
// pack into that profile and ends the prop for everybody; news of it comes to the guest on the profile stream
// (coop/items/player_profile_stream), and the guest files the pack into its own world. Game thread.
#pragma once

namespace coop::net {
class Session;
}

namespace coop::props::pack_handover {

// Registers what a guest does with the news and what it adds to the profiles it sends.
void Install(coop::net::Session* session);

// Guest: the next try at filing a pack held in memory; a flag test when none is held.
void Tick();

// The session ended: a pack held or kept goes with it.
void OnDisconnect();

}  // namespace coop::props::pack_handover
