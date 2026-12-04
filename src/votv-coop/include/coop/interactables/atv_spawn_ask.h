// coop/interactables/atv_spawn_ask.h -- a client's spawn-menu ATV is the host's to make.
//
// The spawn menu's ATV row spawns an ATV_C on the machine of the player who took it. On a client that ATV would stay
// there: the ATV lane announces the host's ATVs only, so the other players never saw it (Trello: ATV visibility
// desync). The menu's spawn reaches mainGamemode_C::spawnPropThroughGamemode(prop, transform, amount), and its script-gate
// PRE (coop/props/prop_spawn_authoring, which knows the menu's own spawn is the caller) hands the call here: for a row
// whose class is an ATV, the CLIENT cancels the body -- no ATV is ever made on this machine -- and asks the host
// (AtvSpawnAsk) with the transform's place and yaw. The HOST judges the asker (world ready, one ask per 3 s, the host's
// cheat setting and the asker's right to cheat, the place finite and within 20 m of the asker's body, a known kind, zero
// padding) and spawns an ATV_C (or the witch broom, by the ask's kind) there, which the ATV lane's own AtvSpawn brings to every peer, the asker's included. A refusal is told to the asker as
// the game's hint, through the requester-feedback path. Game thread.

#pragma once

#include "ue_wrap/core/script_gate.h"

#include <cstdint>

namespace coop::net {
class Session;
struct AtvSpawnAskPayload;
}  // namespace coop::net

namespace coop::atv_spawn_ask {

void Install(coop::net::Session* session);

// CLIENT, inside the PRE of the gamemode's spawn verb while the spawn menu's own spawn is its caller: Cancel for an ATV
// row (asked of the host; or, when the host's own bounds would refuse it, refused here with the game's hint and not asked),
// Run for every other. Run for a call that is not a live client session's.
ue_wrap::script_gate::Verdict OnMenuSpawn(const ue_wrap::script_gate::Call& call);

// HOST: a client's ask.
void OnAsk(coop::net::Session& session, const coop::net::AtvSpawnAskPayload& p, int slot);

// [dev] What the lane did, for the drill: the asks this client made, and on the host the asks it made into an ATV and
// the asks it refused.
uint32_t Asked();
uint32_t Granted();
uint32_t Refused();
uint32_t RefusedHere();  // CLIENT: the asks it refused itself, with a hint, by the host's own bounds
uint32_t RefusedHereCheat();  // CLIENT: of those, the ones for the host's cheat setting or this player's right
uint32_t RefusedCheat();      // HOST: the asks it refused for the sender's cheat right

// HOST: a departed slot's pace and its first-refusal word.
void OnPeerGone(uint8_t slot);

void OnDisconnect();

}  // namespace coop::atv_spawn_ask
