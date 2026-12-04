// coop/shots/shot_judge.h -- the host's judge of a client's shots. A ShotReport and a ShotHit that passed the receive
// boundary (coop/dispatch/event_dispatch_shots) wait in the sender's own queue, in arrival order (64 at most; a full queue
// refuses the newest), and the tick serves up to 8 heads of each slot, stopping at one that must wait.
//   - A report: the puppet alive; the gun held within 2 s (a seat row: the slot in the car); the game mode allowing a
//     gun; a new shot number; the origin within the row's reach, widened by the round trip; the end within range and,
//     for a trace, its cone and in front of the puppet's aim (as of arrival); for a shot that lives until its blast, fewer
//     than 16 open; a token in the row's bucket. It is kept in the slot's ring (shot_ring.h), judged or refused.
//   - A ShotHit is refused whole when the slot is not world-ready or alive, its shot is unknown, or its row has no token.
//   - Each entry spends one of the shot's attempts (twice its row's hits), applied or refused, and is judged against its shot: judged, alive, hits left; a
//     creature or prop the host owns, with the hit on it; the hit where the row's shot reaches (a trace: range, cone, in
//     front of the aim, sight; a flight: speed times time, within the range). It is applied through the hit lane's own
//     appliers, its damage cut to the row's cap per hit. A refused entry that struck a prop converges the host's copy.
// A slot's queue, ring and buckets clear with its occupant and at a world change; every refusal is counted and the first
// 20 of each kind are said. MTA bounds a bullet by the shooter's place and the weapon's range (CBulletsyncPacket.cpp:
// 156-210); here the hit's damage is the host's too, since a creature or prop is its element.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct ShotReportPayload;
struct ShotHitPayload;
}  // namespace coop::net

namespace coop::shots {
struct Row;
}  // namespace coop::shots

namespace coop::shots::judge {

// What the blast judge asks of a shot a client's blast names (explosion_request_host.cpp).
//   Judged   the shot was judged, is inside its life and has not blasted: `out` holds its row, origin and report time.
//   Refused  the shot was reported and refused.
//   Pending  a report with that number is still queued behind the slot's earlier messages: the blast waits.
//   Absent   never reported, evicted, or past its life.
//   Spent    the shot's one blast already happened.
enum class Found : uint8_t { Judged, Refused, Pending, Absent, Spent };

struct JudgedShot {
    const Row* row        = nullptr;
    float      origin[3]  = {};
    uint64_t   judgedAtMs = 0;
};

// HOST: the state of the slot's shot `seq` as of `nowMs` (the blast's arrival).
Found FindJudged(uint8_t slot, uint16_t seq, uint64_t nowMs, JudgedShot& out);

// HOST: the shot's blast happened; a second blast that names it is refused as Spent.
void SpendBlast(uint8_t slot, uint16_t seq);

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
