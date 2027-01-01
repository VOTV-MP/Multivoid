// coop/props/prop_act_dingus.h -- the music and the petting of a dingus (Maxwell), as families of prop_act (coop/props/prop_act_families).
//
// coop/props/dingus_sync shares the find. What a player does with a found dingus was their own copy's alone: action 5 switches its
// music on and off, action 6 pets it. The music is a level: a client's press is asked of the host, whose copy runs the game's own
// action, and every copy and a joiner's takes the result, on or off and how loud. The petting is an event: the presser's copy runs
// the game's own action, as it always did, and the sound it made is played on every other copy. Game thread.
#pragma once

namespace coop::prop_act_dingus {

// The red of the drill's music arm (dingus_red=music): a client's press runs on its own copy, unasked, as it did before.
bool MusicOff();

}  // namespace coop::prop_act_dingus
