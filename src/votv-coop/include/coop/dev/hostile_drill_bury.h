// coop/dev/hostile_drill_bury.h -- the bury_dig drill arm, proving the host's judge of a client's dig refuses what it may not
// grant, each for its own reason. Defensive testing of OUR OWN mod, per coop/dev/hostile_drill.h; nothing here ships enabled.
//
// The client first stands on ground the dig takes: the director walks it up to a mound of the host's (coop/dev/bury_mound_walk, as the
// dig_reveal arm does), since a fresh game's spawn spot has no such ground within the host's reach and a mound is only ever spawned on it.
// A joined client sends five forged kinds of BuryAsk Dig through the lane's own send, each at a place it reads from its own world, and
// the CLIENT judges at each answer (the sender decides: the host's word is the evidence): with an empty hand (refused: hand), with
// the shovel in hand but 80 m away (far), in the air above it (ground), at a good place twice at once (the first is granted, the second
// is refused: fast), and asks one at a time, each after the last one's outcome, until the host's count of its living holes is full (the
// 65th is refused: cap; a refusal for pace inside the fill is asked again, not judged). A hole
// the host makes for an ask that must be refused is the arm's FAIL, said at that hole's birth on this client. The red is the host's
// bury_judge_off, which grants every ask.
// The verdict is the family's marker line: PASS at INFO, FAIL and INCONCLUSIVE at WARN with a colon after the verdict, which is what the
// rig matches (hostile_drill.cpp, Fail). A hole copy this client could not make says INCONCLUSIVE, never a judge FAIL.

#pragma once

#include <string>

namespace coop::net { class Session; }

namespace coop::dev::hostile_drill::bury {

enum class Arm { None, BuryDig, BuryUse };

// The arm a config value names; None for a value that is not ours.
Arm ArmOf(const std::string& value);

// The arm's name, for the verdict markers.
const char* ArmName(Arm a);

// Client (sender and judge), game thread: once this peer's own join is over, the five steps, each ended by the host's answer.
void TickClient(coop::net::Session* s, Arm a);

// Host, game thread, every pump tick: the bury_use arm's holes (the bury_dig arm has none to stage).
void TickHost(coop::net::Session& s, Arm a);

// Back to the un-armed state (disconnect / re-arm).
void OnDisconnect();

}  // namespace coop::dev::hostile_drill::bury
