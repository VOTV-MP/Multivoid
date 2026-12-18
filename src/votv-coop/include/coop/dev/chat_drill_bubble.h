// coop/dev/chat_drill_bubble.h -- the chat drill's bubble arm (ini chat_drill=bubble / env VOTVCOOP_CHAT_DRILL; the host
// and client 1): an overhead chat bubble draws a line's emotes and its [shake] run, judged on the host from what the
// pieces the native bubble built hold (ui/nameplate_bubble.h, ReadProbe), never from pixels.
//
// The host says "[chat-drill] host load" at once, which puts a line in its feed, then waits for the game's emoji table
// to settle (the bubble's emotes are its brushes) and for client 1's nameplate to be on its screen (the puppet-frame
// rig frames it). Then it arms the bubble probe for the exact line client 1 will say (so no other line of client 1 is
// judged) and says "[chat-drill] host go". Client 1 says that line's cue and sends ONE line, ":smile: :smile:spin
// [shake]rich bubble[/shake]", and prints "[CHAT-DRILL] c1 BUBBLE SAID". The host's verdict is decided by an event:
// the first tick that shows c1's bubble past its pop-in with the emoji table settled. PASS when that bubble holds an
// emote, an emote with an effect and an animated run; FAIL otherwise, and when the table ended off.
// [CHAT-DRILL]: "host PASS", "host FAIL: <why>" or "host ABORT: INVALID, <what it waited for>", with the same
// ending as `rig: VERDICT chat-bubble PASS|FAIL|INVALID`. A client prints "c1 ABORT: INVALID, ..." when the go never came.
// Red: chat_bubble_rich_off (the bubble draws plain text), which must end FAIL.

#pragma once

#include <string_view>

namespace coop::net { class Session; }

namespace coop::dev::chat_drill_bubble {

// The host's cue, found by its head, and the one line client 1 says on it. A bubble shows the line without the
// speaker's name. The nameplate drill's bubble arm says the same line on the same cue.
inline constexpr std::string_view kGoHead = "[chat-drill] host go";
inline constexpr std::string_view kBubbleLine = ":smile: :smile:spin [shake]rich bubble[/shake]";

// True once the host's cue line is in this peer's chat feed. Game thread.
bool SawGo();

// Advance this peer's phases; called by chat_drill while its arm is `bubble`. Game thread.
void Tick(coop::net::Session* session);

// The session ended: the phases start over.
void OnDisconnect();

}  // namespace coop::dev::chat_drill_bubble
