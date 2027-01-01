// coop/props/prop_act_snowman.h -- the snowmen's drill seams (coop/props/prop_act_snowman.cpp says how a snowman is shared).
// A snowman that stood in the host's world before its session is enrolled by the world-actor lane's walk over what stood
// (coop/world/world_actor_sync).

#pragma once

namespace coop::prop_act_snowman {

namespace dev {   // called only from src/coop/dev/
// GUEST: the next decoration's answer is kept and its effects wait, so that the drill acts between the ask and the answer;
// AnswerHeld says it is in and ReleaseAnswer runs it. Game thread.
void HoldAnswer();
bool AnswerHeld();
void ReleaseAnswer();
}  // namespace dev

}  // namespace coop::prop_act_snowman
