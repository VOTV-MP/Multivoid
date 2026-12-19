// coop/dev/command_drill_goto.h -- drill: /tp and /tphere move players to players (ini command_drill=
// goto|gotored|gotodeny|gotostate / env VOTVCOOP_COMMAND_DRILL; every peer in the arm: the host, client A
// in slot 1 who runs the commands, and client B in slot 2 who stands).
//
// goto: the host grants A the nodes multivoid.tp and multivoid.tphere with `/mv user #<n> permission set` and
// takes them back at the end (so do gotored and gotostate). A walks 20 m from the host with the director and
// runs `/tp` to the host; the host does the same to A; A walks 20 m from B and runs `/tp` to B, then `/tphere`
// on B; last, A walks the largest ring about the host a route reaches and runs `/tp` to the host. The peers
// hand over by lobby-chat lines. The peer that RAN a command judges on its own view: PASS once the moved
// player is within 150 cm of the destination for 45 rows, FAIL once it has stood still for 45 rows farther
// off. gotored expects the host's pose as every destination, so every move must FAIL. gotodeny: A has no
// grant; both commands must be refused and A must not move. gotostate: A runs `/tp` standing, ragdolled and dead
// (each must move and keep its state), then seated in an ATV (refused with the seated reply, and stays).
// [CMD-DRILL]: '<arm> PASS' ends a run, 'FAIL: <arm>: <why>' names the leg. A walk the director failed is a FAIL; one
// that never finished (the deadline, no route, a grant not confirmed, a state not reached) says `rig: VERDICT` INVALID.

#pragma once

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::dev::command_drill_goto {

enum class Arm : uint8_t { Goto, GotoRed, GotoDeny, GotoState };

// Advance this peer's part of the arm. Every pump tick in a world. Game thread.
void Tick(coop::net::Session* session, Arm arm);

// The session ended: the script starts over, a walk is cancelled and the reply observer is cleared.
void OnDisconnect();

}  // namespace coop::dev::command_drill_goto
