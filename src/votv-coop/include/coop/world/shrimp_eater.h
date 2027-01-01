// coop/world/shrimp_eater.h -- the Arirals eat a shrimp no player is near or watching.
//
// shrimpEaterMaster_C's `eat`, every 15 s, takes the shrimp nearest the last one it ate and, unless player 0 is within
// 100 m of that spot or the shrimp was rendered in the last 5 s, plays the eat sound, leaves an empty pack and destroys
// the shrimp. Every peer ran its own against its own player: a client's eat destroyed the shrimp for everyone through
// the prop destroy seam, and its empty pack stayed on that client. CLIENT: its `eat` is refused. HOST: its `eat` is
// also refused while a client's player is within 100 m of that spot, or has the shrimp in view at that moment, within
// 60 degrees of its streamed aim and 300 m; the host's player stays the game's own check. The one difference from the
// game's 5 s window: a guest who has just turned away no longer keeps the shrimp. Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::shrimp_eater {

// The session, and the watch on the eat: asked once.
void Install(coop::net::Session* session);

}  // namespace coop::shrimp_eater
