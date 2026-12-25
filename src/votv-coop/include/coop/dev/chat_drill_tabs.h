// coop/dev/chat_drill_tabs.h -- the chat drill's tabs arm (ini chat_drill=tabs / env VOTVCOOP_CHAT_DRILL; the host and
// client 1, VOTVCOOP_CAN_DIR on both): the tabs over the chat, their unread counts and what each keeps.
//
// The host sets the role-play preset. Client 1's strip has two tabs. The host says a line out of character: the shut
// chat shows it with its tag, and it counts as one unread. Tab on an empty line opens that tab, where the line has no
// tag, and client 1's `!a` goes there as typed. The host then says 101 lines in the main tab: the line out of character
// still stands. The host renames the third channel (its tab and line go on), says one more line there and takes it away
// (the full main tab holds that line with its tag and drops the older ones), then sets the default table (no strip). The
// peers order their steps by signal files (harness/autotest/peer_signal.h). Each ends with a PASS line tagged
// [CHAT-DRILL], client 1 also with `rig: VERDICT chat-tabs`; either FAILs at once, and a wait that runs out is INVALID.
// `[CHAT-DRILL] c1 PICTURE tabs` marks the open tab drawn. Red, on client 1: chat_cap_all (one cap for all tabs) fails
// after the hundred lines.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::chat_drill_tabs {

// Starts this peer's thread once it is ready; called by chat_drill while its arm is `tabs`. Game thread.
void Tick(coop::net::Session* session);

// The session ended: the next one starts the drill over.
void OnDisconnect();

}  // namespace coop::dev::chat_drill_tabs
