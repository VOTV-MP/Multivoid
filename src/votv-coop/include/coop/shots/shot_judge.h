// coop/shots/shot_judge.h -- the host's judge of a client's shots. A ShotReport and a ShotHit that passed the receive
// boundary (coop/dispatch/event_dispatch_shots) wait in the sender's own queue, in arrival order (64 at most; a full queue
// refuses the newest), and the tick serves up to 8 heads of each slot, stopping at one that must wait.
//   - A report, in the order of its cost: a new shot number; fewer than 16 open of a shot that lives until its blast; a
//     token in the row's bucket (a report that waits for the hand gives it back); then the puppet alive; the gun held
//     within 2 s (a seat row: the slot in the car); the game mode allowing a gun; the origin within the row's reach,
//     widened by the round trip; the end within range and, for a trace, its cone and in front of the puppet's aim (as of
//     arrival). Kept in the ring (shot_ring.h), judged or refused; judged, it is cued.
//   - A ShotHit is refused whole when the slot is not world-ready or alive or its shot is unknown; a RETIRE spends the blast.
//   - Each entry spends one of the shot's attempts (twice its row's hits) and is judged against its shot: judged, alive,
//     hits left; a creature or prop the host owns, with the hit on it; the hit where the row's shot reaches (a trace:
//     range, cone, in front of the aim, sight; a flight: speed times time, within the range). It is applied through the
//     hit lane's own appliers, its damage cut to the row's cap per hit; a refused one that struck a prop converges it.
// A slot's queue, ring and buckets clear with its occupant and at a world change; every refusal is counted, the first 20 of
// each kind said. MTA bounds a bullet by the shooter's place and range (CBulletsyncPacket.cpp:156-210).

#pragma once

#include "coop/player/slot_mask.h"

#include <cstdint>

namespace coop::net {
class Session;
struct ShotReportPayload;
struct ShotHitPayload;
struct RpgRocketPose;
}  // namespace coop::net

namespace coop::shots {
struct Row;
}  // namespace coop::shots

namespace coop::dev::rpg_hardening_drill {
enum class Verdict : uint8_t;
}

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

// Host: validate a live RPG sample against its judged shot and seed its display for each viewer's world.
bool PrepareRpgPose(uint8_t shooter, uint32_t sample, const coop::net::RpgRocketPose& rocket, uint64_t nowMs,
                    coop::players::SlotMask viewers);
// [dev] The hardening drill's envelope arm, or its pose_step arm (`step`), through the pose judge.
dev::rpg_hardening_drill::Verdict CheckRpgFlightForDrill(bool step);

// HOST: the shot's one blast is decided, accepted or refused; a second blast that names it is refused as Spent. Slot 0 is
// the host's own ring (NoteOwnCue): its entry is spent when its blast is born.
void SpendBlast(uint8_t slot, uint16_t seq);

// The cue a shot was sent with, as the ring kept it, for its SPENT.
struct CueRecord {
    const Row*                row        = nullptr;
    float                     origin[3]  = {};
    float                     dir[3]     = {};
    float                     end[3]     = {};
    coop::players::SlotMask   mask;
};

// HOST: the host's own shot `seq` of `row` was cued to `mask`: kept in slot 0's ring, which no report ever uses, so its
// SPENT finds the same recipients as a client's shot does.
void NoteOwnCue(const Row& row, uint16_t seq, const float origin[3], const float dir[3], const float end[3],
                coop::players::SlotMask mask);

// HOST: the recipients of the slot's shot `seq`'s cue, once: true and `out` filled, and the entry's mask is emptied, so a
// second SPENT of the shot (the rocket's birth seam and the registry's destroy fallback both see its blast) finds none.
bool TakeCue(uint8_t slot, uint16_t seq, CueRecord& out);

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
