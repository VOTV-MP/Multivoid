// coop/dev/physmods_drill.h -- [dev] the physical-modules drill on the desk's slots and one of its radar panel's: the
// host takes the module that is used, on the host and two clients, one of which leaves and rejoins.
//   HOST    -- before anybody joins, plugs a module into F and takes it out. Then each step: a client uses one from the
//              hand on A, carries one into B, drops one onto C, throws one at D, takes A out with B emptied; both use on
//              A and both take it out in one step; the host uses and takes on E; a client uses one on the radar's first
//              slot; F is changed while a client is away, which rejoins.
//              After each step every peer must show the slot, and the count of every module (slots, world, the host's
//              hand and bag, each client's) must be what it was.
//   CLIENTS -- do the host's words as a player does (the director's walk, the grab, the game's use, drop, fire and E)
//              and report what they read. A use from the hand logs how long the slot took to fill.
// One verdict, `rig: VERDICT modules`, said by the host; a time bound only says INVALID. Red arms: module_end_off,
// module_make_off, module_birth_touch (host; a client's module ends with no ask), module_ask_off, module_guard_off
// (clients); armed reds must all be seen, and each is said in FAIL wording as it shows.
// Every peer keeps its desk cold, so no plug or take explodes it. Run: physmods_drill=1 on all three (--clients 2), with
// --rejoin --rejoin-marker "the away client may leave now" --rejoin-when "F changed while the client is away".

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::physmods_drill {

bool IsEnabled();

// Game thread, once per pump tick; a single bool read when off.
void Tick(coop::net::Session* session);

// The session's end: the run starts over in the next.
void OnDisconnect();

}  // namespace coop::dev::physmods_drill
