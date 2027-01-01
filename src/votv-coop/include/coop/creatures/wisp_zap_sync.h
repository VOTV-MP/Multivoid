// coop/creatures/wisp_zap_sync.h -- the Thunder Wisp's zap is seen by every player.
//
// The Wisp (HoelUfo_C) is the host's; a client's copy is a mirror whose tick is parked, so only the host's attackBeam spawns
// the zap (hoelUfoAttack_C), whose BeginPlay draws its beam (SetBeamTargetPoint), thunders, and ignites, damages and pushes
// what it struck. A client saw none of it. HOST: the zap's beam call is a pre hook's event; it sends the zap's place and
// the beam's end (EventCue 174, then 175). CLIENT: the second spawns a zap there aimed at a marker, so its beam and
// thunder play, its ignite and damage find no object, and its push (RadialForceComponent::FireImpulse) is refused. A hit on
// a client's body is the host's zap's, delivered (coop/creatures/creature_hit). A zap is a moment: a joiner after it is sent
// none. Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct EventCuePayload;
}  // namespace coop::net

namespace coop::wisp_zap_sync {

// The EventCue ids; the cue registry's ids are append-only.
inline constexpr uint32_t kCueZapFrom = 174;  // the zap's place
inline constexpr uint32_t kCueZapTo = 175;    // the beam's end; shows the zap 174 placed

// Takes the session and puts the two hooks on. Called on every pump tick, which is the retry while a row has not
// resolved; once both are on it stores the session alone. Game thread.
void Install(coop::net::Session* session);

// A client's receiver: true when the cue was this lane's.
bool OnCue(const coop::net::EventCuePayload& p);

void OnDisconnect();

// The zaps whose beam this peer drew this session: the host's own, or a client's shown ones. The wisp zap drill's
// count. Any thread.
uint32_t DevZapCount();

// CLIENT: the zaps the host told this peer of this session, both cues taken, shown or not. The drill's count. Any
// thread.
uint32_t DevCueCount();

}  // namespace coop::wisp_zap_sync
