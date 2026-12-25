// coop/dev/chat_drill_words.h -- the chat drill's words arm (ini chat_drill=words / env VOTVCOOP_CHAT_DRILL; the host and
// client 1, VOTVCOOP_CAN_DIR on both): what the typing bar says before the field, and that it is what happens.
//
// The host sets two channels, "Nearby" at 15 m and "Everyone" with the sign !. Client 1 opens its bar and types with posted
// keys: `hi` reads the nearby label, `! hi` Everyone's, `!!!` the nearby one; `!hello` sent with Enter is committed to
// Everyone and both screens draw it with that channel's name. With `hi` typed the host moves the nearby channel to 20 m: the
// client is told, the label turns, and the bar stays unconfirmed through one more letter; the first Enter sends nothing and
// keeps the bar, the second sends one line to the new channel. The host then sets the default table and the label is gone.
// The peers order their steps by signal files (harness/autotest/peer_signal.h). Each ends with a PASS line tagged
// [CHAT-DRILL], client 1 also with `rig: VERDICT chat-words`; either FAILs at once, and a wait that runs out is INVALID.
// Red, on client 1: chat_confirm_off (a new table never unconfirms the bar) fails at the first Enter, which sends the line.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::chat_drill_words {

// Starts this peer's thread once it is ready; called by chat_drill while its arm is `words`. Game thread.
void Tick(coop::net::Session* session);

// The session ended: the next one starts the drill over.
void OnDisconnect();

}  // namespace coop::dev::chat_drill_words
