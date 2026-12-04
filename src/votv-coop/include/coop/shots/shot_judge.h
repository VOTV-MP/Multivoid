// coop/shots/shot_judge.h -- the host's judge of a client's shots. A ShotReport and a ShotHit that passed the receive
// boundary (coop/dispatch/event_dispatch_shots) wait in the sender's own queue, in arrival order (64 at most; a full queue
// refuses the newest), and the tick serves up to 8 heads of each slot, stopping at one that must wait.
//   - A report is judged on: the slot's puppet alive; the row's gun held within 2 s (a seat row: the slot sits in the
//     car); the game mode allowing a gun; a new shot number; the origin within the row's reach of the shooter, widened
//     by the round trip; the end within the row's range and, for a trace, its cone; and a token in the row's bucket.
//   - A judged or refused report is kept in the slot's ring (coop/shots/shot_ring.h).
//   - Each entry, of a report or a ShotHit, is judged against its shot's ring entry: the shot is judged and alive and
//     has hits left; the target is a creature or prop the host owns, with the hit on it; the hit lies where the row's
//     shot can reach (a trace: range, cone, sight; a flight: speed times time). It is then applied through the hit
//     lane's own appliers, its damage cut to the row's cap per hit, never refused for it.
// A slot's queue, ring and buckets clear with its occupant, and all of them at a world change. Every refusal is said (the
// first 20 of each kind per slot and world) and counted. MTA bounds a bullet by the shooter's place and the weapon's range
// (CBulletsyncPacket.cpp:156-210); here the hit's damage is the host's too, since a creature or prop is its element.

#pragma once

namespace coop::net {
class Session;
struct ShotReportPayload;
struct ShotHitPayload;
}  // namespace coop::net

namespace coop::shots::judge {

// Store the session; called every load tick.
void Install(coop::net::Session* s);

// HOST: a client's report or hit, queued behind the slot's earlier ones. `slot` is the sender's, at least 1.
void OnReport(int slot, const coop::net::ShotReportPayload& p);
void OnHit(int slot, const coop::net::ShotHitPayload& p);

// HOST: serve the queues. Every tick; cheap when they are empty.
void Tick();

// Say what each slot's shots came to, then forget them all.
void OnWorldChange();
void OnDisconnect();

}  // namespace coop::shots::judge
