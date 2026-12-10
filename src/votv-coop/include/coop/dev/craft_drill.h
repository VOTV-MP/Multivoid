// coop/dev/craft_drill.h -- [dev] a client's craft at a workbench is the host's, and the host's book reaches the client
// (`[dev] craft_drill=craft|join` on both peers; VOTVCOOP_CRAFT_DRILL).
//
// The HOST stands a workbench two metres ahead with one iron ingot in its box and waits for the client's puppet beside it (the
// client's director walks it); it says "ask now" (a DevDrillMarker word, tag kCraft, the bench's element id). The CLIENT picks
// ironIngotScrap at its mirror, as the menu does, and sends a marker behind its CraftAsk. The host judges its own counters (a
// refusal says INVALID, no craft run says FAIL), waits for its world to settle and says "done". The client waits for its
// mirrors and says PASS when its save holds the recipe, FAIL when it does not. Every verdict is `rig: VERDICT craft ...`, a
// peer that said one tells the other to stop, and a bound says INVALID only. Reds: craft_ask_off, craft_recipe_live_off.
// join (with the rig's rejoin): life 1's client judges the mirrors only and logs `client join life 1 DONE`. In life 2 the host,
// while the new client is connected and not yet world-ready, crafts a second recipe (cementToPaper) on its own bench, so the
// save the joiner was admitted with cannot hold it. The joiner reads its save at its world-ready (INVALID when it already
// holds the recipe), and once the host says its world is whole (its slot world-ready, its prop snapshot closed) says PASS when
// its save holds the recipe, which only the world-ready replay of the host's list can have taught it, FAIL when it does not.
// Its red is craft_recipe_join_off (host).

#pragma once

// kind: craft's arm at a portable bench (prop_workbench_portable_C, a prop_workbench_C kind that crafts through the
// workbench's craftItem), with craft's verdicts. Its red is craft_bench_kinds_off (both peers).

namespace coop::net { class Session; }

namespace coop::dev::craft_drill {

// Per frame. A latched read when the drill is off. Game thread.
void Tick(coop::net::Session* session);

// A session's end: the client's walk is cancelled and its run judged afresh in the next life; a host that made the craft keeps
// it for the joiner.
// HOST: the world of the client in slot `peerSlot` was just cut for its join (coop/save/join_capture). A latched read when off.
void NoteCaptured(int peerSlot);

void OnDisconnect();

}  // namespace coop::dev::craft_drill
