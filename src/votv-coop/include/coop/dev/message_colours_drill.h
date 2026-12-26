// coop/dev/message_colours_drill.h -- [dev] a host and one guest on default settings: where each kind of system line goes, and
// its colour in the chat (ini message_colours_drill=1 / env VOTVCOOP_MESSAGE_COLOURS_DRILL; both peers).
// The host reads its own connecting and join lines, then acts: its skin announced with chat.skin_changes at its default (nobody
// is told), the rule switched on (a popup at the guest) and the skin again (a chat line), an email deleted, a signal caught. The
// guest judges each by the hint feed's tallies and by the chat feed's line: the colour of its kind, and no subject and no signal
// name in it; the host reads that the guest's own words have none. How a colour is drawn is read off the pictures. Then a refusal is a popup, and a chat line once the guest's answers row says chat. Last the guest sends every kind to
// its chat, where a cheat's line stays in the history and a refusal's that names nobody passes, and takes two pictures, coop-screenshots/msgcolours-live.png and msgcolours-all.png.
// The peers tell each other their steps in the lobby chat. One verdict, `rig: VERDICT msgcolours PASS|FAIL|INVALID`: the guest
// says PASS, either peer FAIL or INVALID. The host's rule is set for the session only; the guest's rows are given back.
//
// The red is a row of the feature: hint_feed_ignore_colours (FAIL at the host's own join line).
//
// Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::message_colours_drill {

// Once per pump tick while the world is up; one latched bool read when off.
void Tick(coop::net::Session* s);

// The session ended: a run that had not ended says INVALID and puts its rows back.
void OnSessionEnd();

}  // namespace coop::dev::message_colours_drill
