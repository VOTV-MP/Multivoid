// coop/dev/chat_drill_rich.h -- the chat drill's rich arm (ini chat_drill=rich / env VOTVCOOP_CHAT_DRILL; the host
// and client 1): the emoji atlas, the inline effects and their bounds, judged on the host from what the
// chat carried.
//
// Client 1 says two lines, one per drill_chat_pace.h's spacing: "rich [shake]hi :smile:" and a line whose
// [shake] run is longer than the parser's cap. The host reads both from its feed and parses them as the
// chat view does: the first must come out as plain text, "hi " shaking and a shaking :smile:; in the second the
// effect must stop at the cap, the rest drawing plain, with no byte lost. Then the atlas: once the emoji
// are up, the extraction and the texture upload must each have succeeded exactly once. Last, the chat view must
// have met its animated-glyph budget on the long line and never passed it. Each verdict waits for its own
// event (a row in the feed, the atlas's state, a drawn frame).
// [CHAT-DRILL]: "host PASS", "host FAIL: <why>" or "host ABORT: INVALID, <what it waited for>".
// Reds: chat_rich_nocap (the effect runs past the cap), chat_emoji_fail (every atlas load fails, so it ends
// off after its bounded retries), chat_view_nobudget (the view animates past its budget).

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::chat_drill_rich {

// Advance this peer's phases; called by chat_drill while its arm is `rich`. Game thread.
void Tick(coop::net::Session* session);

// The session ended: the phases start over.
void OnDisconnect();

}  // namespace coop::dev::chat_drill_rich
