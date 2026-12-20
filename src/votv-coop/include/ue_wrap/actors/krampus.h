// ue_wrap/actors/krampus.h -- engine access for Krampus (npc_krampus_C): the part of its BeginPlay a client's mirror needs, the
// mirror's own Blueprint graph being refused (coop/creatures/npc_mirror_brain). Engine-wrapper layer (principle 7): reflected
// calls, no gameplay, network or coop state. Game thread. Implementation: src/ue_wrap/actors/krampus.cpp.

#pragma once

namespace ue_wrap::krampus {

// BeginPlay's presentation, reproduced: the character mesh attached to the `lag` component (every rule KeepRelative, bodies
// welded, as the graph attaches it) and the "Krampus is here" hint on this machine's HUD. Its timers (the chase, the
// stab's overlap, the despawn, the safe teleport) and its setEvent are not: they are the host's Krampus's, and the
// creature event relay carries the host's running-event count. True when both ran; false, said once, when a step did not.
bool ApplyBeginPlayPresentation(void* krampus);

}  // namespace ue_wrap::krampus
