// coop/dev/message_places_drill.h -- [dev] three players, one launch: where the host's rules and each player's choices put
// the lines of the message feed (ini message_places_drill=1 / env VOTVCOOP_MESSAGE_PLACES_DRILL; EVERY peer).
// The host (slot 0) conducts, A is slot 1 and B slot 2; the rig takes B out at `msgplace: REJOIN` and starts it again with
// VOTVCOOP_MSGPLACE_REJOIN=1. The peers tell each other their steps in the lobby chat, and each judges its own tallies
// (hint_feed::Read().byKind), never a text. The host's join rule is off before anyone joins, then on for B's second life;
// A hides the host's save lines while a failed save still shows; B cheats with chat.player_cheats off and then on, and A
// and the host's record of its notices judge who was told. One verdict, `rig: VERDICT msgplace PASS|FAIL|INVALID`: the
// host says PASS, any peer FAIL or INVALID at the read that found it, and it does nothing after. The host's rules are set for
// the session only, so no ending leaves one in the ini; A's one row goes back when its step ends.
//
// The reds are two rows of the feature: hint_feed_ignore_choice on the clients (FAIL at B's first join line) and
// cheat_notice_always on the host (FAIL at the first cheat, at A and in the host's record).
//
// Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::message_places_drill {

// Once per pump tick while the world is up; one latched bool read when off.
void Tick(coop::net::Session* s);

// The session ended: a run that had not ended says INVALID and puts its rows back. It never re-arms in the process.
void OnSessionEnd();

}  // namespace coop::dev::message_places_drill
