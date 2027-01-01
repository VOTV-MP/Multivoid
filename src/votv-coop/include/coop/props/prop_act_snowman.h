// coop/props/prop_act_snowman.h -- the snowmen that stand in the host's world before its session (coop/props/prop_act_snowman.cpp
// says how a snowman is shared).
//
// A snowman of the host's save is loaded before the session starts, so the catch of the host's births never saw it, and a guest's
// save load of it is refused (coop/world/shared_births). The host enrols what stands once its world has settled, so the join
// snapshot carries it.

#pragma once

namespace coop::net { class Session; }

namespace coop::prop_act_snowman {

// HOST: what stands is enrolled, once a session. Game thread, once a tick.
void Tick(coop::net::Session& session);

namespace dev {   // called only from src/coop/dev/
bool StandingWalked();   // HOST: this session's walk of what stood has run. Game thread.
// GUEST: the next decoration's answer is kept and its effects wait, so that the drill acts between the ask and the answer;
// AnswerHeld says it is in and ReleaseAnswer runs it. Game thread.
void HoldAnswer();
bool AnswerHeld();
void ReleaseAnswer();
}  // namespace dev

}  // namespace coop::prop_act_snowman
