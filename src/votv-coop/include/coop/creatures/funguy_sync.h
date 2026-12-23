// coop/creatures/funguy_sync.h -- the Mushroom Duende is the host's on every machine.
//
// The gamemode's tickerFunguy mints a Duende (npc_funguy_C) hidden over a random map point; it lands and is shown, stands in
// the ground until a roll or a body near it wakes it, then runs about, punches a player it touches and leaves by a timer. It
// crosses on the NPC lane, but a client's copy ran the rest of its graph for its own machine: it woke, punched and left on its
// own. The copy's graph is now refused whole (coop/creatures/npc_mirror_brain), its BeginPlay's mesh attach redone
// (ue_wrap/actors/funguy), and what the host's shows is sent: that it landed and that it woke (kCueState), and each voice it
// plays (kCueVoice). Its punch on a client's body is delivered as every parked creature's is (coop/creatures/creature_hit).
//
// A cue can arrive before the copy stands (its class still loading, a joiner's copies not born yet): the state is held by
// element id and taken when the copy is bound (OnMirrorReady). Late join: at its world-ready a joiner is sent the state of
// every Duende that has landed. Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct EventCuePayload;
}  // namespace coop::net

namespace coop::funguy_sync {

// The EventCue ids; the cue registry's ids are append-only.
inline constexpr uint32_t kCueState = 164;  // x = the Duende's element id, y = its state (1 landed, 2 awake)
inline constexpr uint32_t kCueVoice = 165;  // x = the Duende's element id, y = the voice mode it plays (0, 1 or 2)

// [dev] False with the red funguy_sync_off: the Duende is no parked family and nothing of it is sent, as before.
bool Active();

// Caches the session and takes the host's watches (once per process). Called each time the install fanout runs.
void Install(coop::net::Session* session);

// CLIENT: one of the two cues; false for any other cue.
bool OnCue(const coop::net::EventCuePayload& p);

// CLIENT: a Duende's copy is bound and its graph refused: it takes the state held for it.
void OnMirrorReady(void* funguy);

// HOST: every landed Duende's state, to a joiner at its world-ready (coop/session/connect_replay).
void SendJoin(int slot);

void OnDisconnect();

// [dev] CLIENT: the host's voices played on a copy here, since the process began.
uint32_t DevVoicesShown();

}  // namespace coop::funguy_sync
