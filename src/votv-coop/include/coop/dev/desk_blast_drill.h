// coop/dev/desk_blast_drill.h -- [dev] the drill of the blasts of a desk that is on (the save's cold swap rule), on the
// host and two guests. The host's script is desk_blast_drill.cpp, the guests' half desk_blast_drill_guest.cpp. Slots are
// filled and emptied with the desk cold; its switch is written back before each act, and every peer must read it hot.
// Guest 1 presses E on a filled slot, uses its hand's module on an empty one, drops one before a third, throws one at a
// fourth, and lets one go far from the desk that the host then puts before a fifth. The host takes that one up in
// its grip and puts it there itself. Guest 2 only stands by.
// Judged by what is counted: the asks sent, accepted and refused, the blasts the host ran, the blasts each guest was shown, the
// slot, the number of modules, and the last accepted blast's sender, class and place. A step is judged at a refusal, or
// once every ask is judged and the counts have stood still for 2 s; a time bound only says INVALID. One verdict, `rig: VERDICT desk-blast`, said by
// the host. Red arms: desk_blast_off (the guests), desk_touch_off and module_hand_keep (the host); armed reds must all be seen.
// Run: desk_blast_drill=1 on all three (--host-fresh --clients 2), with the cold swap rule left on, its default.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::desk_blast_drill {

bool IsEnabled();

// Game thread, once per pump tick; a single bool read when off.
void Tick(coop::net::Session* session);

// The session's end: the run starts over in the next.
void OnDisconnect();

}  // namespace coop::dev::desk_blast_drill
