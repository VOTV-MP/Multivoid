// coop/comms/chat_sync.h -- the T-chat wire half, HOST-AUTHORED. The UI half, ui/chat/chat_bar, hands typed text to
// QueueSend (a line that begins with `/` is a command and goes to coop::command_sync), and every receiver renders
// "<nick>: <text>" through coop::chat_feed.
//
// The authority is the host, not the peers. A client's line reaches the host as an INTENT (ChatMessage, client to
// host only) naming its channel. The host decides who hears it (coop/comms/chat_table.h, coop/comms/chat_circle.h):
// a line for everyone is committed to the lobby's record in coop::chat_log with a monotone lineSeq and broadcast, a
// nearby one goes unnumbered and unrecorded to those who hear it. Either is an authored ChatLine, preceded by a
// ChatSpeaker, sent to every one of them INCLUDING the origin. The reason is the ORDER, a threading fact: a relay
// fires on the NET thread at receive time, before the reliable inbox drains on the game thread, so a relay path has no
// point where a lineSeq exists to stamp. The commit and the broadcast have to be ONE act, at ONE authority, on ONE
// thread. MTA reaches the same shape from the other direction: CConsoleCommands.cpp broadcasts a player's own line
// back to them with no exclude argument, exactly as this does.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace coop::net {
class Session;
struct ChatMessagePayload;
struct ChatLinePayload;
struct ChatSpeakerPayload;
}  // namespace coop::net

namespace coop::chat_sync {

// Store the session pointer (net_pump Install per pump tick; cheap).
void Install(coop::net::Session* session);

// True while a session exists + is connected -- the T key only opens the chat
// input during a coop session (chat is meaningless solo). Any thread.
bool SessionActive();

// The one shaping a line takes before the lobby records it: a strict UTF-8 decode check, then
// coop::text::SanitizeUtf8, then trim and the payload byte cap. False (and `*out` empty) when the
// input is not well-formed UTF-8 or nothing is left. Pure; any thread.
bool ShapeChatLine(std::string_view raw, std::string* out);

// The un-gated selftest of ShapeChatLine on pinned lines, run once per session start. Logs
// `chat-line selftest: ALL PASS (N checks)` or one `FAIL` line per failing case.
bool RunChatLineSelftest();

// The un-gated selftest of the line numbers a client keeps to show no line twice, run beside the one above. Logs
// `chat-seen selftest: ALL PASS (N checks)` or one `FAIL` line per failing case.
bool RunSeenLinesSelftest();

// The channel a plain line of this machine names: the main channel of its table, or 0 on a guest that
// holds no table of its host's yet. Any thread.
uint16_t PlainChannel();

// The last line this host committed: how many it has committed since the process began, whose the last was, the slots
// it was sent to or shown for and its channel. A drill judges it. Game thread.
struct Committed {
    uint32_t count = 0;
    uint8_t  slot = 0;
    uint32_t reached = 0;
    uint16_t channel = 0;
};
Committed LastCommitted();

// Queue a chat line to the channel `channelId` (0 = the main one). UTF-8 in, trimmed and length-capped
// inside; an empty or whitespace-only line is dropped. On the HOST this decides who hears it and sends
// it; on a CLIENT it sends the intent and waits for the host's authored row, so a client's own line
// appears after one round trip rather than instantly. No optimistic echo is drawn: echoing locally and
// reconciling against the authored row by a client-side message id is purely additive, and stays unbuilt.
//
// Safe from any thread: this posts onto the game thread.
// Every OnReliable below runs on the game thread, in the event_feed drain.
void QueueSend(uint16_t channelId, const std::string& utf8Text);

// A plain line: QueueSend to PlainChannel().
void QueueSend(const std::string& utf8Text);

// HOST receiver: a client's chat INTENT, its raw bytes and the transport's slot. Judged first by the
// sender's chat rate (coop/comms/chat_rate.h: a refused line is dropped for good, with no answer), then
// by the mute (coop/moderation/mute.h: a muted player's line is dropped and they are told), then its
// length, then its text, then its channel: a channel the table lacks is answered and dropped. A client
// that somehow receives one drops it -- nothing sends ChatMessage to a client any more. Game thread.
void OnReliable(const uint8_t* bytes, size_t len, int senderSlot);

// Each tick, both roles: closes the receipt's refusal window when it has run its span. Game thread.
void Tick();

// CLIENT receiver: the payload of a ChatChannels message, taken by chat_table::OnWire. A table that differs from the one
// the host had sent before is said as a passing line; the first of a session says nothing. Game thread.
void OnTable(const uint8_t* bytes, size_t len);

// CLIENT receivers: the host's authored row, and the speaker binding that precedes it.
// Game thread.
void OnChatSpeaker(const coop::net::ChatSpeakerPayload& payload);
void OnChatLine(const coop::net::ChatLinePayload& payload);

// CLIENT receiver: the payload of a ChatAnswer, judged whole, and said as a passing line of this
// player's own. Game thread.
void OnChatAnswer(const uint8_t* bytes, size_t len);

// HOST: seed a joining peer with the channel table and then the lobby's chat record, oldest first, ONE
// reliable message per line -- never a blob, which would make this the fourth lane where a single
// packet can kill a joining client. A line whose channel the table no longer has is left out. Rides
// ConnectReplayForSlot at world-ready.
void QueueConnectBroadcastForSlot(int slot);

// HOST: the table to every seeded guest, for a caller that has just set it (chat_table::SetHost), and the line that says
// so on the host's own screen when the table differs from the one it last sent or started the session with; then
// chat_table's listeners are told. Game thread.
void BroadcastTable();

// HOST: the table the session starts with is set, and no change is said of it. After chat_table::SetHost, at the
// session's start.
void NoteSessionTable();

// HOST: a slot turned over -- it must be re-seeded before it hears anything live.
void OnSlotDisconnected(int slot);

// Session lifecycle: drop the record and the line numbers a client has applied. Called beside
// chat_feed::Reset() at BOTH of its sites. Game thread.
void Reset();

// Session teardown: drop the session pointer.
void OnDisconnect();

}  // namespace coop::chat_sync
