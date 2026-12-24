// ue_wrap/actors/creature_look.h -- the presentation a creature's BeginPlay sets up, for a client's mirror whose BeginPlay is
// refused (coop/world/spawn_authority: those BeginPlays also start the creature's own decisions). Each Apply reproduces the
// look and the sound only: never a move, a target or a spawn. Engine-wrapper layer (principle 7): reflected calls, no
// gameplay, network or coop state. Game thread. Implementation: src/ue_wrap/actors/creature_look.cpp.

#pragma once

namespace ue_wrap::creature_look {

// grayTest_C: the character mesh attached to the `SpringArm` (every rule KeepRelative, bodies welded, as the graph
// attaches it) and the Gray's own `sound` event armed 5-10 s ahead, looping, as BeginPlay arms it. That event activates
// the `Audio` hum and arms itself again, so each machine's Gray hums for its own listener. Its wander, its team gather and
// its camera loop are not reproduced. True when every step ran; false, said once per step, when one did not.
bool ApplyGray(void* gray);

// tentacleBall_C: the mesh attached to the `SpringArm` as above, `anim` set to the mesh's animation instance when it is
// the ball's AnimBP (the chatter reads it), and the ball's own `goTalk` armed 15-30 s ahead, as BeginPlay arms it; that
// event chatters and arms itself again. Its `loop` ambience starts on its own (the component auto-activates); its move,
// its buddies and its speed are not reproduced. True when every step ran; false, said once per step, when one did not.
bool ApplyTentacleBall(void* ball);

// [dev], for the drill: is the mesh attached to the SpringArm?
bool MeshOnArm(void* character);

}  // namespace ue_wrap::creature_look
