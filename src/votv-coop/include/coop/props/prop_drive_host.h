// coop/props/prop_drive_host.h -- HOST-side: the props in motion under something other than a
// hand.
//
// The held-prop stream is sourced from the player's grab slot alone, so a prop a hook's constraint
// pulls -- or one still sliding after the hook let go -- had no channel: the host's copy moved and
// every other copy stood still. This is that channel. A verb that puts a host prop under an
// external drive CLAIMS it here (the hook lane is the first); the claim outlives the verb until
// the body rests; while claimed or coasting the prop's pose goes out on MsgType::PropDrivePose
// whenever it moved, and one reliable PropDriveEnd closes the stream with the final pose, the
// host's physics flags and the velocity. MTA's unoccupied-vehicle syncer, with the host as the
// only syncer since props are host-authoritative. A row can also name a client as its author
// (prop_syncer_host grants it); the host then publishes the client's admitted pose as it would its own.
//
// Game thread; the table is the host's, Pump runs on both roles. Verb-fed and never scanned: the set holds only
// what a caller claimed or a client was granted.

#pragma once

#include <cstddef>
#include <cstdint>

#include "ue_wrap/core/types.h"   // FVector

namespace coop::net { class Session; }

namespace coop::prop_drive_host {

// Who asks for a coast. A Verb is a host verb's own push, throw or release: it takes a prop from the client that syncs
// it (the row becomes the host's). A BodyPush is a body that walked into the prop: it opens a row only where none stands,
// since a row already streaming the prop (a let-go's, a verb's, a client's) is its source and re-times itself by its own
// moves. A LetGo is a hand's plain release (CoastLetGo): it takes a client's row as a Verb does, and is its own cause so a
// drill can tell it from a body's push. A Joined row is a prop a constraint ties to a driven one (coop/props/prop_drive_join),
// opened by CoastJoined and by no caller of Coast. An Event row is a prop a world event moves (coop/world/zero_gravity),
// claimed or coasting: hundreds may stand, so CoastingCount leaves it out and a still one says its pose again more seldom.
//
// A coasting row rests when the prop has stood still for kRestMs and its body sleeps. A still body that is awake also rests
// once a player stands beside it and no constraint ties it (EndsBesidePlayer): an open row would keep the prop from
// being pushed. Not so a Pried body, which may start to move later, nor a Woken one (a computer part, a prop that hung),
// which would be opened again at its next read: both wait for sleep, also on a row they only re-time. [dev] still_end_off:
// every row does.
enum class CoastCause : uint8_t { Verb, LetGo, BodyPush, Joined, Pried, Woken, Event };

// Put `actor`, a keyed Aprop_C descendant this host owns, under the drive. Idempotent while the
// claim holds, so a feeder may call it every pass for every prop it sees tied; a re-claim of a
// coasting prop cancels its end. A prop in a hand -- this player's grab slot, a peer's held-prop
// stream, or the hotbar hand axis -- is refused silently, since the hand lane owns it, and so is a
// class the wire never expresses. `reason` names the verb for the log. An Event `cause` stays on a
// row it opens, takes over from a client or claims from its coast, until a verb claims the row: then it is the verb's.
// Game thread.
void Claim(void* actor, const char* reason, CoastCause cause = CoastCause::Verb);

// How many props coast with no verb's claim, an event's rows left out. Game thread.
size_t CoastingCount();

// How many of the host's rows of `cause` are open: held by a claim, and coasting. Game thread.
void RowsOfCause(CoastCause cause, size_t& claimed, size_t& coasting);

// The drive context of `actor` (eid `eid`) for a message that reads its pose now: the claim
// generation last opened for the eid (0 if none this session) and whether that drive is open.
struct DriveContext { uint8_t gen = 0; bool open = false; };
DriveContext ContextOf(void* actor, uint32_t eid);

// Whether `actor`'s body lets a drive's author end it: true when the engine reports the body asleep, false when it reads awake
// (it keeps streaming, unless EndsBesidePlayer), and true when the sleep cannot be read at all,
// so such a body rests by the still-time alone and holds no row open for ever. The unreadable case is counted and said once
// per class: `<class> rest by still-time: the body's sleep could not be read (#n)`. Game thread.
bool BodyAsleepForEnd(void* actor);

// Whether a still body that is still awake rests anyway, because the prop at `at` is a player's to push: no constraint ties
// it on and a player stands beside it (body_push::PlayerBeside). The host's coast and a client's synced row both ask it,
// after the sleep. The player is asked last: the push lane's judge walks the class list, and a tied prop can stay awake for
// minutes. [dev] still_end_off: never, on either peer. Game thread.
bool EndsBesidePlayer(void* actor, const ue_wrap::FVector& at);

// A hand holds `actor`: this player's grab slot, a peer's held-prop stream, or the hotbar hand axis.
// Game thread.
bool InAHand(void* actor);

// The verb let go of `actor`: the prop coasts under the stream until it rests, then the end edge
// fires. A no-op for an unclaimed actor, and for an Event on a row a verb holds. Game thread.
void Release(void* actor, CoastCause cause = CoastCause::Verb);

// An instant push moved `actor`: stream it, coasting, until it rests. A prop a verb has claimed
// stays claimed, and one already coasting starts its rest clock again; the refusals are Claim's.
// `reason` names the push for the log; `cause` says whose push it is. True when this call opened a row or re-timed
// a host row; false for a refusal, for a BodyPush on a prop any row already streams, and for a row a client syncs that a
// BodyPush leaves alone. Game thread.
bool Coast(void* actor, const char* reason, CoastCause cause = CoastCause::Verb);

// A prop a constraint ties to the driven prop with element id `leaderEid` gets a coasting row (CoastCause::Joined), logged
// `joined eid=<leaderEid>, <why>`. Refused as Coast's opening is (no element id, in a hand, a class no peer holds) and
// when JoinSlotFree says no, unless `overCap`: an owed member whose body sleeps, whose row the rest rule ends on its next
// probe. True when a row was opened; false for a prop that already has a row, which it leaves as it is. Game thread.
bool CoastJoined(void* actor, uint32_t leaderEid, bool overCap, const char* why = "");

// A joined row may open now: the coasting rows stand below kMaxCoasting less the let-go's and push's reserve. Game thread.
bool JoinSlotFree();

// A row of any author is open on `actor` right now. Game thread.
bool IsDriven(void* actor);

// [dev] A function told at each close of a row that sends the clients its final pose, with the row's element id and
// generation: the host's own End (a rest), and the End of a row a client syncs (its release, relayed; a host-side ending of
// that row that sends an End). A drill judges in it where it polled the table. One pointer, null by default; a null clears
// it. Game thread.
using EndListener = void (*)(uint32_t eid, uint32_t gen);
void SetEndListener(EndListener fn);

// The sites that send such an End say so here, once per close: first the join serves the owed members of that row
// (prop_drive_join::OnRowEnded, which may open rows: the table keeps references, prop_drive_rows.h), then the listener, when
// set, is called. Game thread.
void NoteEndSent(uint32_t eid, uint32_t gen);

// A client's rest End has put the host's copy of `actor` at its pose. The copy is a body of its own here, which a
// stretched cable or a neighbour can move on, so the host coasts it. Refused past the coast cap. [dev] client_end_coast_off:
// no row. Game thread.
void CoastAfterClientEnd(void* actor);

// The cause of the HOST-authored coast row open on element `eid` right now; false when no such row is open (none, or a
// client's). For a drill that asks who flew a prop. Game thread.
bool OpenCoastCause(uint32_t eid, CoastCause& out);

// The rest clock of the HOST-authored coast row open on element `eid`: when its prop last moved past the epsilons, or the
// row opened or was re-timed (active_drive::NowMs); 0 when no such row is open. For a drill. Game thread.
uint64_t CoastRestSince(uint32_t eid);

// The cause of the LAST row opened for element `eid` this session, whoever authored it and whether it stands or has closed;
// false when none is held. The table holds the newest kMaxCoasting props' last cause (the oldest is overwritten) and clears
// at the session's end. For a drill that asks, after a row closed, why a prop had one. Game thread.
bool LastOpenCause(uint32_t eid, CoastCause& out);

// True when prop_drive_rules::kMaxCoasting props already coast: the caller opens no further one (a prop that already has a
// row is no further one). A `birth` stops short of it by kCoastPushReserve, so a pile of births cannot take the rows a
// let-go or a body's push needs. The first three refusals and each doubling after print a counter line naming `actor`'s
// key and `reason`, with the running count. Only HOST coasts count, an event's left out: a client's row costs the host no
// pose read. Game thread.
bool CoastCapReached(void* actor, const char* reason, bool birth = false);

// A hand let go of `actor`, or a pry freed it (cause Pried), and its body flies on this host (a client's release applied
// here, the host's own release): Coast, when the prop is simulating and awake, has an element id and the cap is not reached.
// Past the cap, or for a body at rest, a frozen, static or sleeping one, it does nothing and every peer's copy falls on its
// own. `reason` names the release for the log. Game thread.
void CoastLetGo(void* actor, const char* reason, CoastCause cause = CoastCause::LetGo);

// A host-side write to `actor` (its pose or its physics, from a peer's message) takes the prop from the client that
// syncs it, as a host verb does: the client's row ends, the host's copy coasts from the last admitted pose. A no-op
// for a prop with no client row, so a caller may ask before every such write. Game thread.
void OverrideClientSyncer(void* actor, const char* reason);

// The client slot whose row stands on the prop with element id `eid`, elected or claimed: the syncer the host admits rows
// from. 0 when the prop has no row or the host authors it. Game thread.
uint8_t ClientSyncerOf(uint32_t eid);

// Is that client row an ELECTED throw (a flight the host step-tests and bounds), not a claimed one (a push or a pickup)?
// False for a prop with no client row. Game thread.
bool ClientRowElected(uint32_t eid);

// A peer's world just came up: every driven prop's current pose is re-sent on the next tick, so
// the joiner takes the resting ones too without waiting for a still row's next word (kStillAgainMs).
// Game thread.
void OnPeerWorldReady();

// Per gameplay tick, the driven prop's whole pump, in the one order it needs. BOTH roles first tick
// prop_syncer (a client publishes the pose of each prop it syncs and ends the ones that rested). HOST: admit the rows a
// syncing client sent (prop_syncer_host), then read every driven prop's pose (resting ones at 4 Hz) and
// publish the ones that moved, close the streams of the props that rested or that a hand took, drop the
// dead; a client row publishes the pose just admitted instead of being read. BOTH roles then run the
// apply tick (prop_drive_stream): a client drains the host's batch, the host advances the copies it fed. Both
// roles' pump also reads the props a player's body walks into (body_push). Game thread.
void Pump(coop::net::Session& s, bool isHost);

// Session end. Game thread.
void OnDisconnect();

}  // namespace coop::prop_drive_host
