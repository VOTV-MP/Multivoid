// coop/dev/snowman_drill.h -- [dev] a snowman is one for the host and its guest (coop/props/prop_act_snowman, prop_act_snowball).
//
// Two peers, the same row on both (snowman_drill), on a fresh host world. Before the births' catch is live, the host stands
// a finished snowman with a hat, as its save would, so it is in the save the guest loads and in the host's snapshot. Then, each step at the other side's word:
//   look   the guest has that snowman once, at its top stage, its hat on;
//   size   the host's snowball grows and the guest's copy with it; the guest claims it as a push does, and its roll grows the host's;
//   make   the guest's press makes the host's snowman, one on both sides;
//   grow   a bigger snowball hits the guest's copy, and the host's snowman grows, the snowball gone;
//   deck   the guest uses a held rock on the finished snowman, and it has buttons on both sides;
//   swap   the guest uses a second rock and pockets it before the answer: the face is on and the rock is spent;
//   break  a blow by the host's puppet leaves the guest's copy whole, the guest's own breaks the host's snowman;
//   huge   the guest says a third snowball is ten times its size: the host's grows by no more than a roll could.
// The host says rig: VERDICT snowman. A wait that ends on no event says INVALID. Reds: snowman_ask_off, snowball_report_off, snowman_standing_off,
// prop_act_state_off (the size), prop_act_snapshot_off and births_red=brings (the look), snowman_spent_kept (swap, whose FAIL
// lets the later legs run) and snowball_clamp_off (huge): the last two run in one launch. Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::snowman_drill {

void Tick(coop::net::Session* session);
void OnDisconnect();

}  // namespace coop::dev::snowman_drill
