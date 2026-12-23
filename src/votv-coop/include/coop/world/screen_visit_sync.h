// coop/world/screen_visit_sync.h -- the main desk's two visitors reach every player.
//
// Saving one signal or another on the main desk mints a visitor: the TARDIS (tardis_C) at a fixed spot outside, which
// appears with its sound after its `delay` and leaves 10 s after anything enters its sphere; and a Mushroom Duende on the
// base toilet (shitDuende_C), which fades once a camera sees its eyes. The save runs on the host alone, a client's press
// included (coop/interactables/desk_verb_intent), so the visitors stood on the host alone. HOST: the TARDIS's appearing and
// its leaving are sent at its place, and the Duende's birth. CLIENT: an appearing makes a TARDIS here and runs its appear in
// the same call, its own wait never ending; a leaving runs its own leave, and its own sphere is refused (coop/world/spawn_authority), as the host's sphere takes every
// player's body. The Duende is made on this machine's toilet and fades when this player sees it: a scare each player meets
// on their own. Late join: at its world-ready a joiner is sent the TARDIS if it has appeared and not begun to leave, and the
// Duende if it has not begun to fade. Nothing is kept: the actors themselves are the state. Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct EventCuePayload;
}  // namespace coop::net

namespace coop::screen_visit_sync {

// The EventCue ids; the cue registry's ids are append-only. Each carries the visitor's place.
inline constexpr uint32_t kCueTardisShow  = 166;  // the TARDIS appears
inline constexpr uint32_t kCueTardisLeave = 167;  // the TARDIS leaves
inline constexpr uint32_t kCueDuende      = 168;  // a Duende sits on the base toilet

// Caches the session and takes the host's watches (once per process). Called each time the install fanout runs.
void Install(coop::net::Session* session);

// CLIENT: one of the three cues; false for any other cue.
bool OnCue(const coop::net::EventCuePayload& p);

// CLIENT: how many of the host's leaving cues this process has handled; the drill reads it.
uint32_t LeaveCues();

// HOST: the visitors that stand, to a joiner at its world-ready (coop/session/connect_replay).
void SendJoin(int slot);

}  // namespace coop::screen_visit_sync
