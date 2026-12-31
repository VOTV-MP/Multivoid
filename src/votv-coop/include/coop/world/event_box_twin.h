// coop/world/event_box_twin.h -- two event boxes the game's map gives one key, told apart.
//
// TB_event_bigmRoar and TB_event_paperGray carry the same key, and the game finds an object by its key. So both events'
// activators arm the one box the key finds first, and a load writes both boxes' saved states, their targets included, into
// one box, not always the same: afterwards one event fires as the other, or not at all. In a session every peer parts them once in each world,
// a client after its save is loaded: each activator is pointed at the box of its own name, and each box has the state of
// its own target. Nothing new is saved. Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::event_box_twin {

void Tick(coop::net::Session& session);

}  // namespace coop::event_box_twin
