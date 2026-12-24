// coop/props/pack_handover.h -- a backpack a guest puts on reaches it through its stored profile. The guest's equip() on
// a shared pack is not run: the host is asked (the Equip family of the container act); where the game would only say no
// (no free slot, or a pack worn), equip() runs as the game wrote it. On a grant the host writes the pack
// into that profile and ends the prop for everybody, news of it comes to the guest on the profile stream
// (coop/items/player_profile_stream), and the guest files the pack into its own world. MTA removes a pickup and then
// gives, host authored (reference/mtasa-blue/Server/mods/deathmatch/logic/CPickup.cpp). Game thread.
#pragma once

#include "coop/net/protocol.h"

#include <cstdint>

namespace coop::net {
class Session;
}

namespace coop::props::pack_handover {

// Registers the watch on a backpack's equip(), what a guest does with the news and what it adds to the profiles it sends.
void Install(coop::net::Session* session);

// Guest: the next try at filing a pack held in memory; a flag test when none is held.
void Tick();

// Guest: the host granted the ask. Only the dev row pack_hold_profile acts on it: the last profile sent before the ask
// goes once more, and 'pack_handover: held profile answered' follows when the host has taken it.
void OnGranted();

// The session ended: a pack held or kept goes with it.
void OnDisconnect();

// ---- host: the judge's terms for a guest's ask (coop/props/container_act_host) ----

// Whether the ask for the pack `eid` waits: a hold or a slot's reservation stands on it, a record is still owed back
// into it, or its contents have not arrived.
bool Waits(uint32_t eid);

// Whether `eid` names a backpack.
bool IsPack(uint32_t eid);

// The end of one judged ask, before its reply goes. On a grant the pack is written into the sender's stored profile, its
// news is sent and the prop is ended, all in this call. True when a step could not be taken and `reply`, a grant, was
// turned into a refusal.
bool Judged(uint8_t slot, uint32_t eid, coop::net::ContainerActReplyPayload& reply);

}  // namespace coop::props::pack_handover
