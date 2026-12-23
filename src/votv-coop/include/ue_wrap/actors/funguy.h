// ue_wrap/actors/funguy.h -- engine access for the Mushroom Duende (npc_funguy_C): the reads of its state, and what a copy
// whose own graph is refused (coop/creatures/npc_mirror_brain) is made to show. Engine-wrapper layer (principle 7): no
// network or coop state. Every call takes a live Duende or null. Game thread.

#pragma once

namespace ue_wrap::funguy {

inline constexpr int kVoiceModes = 3;  // `voicemode`: 0 idle, 1 alert, 2 panic

bool Is(void* actor);

bool Landed(void* funguy);     // `landed`
bool Awoken(void* funguy);     // `awoken`
int  VoiceMode(void* funguy);  // `voicemode`, or -1
bool InGround(void* funguy);   // its animation's `inground`

// BeginPlay's presentation: the mesh attached to `springarm`, as the graph attaches it. Its timers, radii and random yaw are
// left out: they are the host's. False, said once, when it did not run.
bool ApplyBeginPlayPresentation(void* funguy);

// The wake's look: the animation's `inground` cleared, as `awake` clears it.
bool LeaveGround(void* funguy);

// `voicemode` set to `mode` and the Duende's own `setVoice` run, which plays the mode's sound.
bool PlayVoice(void* funguy, int mode);

}  // namespace ue_wrap::funguy
