// coop/dev/chipscrap_drill.h -- [dev] a client's shovel scoop of a trash pile is the host's (`[dev] chipscrap_drill=scoop`
// on both peers, VOTVCOOP_CAN_DIR one folder for both; run it with --rejoin).
//
// The CLIENT's director walks to a chip pile, a shovel comes into its hand, the camera is aimed until the player's own
// look trace names the pile and the shovel's own use (playerHandUse_RMB) swings. Each peer counts the chip piles and
// registered props within 2 m of the pile's place. The HOST decides on events: its refusal of the ask (FAIL), its run
// of the scoop (it then waits for its own counts to show the pile gone and the scrap born, and for the dig sound to be
// routed to the asker), or the client's word that its own copy was scooped with no ask (FAIL). The client then waits for
// its counts to equal the host's. `rig: VERDICT chipscrap PASS` is the host's; a wait that ends on no event says INVALID.
// The second life (`--rejoin-env VOTVCOOP_CHIPSCRAP_DRILL=joiner`): the joiner counts the place the host names once its
// load tail has quiesced and the host says `rig: VERDICT chipscrap-joiner PASS` when the counts match.
// forge_tool, forge_gone, forge_far: the client sends the ChipScrapAsk itself, past the gate, with no tool in the hand, with
// the eid of a pile the host destroyed (and the place of a live one), or for a pile far beyond reach; the host says
// `rig: VERDICT chipscrap-tool|gone|far PASS` when it refuses for that check's own counted reason, the pile stands and the
// asker heard use_deny. The reds: chip_scrap_host_refuse, _gate_off, _scope_off, and chip_scrap_judge_off=tool|gone|reach.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::chipscrap_drill {

// Per frame. A latched read when the drill is off. Game thread.
void Tick(coop::net::Session* session);

// A session's end: the walk is cancelled; a host that passed keeps its place for the joiner's life.
void OnDisconnect();

}  // namespace coop::dev::chipscrap_drill
