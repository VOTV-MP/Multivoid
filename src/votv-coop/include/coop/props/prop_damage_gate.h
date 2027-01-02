// coop/props/prop_damage_gate.h -- a client never decides the damage of a prop or a plant it does not author.
//
// A prop's physics impact and fire both end in its own destroy, inside comp_physicsImpact_C: `impactDamage` and
// `fireDamage`. On a client the prop is a mirror of the host's, so its physics runs on a copy the host does not read,
// and the destroy seam would broadcast the result over the host's prop. Two script-gate watches on those bodies cancel the
// call on a connected client when its owner is a prop (prop_C) this client does not author or a plant (growingPlant_C and
// every class under it, which no client authors); the host decides, and a break reaches the client as the host's destroy.
//
// This client authors a prop owner when it holds, threw or swung it (coop/props/prop_throw) or syncs it (prop_syncer,
// a pending claim included): its copy is then the truth and its damage stands, except a lethal call while only a throw's
// or swing's sequence is pending, which waits for the grant (below), and one that container_break takes.
// A caller is never read: a physics impact carries the struck prop as its actor, and a drill's call nests under our code.

// The watches fail open: a dead one leaves that verb running on every copy, said in one ERROR line. Other owners (the
// ATV, the player, the car, the own-graph breakers) are outside it. The damaged and destroyed sounds and particles the
// component plays inside the cancelled body do not play on a client. Game thread.

#pragma once

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::props::prop_damage_gate {

// The damage that runs is carried as the prop's health (coop/props/prop_act_health): post watches on these same two bodies mark the
// prop, and its author sends the figure the damage left. The host's damage reaches every client's copy, and a client's damage on a
// prop it authors (the calls this gate lets run) reaches the host, which judges the report and relays it. A call this gate cancels
// changes nothing, so it marks nothing.

// True when this machine authors the prop's motion: it holds the prop in a hand grab, it threw it, or its prop-syncer
// episode names it. Read by the hit intent's prop target too. Game thread.
bool AuthoredHere(void* prop);

// A swing or a throw authors its prop from the moment its sequence is minted, before the host has granted the
// election. Until then a lethal call on the prop is cancelled, since a break before the grant would delete the host's
// prop even when the host refuses. A lethal impactDamage is held in the sequence's record (coop/props/prop_throw); a
// lethal fireDamage is dropped; a non-lethal call runs. Lethal is the component's own arithmetic on its health and
// damageData.damageResistance. A refused or silent sequence ends with its record, and the held break with it.
//
// CLIENT: the host granted the election of `actor`, whose syncer entry is open now: the impactDamage its record held
// replays once, as the syncer's. A no-op when it held none. Game thread.
void ReplayAtGrant(void* actor);

// Cache the session; a client takes the two watches (once per process). Called each time the install fanout runs.
void Install(coop::net::Session* session);

// The calls cancelled this session: by verb, and of both verbs those whose owner was a plant; and `whole`, the calls on a
// prop this client authors that ran here because they were not lethal. Read-only, for drills. Game thread.
struct Counts {
    unsigned long long impact = 0;
    unsigned long long fire = 0;
    unsigned long long plant = 0;
    unsigned long long whole = 0;
};
Counts GetCounts();

// Net disconnect: the cancelled counts are said and cleared, and the once-per-class log latches are forgotten.
void OnDisconnect();

}  // namespace coop::props::prop_damage_gate
