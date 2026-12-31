// coop/moderation/mute.h -- the host's mute: the three verbs, the gates on lines, voice and new names, and what each
// muted player is told.
//
// A mute is one record of coop/moderation/mute_list, keyed by the proved player id. The gates ask that store at
// every use, so there is no copy per slot to go stale: a chat line at its receipt, a voice frame on the net
// thread before it is stored or relayed. What the screens show is the roster row's flag, and what the muted
// player is told is a MuteNotice; both are conformed at the events (a verb, a Join, a world coming up and the
// store's earliest end), never on a pulse.
//
// A verb takes its maker: the guest's proved id, or "" for the host. A guest changes nothing on a mute the host
// made (HostsRecord), a mute of an ended record apart (coop/moderation/record_maker).
//
// Everything runs on the GAME THREAD but VoiceMuted. A verb acts only inside a running hosted session and, as
// the other moderation verbs do, never asks the permission system.

#pragma once

#include "coop/moderation/moderation.h"

#include <cstdint>

namespace coop::net {
class Session;
}

namespace coop::moderation::mute {

// Mute the captured player until `untilUnix` (0: until someone lifts it), or replace their mute. `reason` (may
// be null) is stored cut to the record's size and is what they are told. NoSession, Gone for a token whose seat
// changed hands, NoId for a player with no proved id, else Done.
ModResult Mute(const PlayerToken& token, long long untilUnix, const char* reason, const char* by);

// Mute a player id nobody need hold; `id` is 32 lower-case hex, NoId for anything else. `nick` (may be null) is
// kept for the admin's reference. A player seated under that id is muted at once.
ModResult MuteOffline(const char* id, const char* nick, long long untilUnix, const char* reason, const char* by);

// Lift a mute. NotMuted for an id the store does not hold.
ModResult Unmute(const char* id, const char* by);

// The host's view of one seated slot: its roster flag follows the store, and once its world is up its player is
// told what they were not told yet (muted, with the end and the reason, or lifted). A call that changes nothing
// sends nothing. Called from the verbs, from the Join once the id is set, and when a joiner's world is up.
void ConformSlot(int slot);

// Every tick: when the store's earliest end has come, drop the ended mutes and conform every seated slot.
void HostTick();

// The chat gate for a client's line: true when it is refused. A muted player is told so, without the reason, and
// with somebody muted a slot with no proved id is refused too.
bool RefuseLine(coop::net::Session& session, int slot);

// The gate for a client's new name asked for during the session. Held: the roster says they are muted, so the name
// waits for the mute's end. Refused: somebody is muted and this slot has no proved id, as a line of theirs would be.
enum class NameGate : uint8_t { Open, Held, Refused };
NameGate GateName(coop::net::Session& session, int slot);

// Tells `slot`'s player that their new name waits for the end of their mute.
void TellNameHeld(coop::net::Session& session, int slot);

// The voice gate, NET THREAD (NetHooks::voiceMuted): true drops the frame. With nobody muted it is one relaxed
// load. A stop marker is never dropped, since it is never decoded. With somebody muted a slot with no proved id
// is refused.
bool VoiceMuted(coop::net::Session& session, int slot, bool stopMarker);

// What the gates did for each slot since the process started. Any thread.
struct GateCounts {
    uint32_t linesRefused = 0;
    uint32_t framesRefused = 0;
    uint32_t stopsPassed = 0;  // stop markers of a muted speaker, let through
};
GateCounts CountsFor(int slot);

}  // namespace coop::moderation::mute
