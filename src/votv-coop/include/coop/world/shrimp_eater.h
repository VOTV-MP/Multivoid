// coop/world/shrimp_eater.h -- the Arirals eat a shrimp no player is near or watching.
//
// shrimpEaterMaster_C's `eat`, every 15 s, takes the shrimp nearest the last one it ate and, unless player 0 is within
// 100 m of that spot or the shrimp was rendered in the last 5 s, plays the eat sound, leaves an empty pack and destroys
// it. Every peer ran its own against its own player. CLIENT: its `eat` is refused. HOST: each attempt of its eat also
// keeps the shrimp while a client's player is within 100 m of the eater's last spot, or has the shrimp in view; the
// host's player stays the game's own check, and a host without clients plays the game's own rule. Two differences from
// the game: the view is a cone, within 60 degrees of the aim and out to 300 m, with no test for walls; and it is asked
// at that moment, not over the last 5 s. Nothing is kept between eats, so a joiner needs no seed, and a client keeps
// shrimp from the moment its body stands on the host. Game thread.

#pragma once

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::shrimp_eater {

// The session, the hook on the rendered check and the watch on the eat: asked once.
void Install(coop::net::Session* session);

// Why a shrimp was kept from the Arirals here: on a client every eat is refused (the host's Arirals eat); on the host
// an attempt is answered for a client's player near the spot or with the shrimp in view.
enum class Refusal : uint8_t { ClientsOwn, Near, InView, kCount };

// How many eats (a client) or attempts (the host) this process refused for `why`, since it started. Game thread.
uint64_t Refusals(Refusal why);

}  // namespace coop::shrimp_eater
