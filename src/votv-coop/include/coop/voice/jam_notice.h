// coop/voice/jam_notice.h -- each player's own radio jam, and the host's word of it to that player.
//
// coop/voice/jam drops the radio while the host's game runs an event and tells nobody. This adds two things, both the host's:
//   - a player in another level (a visited map, coop/player/level_visit) has its radio jammed both ways: the host drops the
//     radio frames it sends and sends it none (coop/net/voice_jam's away mask). A client is away while its last pose is below
//     level_visit::kVisitFloorZ, the rule its copy is hidden by, read on every pose; the host while it stands in its visit's map.
//   - each client is told its own jam (ReliableKind::RadioJam: an event, away, or clear) on each change and as it joins.
// This machine's player holding the radio key while jammed hears static and reads "Radio interference" (coop/voice/voice_chat,
// ui/voice_lines) instead of a silence nothing explains. Game thread.

#pragma once

#include <cstdint>

namespace coop::net { class Session; struct RadioJamPayload; }

namespace coop::voice::jam_notice {

// Every pump tick, from voice_chat::Install, voice on or off: caches the session and registers the pose listener once.
void Install(coop::net::Session* session);

// HOST: the event count crossed zero (coop/voice/jam's edge): every client's word again.
void OnJamEdge();

// This machine's player reached its visit's map, or its visit ended (coop/player/level_visit). A client: nothing, the host
// reads it from the pose.
void OnOwnVisit(bool inMap);

// HOST: a joiner reached its world: its word. A leaver: its away bit and its word are forgotten.
void ReplayToSlot(int slot);
void OnPeerLeft(int slot);
void OnDisconnect();

// CLIENT: the host's word.
void OnRadioJam(const coop::net::RadioJamPayload& p);

// Why this machine's player's radio is jammed now: coop::net::kRadioJamEvent and/or kRadioJamAway, 0 = clear. A client's is
// the host's last word.
uint8_t LocalWhy();

// The jam's static, `count` samples at 48 kHz mono.
void MakeStatic(int16_t* out, int count);

}  // namespace coop::voice::jam_notice
