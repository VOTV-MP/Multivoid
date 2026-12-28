// ue_wrap/actors/creature_voice.h -- the sound timers a creature's BeginPlay arms, for a copy whose BeginPlay is refused.
// Each names the creature's own event, which sounds and then arms itself again. Engine-wrapper layer (principle 7):
// reflected calls, with no gameplay, network or coop state. Game thread. Implementation: src/ue_wrap/actors/creature_voice.cpp.

#pragma once

namespace ue_wrap::creature_voice {

// grayTest_C's `sound`, 5 to 10 s ahead and looping: the hum. False, and said once, when it was not armed.
bool ArmGrayHum(void* gray);

// tentacleBall_C's `goTalk`, 15 to 30 s ahead: the chatter, which reads the ball's `anim`. False, and said once, when it was
// not armed.
bool ArmBallChatter(void* ball);

}  // namespace ue_wrap::creature_voice
