// ui/hud.h -- the passive coop HUD pass of the ImGui overlay: the video camera's hint, the custom content lines and
// the dev overlays. The voice lines are ui/voice_lines', the nameplate and its chat bubble ui/nameplate_widget's and
// ui/nameplate_bubble's: UMG widgets on the viewport.
//
// A presentation surface on ui::imgui_overlay, like the F1 menu -- but PASSIVE:
// it draws whenever there is something to show, without taking the cursor or
// swallowing input (so the player keeps playing while it overlays). The
// overlay's interactive surfaces (F1 menu, server browser, ...) draw ON TOP of this.
//
// Principle 7: pure presentation. The facts come from game-thread snapshots, such as
// coop::dev::object_overlay's (projected world-object debug labels, dev-toggled).
// This file only draws them via ImGui.

#pragma once

namespace ui::hud {

// True if there is anything to draw. The overlay checks this each frame to decide
// whether to run the HUD pass. Lock-free.
bool IsActive();

// Draw the camera hint, the content lines and the dev overlays. Called inside the
// overlay's ImGui frame (render thread) when IsActive().
void Render();

}  // namespace ui::hud
