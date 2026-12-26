// coop/creatures/creature_shove.h -- the props a creature's shove may have pushed move on the guests.
//
// A shove is a force the creature's own graph gives, and only the host's creature runs it. The lane that sees the
// shove run names the actors in its reach before the force has moved them; each prop among them that has moved by a
// moment later is streamed until it rests, as a body's push is (coop/props/prop_drive_host).
//
// Coop layer; game thread.

#pragma once

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::creature_shove {

// Once per process the room for the noted props; called every pump tick. Game thread.
void Install(coop::net::Session* session);

// Host, right after the shove ran: note the props among `actors` that no stream drives and no hand holds, with where
// they lie. The caller asks that a guest is connected. Game thread.
void Note(void* const* actors, int32_t n);

// Host: the noted props that moved are streamed. Costs one size check when nothing is noted. Game thread.
void Tick();

// The noted props are dropped. Game thread.
void OnDisconnect();

}  // namespace coop::creature_shove
