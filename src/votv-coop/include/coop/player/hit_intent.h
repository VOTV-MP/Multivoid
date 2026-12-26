// coop/player/hit_intent.h -- a client's hit on an entity the host owns, as an intent the host judges.
//
// A client's swing (mainPlayer_C::attack) ends in the struck actor's own addDamage, with the player as the damager.
// On a client the struck entity is a mirror of the host's. The mirror's addDamage is watched: a target claims the
// call when this machine's own player is the damager, asked in this order: a parked creature (coop/creatures/hit_target_creature),
// a prop this client does not author (coop/props/hit_target_prop), a building piece, a health wall or a nail
// (coop/building/hit_target_building). The client sends HitIntent -- the target's element id, the damage, the impact and the
// struck point. A creature's and a piece's call is cancelled: their end state stays the host's. A prop's call runs and the intent carries a swing sequence: the host
// elects the sender the prop's syncer, as for a throw.
//
// The host queues a client's intents (cap 8, a pace of 4 then 2 a second), captures the sender's eye and newest
// aim from its puppet at arrival, and serves one head a tick through coop/player/hit_judge: the held item, the sender
// alive, the reach, the facing, the sight and the point on the target (a creature's and a prop's: near its origin; a piece's:
// the swing's own line trace strikes it there). A creature's or a piece's pass runs its own addDamage with a null damager; a
// refused swing at a prop makes the host stream the prop's own pose back. A refusal is counted and said once. Game thread.

#pragma once

#include "ue_wrap/core/types.h"

#include <cstdint>

namespace coop::net {
class Session;
struct HitIntentPayload;
}  // namespace coop::net

namespace ue_wrap::script_gate {
struct Call;
enum class Verdict : uint8_t;
}  // namespace ue_wrap::script_gate

namespace coop::hit_intent {

// A target's ClientClaim answers with the target's element id, coop::element::kInvalidId when the call is not its hit, or
// this when the call is its hit but there is nothing to send: it is cancelled and no intent goes. It lies past
// kMaxElements, so no element carries it.
inline constexpr uint32_t kClaimedUnsent = 0xFFFFFFFEu;

// What a swing's addDamage call carries. hitLoc is the point the swing struck: the call's hit parameter, else the struck
// actor's location.
struct Swing {
    ue_wrap::FVector hitLoc{};
    ue_wrap::FVector impact{};
    float            damage = 0.f;
    uint16_t         seq = 0;   // a prop target's claim sets it: the swing then runs, and the intent carries it
};

// CLIENT, for a target's claim: read the swing of an addDamage call whose damager is this machine's own player,
// whoever called (the drill's reflected call too). False when the call's parameters did not resolve (said once) or
// when another actor is the damager.
bool ReadLocalSwing(const ue_wrap::script_gate::Call& c, Swing& out);

// A router for the addDamage calls a gun makes (coop/shots): asked first on a client, before any melee claim. It returns
// true when the call is a gun's, with `verdict` the one to give, and then no melee intent is made of it; false leaves the
// call to the swing claims below. It runs inside the watch, on the game thread, and is installed once at the shots'
// own install, so this lane never includes the shots.
using ShotRouter = bool (*)(const ue_wrap::script_gate::Call& c, ue_wrap::script_gate::Verdict& verdict);
void SetShotRouter(ShotRouter router);

// Cache the session; a client takes the addDamage watch (once per process). Called each time the install fanout runs.
void Install(coop::net::Session* session);

// Settle the watch's registration with one line; on a running host, serve each sender's queue head. Game thread.
void Tick();

// HOST: a client's intent, queued with the sender's eye and aim as the host holds them now. A full queue or an
// unknown sender is refused into the count. The format was checked at the receive edge. Game thread.
//
// Precedent. MTA applies a hit on a ped at the machine that syncs it and takes the reported health
// (reference/mtasa-blue/Server/mods/deathmatch/logic/CPedSync.cpp:243-275); the attacker's ray is replayed on every
// client that streams the shooter (reference/mtasa-blue/Client/mods/deathmatch/logic/CClientPlayer.cpp:260-320: it
// gives the remote ped the weapon and fires the bullet). Source re-traces the swing on the server from its own eye
// (reference/source-sdk-2013/src/game/shared/hl2mp/weapon_hl2mpbasebasebludgeon.cpp:292-302). Here the host has no
// copy of the swing's inputs: the Blueprint swing reads the swinging pawn's own weapon data and camera and applies its
// hit to every actor its line trace strikes, and the host's puppet is not known to hold those inputs, so the
// swing is not replayed on it. The client reports the struck point and the host judges it.
void OnIntent(int senderSlot, const coop::net::HitIntentPayload& payload);

// Net disconnect: the once-per-session log latches are forgotten. A sender's queue and counts go with its occupant
// (the roster ledger clears them), not here.
void OnDisconnect();

// [dev] HOST: the hits judged and applied to a creature or a piece since the process began.
uint32_t AppliedCount();

// [dev] HOST: how many intents of `slot`'s current occupant were refused for the reason `reason` (compared as text).
uint32_t RefusedCount(int slot, const char* reason);

namespace dev {
// [dev] HOST: called once per intent the host served, as it was served: `eid` the intent's target, `served` whether the hit
// was applied, `reason` the refusal's static text (null when served). Game thread. One observer; null removes it.
using ServedObserver = void (*)(uint32_t eid, bool served, const char* reason);
void SetServedObserver(ServedObserver fn);

// [dev] CLIENT: the intents this machine has sent since the process began.
uint32_t SentCount();
}  // namespace dev

}  // namespace coop::hit_intent
