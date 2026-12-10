// coop/dev/cremator_fuel_drill.h -- [dev] the cremator's fuel is the host's (`[dev] cremator_fuel_drill=valve|fill|burn|join|cangate`
// on both peers; VOTVCOOP_CREMATOR_FUEL_DRILL). The level's cremator is the host's nearest to its player; both peers name it by a
// hash of its lane key. Each arm says `rig: VERDICT cremfuel ...` where the answer is applied or judged, never on a clock:
//   valve   -- the host writes the machine's fuel and tells it by its own updPour; the client presses the valve as a player does
//              (lookingAt_valve and the press verb), and the copy shows the host's valve (red cremator_valve_ask_off).
//   fill    -- a can the machine's pour filled on the host shows the host's fuel on the client (red cremator_fill_publish_off).
//   burn    -- the host burns coal in the chamber (door shut, lever pulled, the cremator_drill_g2 drive); when its burning list is empty again the copy holds the fuel the
//              burn made (red cremator_burn_mark_off).
//   join    -- (the rig's rejoin) a joiner's copy of a machine whose valve is open, with no fuel and no can so its pour tells nothing
//              after the snapshot, shows the valve at its world-ready (red cremator_fuel_join_off).
//   cangate -- a client's forged records of a can the host holds at 40, claiming 0 and then 100 (not a drop's), land with the host's own content and its can keeps
//              its fuel (red item_contents_red=field_keep_off on the host; the drop's own record is the item_contents drill's dropforge and dropstale).
// A bound only says INVALID, as does a fixture the run does not measure.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::cremator_fuel_drill {

// Per frame. A latched read when the drill is off. Game thread.
void Tick(coop::net::Session* session);

// A session's end: the client's walk is cancelled and its run judged afresh in the next life; a host that finished its legs keeps
// the machine for the joiner.
void OnDisconnect();

}  // namespace coop::dev::cremator_fuel_drill
