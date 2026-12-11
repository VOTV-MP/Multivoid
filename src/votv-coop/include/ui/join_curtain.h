// ui/join_curtain.h -- the instant-world UPPER layer: the SHORT curtain.
//
// A full-viewport opaque cover the joining client raises when its world STARTS LOADING and fades
// out once the primary world is assembled (SnapshotComplete plus the spawn drain, which is not
// full quiescence). It hides the client's own save load-in, the camera settle, the spawn burst and
// the reposition jumps the engine makes with its own actors, and the wait for the host's bracket,
// which is the host's to spend and can be long. Lifting about two seconds before quiescence costs
// no blank screen: the world fades in assembled and the tail resolves under mirror_defer.
//
// It draws on the ImGui BACKGROUND draw list -- over the world, under the loading panel -- so the
// panel stays legible above it. Ours, not the engine's ClientSetCameraFade, whose coop semantics
// are unpredictable. The REQUEST (raise, lift, drop) is the join's and lives in
// coop/session/join_curtain_state, written by any thread; this file owns the fade, which reads ImGui's
// clock, so Render, inside a frame, takes the recorded dismissal and runs the fade on the DX Present
// hook. Lifecycle and measurements: docs/join.md.

#pragma once

#include <cstdint>

namespace coop::join_curtain {

// True while the cover is up, has a dismissal recorded that no frame has taken yet, or is still fading
// (alpha > 0). False once Render has finished the fade. The overlay's render gate reads it, so a recorded
// dismissal keeps frames coming until Render takes it.
bool IsActive();

// True while the cover is up or its dismissal is recorded and the fade has not begun, so Render has not
// yet taken it. False while fading and once hidden. Any thread.
bool AwaitingFade();

// How many Render calls have finished (a frame the cover had its say in). A reader that sees the count rise
// sees that frame's transition. Any thread.
uint64_t RenderPasses();

// Draw the full-viewport cover at the current alpha. Call every frame from the imgui overlay, inside the
// frame; no-op when inactive. Uses ImGui::GetTime() for the fade clock.
void Render();

}  // namespace coop::join_curtain
