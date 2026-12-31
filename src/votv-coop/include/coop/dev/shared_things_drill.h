// coop/dev/shared_things_drill.h -- [dev] the drill of the things that were each player's own until the host took them:
// coop/world/level_things, coop/props/tool_touch, prop_act's critters, switches, colours,
// held items, honey and the gray's gaze, a guest's births and the scares' props.
//
// shared_things_drill=run on BOTH peers (a host and one guest; the save in the sandbox, where every class loads). The host stands
// the props round the guest's puppet, changes the level things by their own bodies and names the
// props' element ids. The guest uses each thing as a player does, takes the sandbox's tools to them, and goes to a rock candle, a wine
// rack and a warp box. Then it reads its own world once a second and the host holds that against its own.

#pragma once

// A world's line: the level things' digests, what was made, each prop's state, the chrome, the picture's place, the
// meal's heat (the line in each log, a hash of it in the chat, with what is missing there). Not in it: the picture in the sky, the stacker's whole copies, a mesh or a row given by a tool,
// the crystals, the treehouse, the two places' achievements, the fries.
// The host says `rig: VERDICT things PASS|FAIL|INVALID`; a wait that passes its bound says INVALID. Red:
// prop_act_port_ask_off (the guest), whose uses are then not asked. Lines tagged [THINGS-DRILL].

namespace coop::net { class Session; }

namespace coop::dev::shared_things_drill {

// Advances this peer's steps; a latched read when off. Game thread.
void Tick(coop::net::Session* s);

// The session ended: the drill starts over.
void OnDisconnect();

}  // namespace coop::dev::shared_things_drill
