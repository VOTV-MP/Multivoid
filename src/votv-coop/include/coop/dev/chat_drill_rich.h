// coop/dev/chat_drill_rich.h -- the chat drill's rich arm (ini chat_drill=rich / env VOTVCOOP_CHAT_DRILL; the host
// and client 1): the game's emoji table, the inline effects and their bounds, judged on the host from what the
// chat carried.
//
// Client 1 says two lines, one per drill_chat_pace.h's spacing: "rich [shake]hi :smile:" and a line whose
// [shake] run is longer than the parser's cap. The host reads both from its feed and parses them as the
// chat does: the first must come out as plain text, "hi " shaking and a shaking :smile:; in the second the
// effect must stop at the cap, the rest drawing plain, with no byte lost. Then the emoji table: once it is
// ready, it must have become ready exactly once and hold names. Last, an effect step of the chat's lines must
// have spent its whole budget of animated characters on the long line and never passed it. Each verdict waits
// for its own event (a row in the feed, the table's state, an effect step).
// [CHAT-DRILL]: "host PASS", "host FAIL: <why>" or "host ABORT: INVALID, <what it waited for>".
// Reds: chat_rich_nocap (the effect runs past the cap), chat_line_nobudget (a step animates past its budget).

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::chat_drill_rich {

// Advance this peer's phases; called by chat_drill while its arm is `rich`. Game thread.
void Tick(coop::net::Session* session);

// The session ended: the phases start over.
void OnDisconnect();

}  // namespace coop::dev::chat_drill_rich
