// coop/props/pack_handover.h -- a backpack a guest puts on reaches it through its stored profile. The guest's equip() on
// a shared pack is not run: the host is asked (the Equip family of the container act); where the game would only say no
// (no free slot, or a pack worn), equip() runs as the game wrote it. On a grant the host writes the pack
// into that profile and ends the prop for everybody, news of it comes to the guest on the profile stream
// (coop/items/player_profile_stream), and the guest files the pack into its own world. MTA removes a pickup and then
// gives, host authored (reference/mtasa-blue/Server/mods/deathmatch/logic/CPickup.cpp). Game thread.
#pragma once

namespace coop::net {
class Session;
}

namespace coop::props::pack_handover {

// Registers the watch on a backpack's equip(), the Equip family with the two halves of the container act
// (coop/props/container_act_request, container_act_host), what a guest does with the news and what it adds to the profiles
// it sends.
void Install(coop::net::Session* session);

// Guest: the next try at filing a pack held in memory; a flag test when none is held.
void Tick();

// The session ended: a pack held or kept goes with it.
void OnDisconnect();

}  // namespace coop::props::pack_handover
