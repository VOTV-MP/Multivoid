// coop/dev/command_drill_goto_judge.h -- the goto drill's judge of one ordered move: it waits for the move to LAND, then
// reads the subject's settle. Private to coop/dev. Dev only; game thread.
//
// The reply to /tp is not the move: the order is sent, received and applied on its own, and a puppet follows the
// subject's pose stream after that. So no row is counted from the reply. The window opens at the landing, an event:
//   the subject is this peer's own body: the apply of the host's order (teleport_client::HostOrdersApplied), counted
//   from before the command was sent, so an order that arrives ahead of its reply still counts; or at once for the
//   host's own body, whose move is made inside the command;
//   the subject is another end's puppet: the first fresh pose row that stands more than kJumpCm from where the puppet
//   stood when the command was sent.
// A row is a FRESH one: a puppet's row counts only when its pose stream delivered a new sample since the last row, so a
// stalled stream gives no row at all. From the landing, kRows fresh rows near the destination pass and kRows fresh rows
// still and far fail (a revert, or a landing elsewhere). A landing that never comes, or a subject that never settles,
// is not a verdict: Bound, and the caller says INVALID (an event decides PASS and FAIL; a time bound only says INVALID).

#pragma once

#include "ue_wrap/core/types.h"

#include <cstdint>

namespace coop::dev::goto_judge {

enum class Verdict : uint8_t { Open, Passed, Failed, Bound };

inline constexpr float kNearCm = 150.f;   // two capsules put at one point are pushed apart by about two radii
inline constexpr int kRows = 45;

// Just before the command is sent. `ownBody`: the subject is this peer's body; `hostBody`: that body is the host's.
// `from` is where the subject stands now, `poseStamp` the subject's pose-sample count (puppet_drive::PosesTaken; any
// value for an own body).
void Arm(bool ownBody, bool hostBody, const ue_wrap::FVector& from, uint32_t poseStamp);

// The reply came: `dest` is where the move should leave the subject. The landing may already have happened.
void Open(const ue_wrap::FVector& dest);

// One row: the subject's position now and its pose-sample count.
Verdict Tick(const ue_wrap::FVector& at, uint32_t poseStamp);

// Whether the window saw the landing, and how far the subject stands from the destination as of the last fresh row.
bool Landed();
float DestCm();

}  // namespace coop::dev::goto_judge
