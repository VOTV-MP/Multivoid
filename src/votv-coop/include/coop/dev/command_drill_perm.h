// coop/dev/command_drill_perm.h -- drill: a client learns a moderation action mid-session (ini command_drill=
// perm|permred / env VOTVCOOP_COMMAND_DRILL; the host and client A in slot 1, who only watches).
//
// perm: A subscribes to the projected-bits writes (local_grants::AddBitsObserver) and says `A ready`. The host
// grants A `multivoid.kick` with `/mv user #<n> permission set`, waits for /mv's confirmation and says `H kick
// granted`. A sees a write with the kick bit set and says `A kick on`; the host takes the node back with
// `permission unset`, and A sees a write with the bit clear and says `A kick off`. perm PASS on both, no rejoin.
// From the cue `H kick granted` on, a write that carries the kick bit clear is a FAIL: the host confirmed the grant.
// permred: once A has been sent its first bits, the host turns on grants_sync::DevForceStaleSend (it logs `stale send
// engaged` at its first resend) and then grants, so every write A receives carries
// the bits from before the change; A's first write after the cue fails the run at that receipt. Every wait ends
// INVALID at a bound, never FAIL; the host takes the node back and clears the override on every way out.
// [CMD-DRILL]: '<arm> PASS' ends a run, 'FAIL: <arm>: <why>' names the write, and `rig: VERDICT` INVALID says a
// grant, first bits or write that never came.

#pragma once

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::dev::command_drill_perm {

enum class Arm : uint8_t { Perm, PermRed };

// Advance this peer's part of the arm. Every pump tick in a world. Game thread.
void Tick(coop::net::Session* session, Arm arm);

// The session ended: the script starts over, the override is cleared and the reply observer is cleared.
void OnDisconnect();

}  // namespace coop::dev::command_drill_perm
