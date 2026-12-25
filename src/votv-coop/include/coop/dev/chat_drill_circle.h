// coop/dev/chat_drill_circle.h -- the chat drill's circle arm (ini chat_drill=circle / env VOTVCOOP_CHAT_DRILL; the host,
// client 1 and client 2; VOTVCOOP_CAN_DIR on all three): who hears a nearby line, and what is in the record.
//
// The host sets two channels, "Nearby" at 15 m and "Everyone" with the sign !. The peers order their steps with signal
// files (harness/autotest/peer_signal.h), never with chat lines. Client 1 walks to the host; client 2 walks away, more
// than 40 m, with the director. Step 0: the host, alone, says a nearby line and gets no answer. 1: client 1 says a
// nearby line; the host and client 1 apply it with no number. 2: client 2 says one; only client 2 gets it, and the
// answer that nobody is near. 3: client 1 writes to Everyone; all three apply it with a number. 4: client 2 leaves and
// rejoins (the rig's part, after "[CHAT-DRILL] c2 LIFE1 DONE"), and the history it is seeded with holds step 3's line
// alone. 5: the host moves the nearby channel to 20 m, client 1 writes to the old id, is told the chat changed, and the
// line is applied nowhere. Every peer FAILs at once on a line or an answer it must not get; the host also judges whom
// each line went to. The host, client 1 and client 2's second life end with a PASS line tagged [CHAT-DRILL] and
// `rig: VERDICT chat-circle`; a wait that runs out is INVALID.
// Reds, on the host: chat_circle_off (every seated player hears a nearby line: client 2 FAILs at step 1, and the host
// logs that step's mask without judging it) and chat_record_nearby (it is recorded too: client 2 FAILs at step 4).

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::chat_drill_circle {

// Advance this peer's phases; called by chat_drill while its arm is `circle`. Game thread.
void Tick(coop::net::Session* session);

// The session ended: the phases start over and a walk under way is cancelled.
void OnDisconnect();

}  // namespace coop::dev::chat_drill_circle
