// coop/props/prop_act_health.h -- a prop's health crosses: the figure of its physicsImpact component, the same on every peer.
//
// An aspect of the prop_act state engine (kind 19, one float). The prop's destroy crosses by the destroy ledger; the figure it wears
// down to crosses here. Whoever authors the prop's physics sends it: the host its own props, a client one it holds, threw or syncs
// (the gate's AuthoredHere, coop/props/prop_damage_gate); a raise the host writes (the tape's repair) is the host's to send for any
// prop, a client's included. The host judges a client's report (the sender authors the prop, the figure
// is finite, no higher than the host's own, at least 0) and relays it to the other clients, as MTA's syncing client reports an
// object's health and the server relays it. A copy writes the figure into the component with no call (a health of 0 destroys
// nothing), holds a row that comes before its bind, and writes it again after the game's own loadData. The join is one row per prop
// below its full figure. Game thread.

#pragma once

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::prop_act_health {

// The wire kind of the aspect (PropActState): one float, the health of the prop's physicsImpact component.
inline constexpr uint8_t kHealthKind = 19;

// What this peer has done this session, which the [dev] health drill reads for its events.
struct Counts {
    uint32_t marked = 0;            // a prop marked by a damage writer
    uint32_t drained = 0;           // a marked prop read at the drain
    uint32_t told = 0;              // HOST: a change sent to every client
    uint32_t toldAuthored = 0;      // HOST: of those, the host's raise of a prop a client authors (the author is told too)
    uint32_t reported = 0;          // CLIENT: a change of an authored prop sent to the host
    uint32_t suppressed = 0;        // the drill's red: a change the drain read and did not send
    uint32_t notAuthor = 0;         // a marked prop this peer does not author (the host's copy of a client's prop, a client's mirror)
    uint32_t applied = 0;           // CLIENT: a row written onto a copy
    uint32_t rewrites = 0;          // CLIENT: the row written again after the game's own loadData
    uint32_t rewritesSkipped = 0;   // CLIENT: the drill's red: a loadData that left the copy at its reset figure
    uint32_t snapshotRows = 0;      // HOST: the damaged props of the join snapshots
    uint32_t reportsTaken = 0;      // HOST: a client's report judged good and written
    uint32_t refusedAuthor = 0;     // HOST: a report from a slot that does not author the prop (including one whose authorship moved on)
    uint32_t refusedRaise = 0;      // HOST: a report above the host's own health
    uint32_t refusedUnread = 0;     // HOST: a report for a prop whose health does not read
    uint32_t markDropped = 0;       // a mark past the bound
};
Counts Read();

// The watches are registered once for the process (idempotent; called every load tick). Each damage writer runs a body the script
// gate sees, and a post watch on it only MARKS the prop's element id; the drain at the lane's tick reads each marked prop once, and
// resolves the id, so a prop destroyed meanwhile is skipped:
//   comp_physicsImpact_C's impactDamage and fireDamage (every prop's component);
//   prop_dingus_C's fireDamage; prop_grunt_C's receivedPhyiscsDamage (it sets 9999 before its damage);
//   prop_officetape_C's playerHandUse_LMB (the repair writes the health back to its full figure; the mark is the tape's `prop`);
//   prop_C's loadData (its init resets the health).
// A change is sent when it moved by more than half a point against what this peer last sent or took, or reached its full figure or 0.
// The funny gas can's ReceiveTick writes 5 and ignites on every frame its trace holds and has no narrower body; its damage afterwards
// runs the component's own fireDamage, which is watched. murderKerfur's write is a Delay continuation with no body of its own: its
// health is staged from its `stage`, the same code on every peer, and is not carried.
void Install(coop::net::Session* session);

// HOST: a writer outside the game's own bodies RAISED `prop`'s health (the tape's repair, run on a client's ask): the same mark a
// watch makes, so the drain reads and sends it. A raise is the host's to send whoever authors the prop: a client that authors it is
// told too, and its next report starts from the repaired figure (a client's own report of a raise is refused). The tape's own watch on
// the host marks the same way. A prop with no element id is not marked.
void MarkProp(void* prop);

// Settles the watches (said once, live or dead), then drains the marks. Every gameplay tick.
void Tick();

// Session end: the counts say themselves when any moved, then go.
void OnDisconnect();

}  // namespace coop::prop_act_health
