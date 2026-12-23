// ui/hud.h -- the passive HUD pass of the ImGui overlay: the dev overlays, and nothing a player reads. A player's lines
// are UMG widgets on the viewport (ui/voice_lines, ui/net_stats_panel, ui/nameplate_widget and ui/nameplate_bubble) or
// rows of the game's own hint feed (coop/notice/hint_feed).
//
// A presentation surface on ui::imgui_overlay, like the developer menu -- but PASSIVE:
// it draws whenever there is something to show, without taking the cursor or
// swallowing input (so the player keeps playing while it overlays). The
// overlay's interactive surfaces (developer menu, server browser, ...) draw ON TOP of this.
//
// Principle 7: pure presentation. The facts come from game-thread snapshots, such as
// coop::dev::object_overlay's (projected world-object debug labels, dev-toggled).
// This file only draws them via ImGui.

#pragma once

namespace ui::hud {

// True if there is anything to draw. The overlay checks this each frame to decide
// whether to run the HUD pass. Lock-free.
bool IsActive();

// Draw the dev overlays. Called inside the
// overlay's ImGui frame (render thread) when IsActive().
void Render();

}  // namespace ui::hud
