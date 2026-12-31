// coop/props/prop_act_self.h -- a client's verb on its own player (a family of prop_act, coop/props/prop_act_families): a bunny
// egg's last bite, an eaten banana's, food box's or coffee's leftover, the car keys' alarm and a rune altar's check, run by the host. Game
// thread.
#pragma once

namespace coop::net { struct EventCuePayload; }

namespace coop::prop_act_self {

// CLIENT: the host's car alarm, an event cue of this family's: this copy sounds its own car. True when the cue was this one.
bool OnCue(const coop::net::EventCuePayload& p);

}  // namespace coop::prop_act_self
