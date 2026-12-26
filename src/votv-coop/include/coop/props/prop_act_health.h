// coop/props/prop_act_health.h -- a prop's health crosses: the figure of its physicsImpact component, the same on every peer.
//
// An aspect of the prop_act state engine (kind 19, a float and a context byte). The prop's destroy crosses by the destroy ledger;
// the figure it wears down to crosses here. Whoever authors the prop's physics sends it: the host its own props, a client one it
// holds, threw or syncs (the gate's AuthoredHere, coop/props/prop_damage_gate); a raise the host writes (the tape's repair) is the
// host's to send for any prop, a client's included. The host judges a client's report (the sender authors the prop, the figure is
// finite, no higher than the host's own, at least 0, the context current) and relays it to the other clients when it moved by more
// than a quantum; a report it refuses is answered with its own figure, to the sender alone. A copy writes the figure into the
// component with no call (a health of 0 destroys nothing), holds a row that comes before its bind, and writes it again after the
// game's own loadData. The join is one row per prop below its full figure and per prop the host raised. A prop's entries leave at
// its element's end (the death seam). Game thread.

#pragma once

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::prop_act_health {

// MTA's object sync is the shape (reference/mtasa-blue/Server/mods/deathmatch/logic/CObjectSync.cpp:205-229: the syncer's report is
// applied when the sender is the syncer and the sync time context is current, then relayed to the others; the client reports an
// object's health when it differs from the last it synced, the client's CObjectSync.cpp:224). The divergences, each for a game reason:
//   the host alone RAISES a health (the tape, a host verb) and a client's report only lowers it, where MTA's server takes any
//     syncer's figure; so a report above the host's own figure is refused, and a host raise bumps the prop's context (MTA bumps it
//     on setElementHealth, CStaticFunctionDefinitions.cpp:1822-1832, CElement.cpp:1281) so a report sent before it is dropped;
//   the change is event-marked by the damage writers' post watches and read once at the tick's end, where MTA polls each pulse (a
//     damage body announces the change: nothing is polled);
//   the row is reliable and ordered, where MTA's is unreliable-sequenced (the client's CObjectSync.cpp:207), because a health row is
//     sparse and a lost one would be permanent;
//   the figure is a float with a 0.5 quantum for the change test (MTA's step is 0.5 in 11 bits, SyncStructures.h:205);
//   the join is one row per damaged prop where MTA sends the health in the object's start-sync (CObjectStartSyncPacket.cpp:36).

// The wire kind of the aspect (PropActState): the health of the prop's physicsImpact component as a float and the prop's context byte.
inline constexpr uint8_t kHealthKind = 19;
inline constexpr uint8_t kHealthBytes = 5;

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
    uint32_t heldRetried = 0;       // CLIENT: a copy whose held row waited for its physicsImpact, tried again once the component read
    uint32_t snapshotRows = 0;      // HOST: the damaged props of the join snapshots
    uint32_t reportsTaken = 0;      // HOST: a client's report judged good and written
    uint32_t refusedAuthor = 0;     // HOST: a report from a slot that does not author the prop (including one whose authorship moved on)
    uint32_t refusedRaise = 0;      // HOST: a report above the host's own health
    uint32_t refusedStale = 0;      // HOST: a report whose context is not the host's (sent before the host's last raise of the prop)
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
// runs the component's own fireDamage, which is watched. murderKerfur's write is a Delay continuation with no body of its own: it
// stages the health from `stage` on the host, whose brain alone runs, and is not carried.
void Install(coop::net::Session* session);

// HOST: a writer outside the game's own bodies RAISED `prop`'s health (the tape's repair, run on a client's ask): the same mark a
// watch makes, so the drain reads and sends it. A raise is the host's to send whoever authors the prop: a client that authors it is
// told too, and its next report starts from the repaired figure (a client's own report of a raise is refused). The tape's own watch on
// the host marks the same way. A raise moves the prop's context, which every row of the prop carries and a client's report echoes: a
// report sent before the author heard of the raise is dropped. A prop with no element id is not marked.
void MarkProp(void* prop);

// Settles the watches (said once, live or dead), then drains the marks. Every gameplay tick.
void Tick();

// Session end: the counts say themselves when any moved, then go.
void OnDisconnect();

}  // namespace coop::prop_act_health
