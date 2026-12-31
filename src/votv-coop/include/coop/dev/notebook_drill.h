// coop/dev/notebook_drill.h -- [dev] a notebook's page is written at one peer's editor and read on the others.
//   HOST     -- drops a prop_notebook_C beside the client and seeds its first page. While the client holds the
//               claim it presses the open on its own copy (the claim sends its editor out), reads the page the
//               client typed and left open (the publish at the editor's commit), asks its rule about a slot that
//               is not the holder (refused), reads the page the client closed with (taken from the slot still
//               holding), and, once the claim is released, asks the rule again (any slot's record is taken).
//   CLIENT   -- walks to the notebook, opens it, commits two changes through the editor's commit handler (the
//               first publishes at once, the second within 2 s is held to the next commit), waits for the host's
//               word, then writes a last page and closes with the editor's own quit, and requires the release
//               to have ended on the host's answer. A client that finds that page written only reads it.
//   OBSERVER -- a further client reads the last page as it crosses, or from the snapshot.
// Lines tagged [NOTE-DRILL]: a PASS per leg and judging peer; "FAIL" is the lane failing a step, "ABANDONED" the drill
// unable to do its part; "<peer> DONE" ends each peer, "client LIFE DONE" a first life a rejoin follows. Ini:
// notebook_drill=run on every peer; rejoin when the client comes back; red closes with the game's discard. drop and
// drop_red are the drop arm (notebook_drill_drop.cpp, client with drop_record_withheld=1): `rig: VERDICT notebook-drop`.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::notebook_drill {

// Game thread, once per pump tick; a latched string compare when off.
void Tick(coop::net::Session* session);

// The per-session half: a rejoin's peers run their legs again.
void OnDisconnect();

}  // namespace coop::dev::notebook_drill
