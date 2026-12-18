// ui/hud.h -- the always-on passive coop HUD surface (the chat feed, the voice and radio indicators, the content lines, and
// the dev object-overlay labels). The nameplate and its chat bubble are ui/nameplate_widget's and ui/nameplate_bubble's,
// UMG widgets on the viewport.
//
// A presentation surface on ui::imgui_overlay, like ui::scoreboard -- but PASSIVE
// and ALWAYS-ON: it draws whenever there is something to show (a chat line, a voice
// indicator), without taking the cursor or swallowing input (so the
// player keeps playing while it overlays). The overlay's interactive surfaces (F1
// menu, server browser, ...) draw ON TOP of this.
//
// Principle 7: pure presentation. The facts come from game-thread snapshots --
// coop::chat_feed (event lines) + coop::voice_chat + coop::dev::object_overlay (projected
// world-object debug labels, dev-toggled). This file only draws them via ImGui.

#pragma once

namespace ui::hud {

// True if there is anything to draw (a chat line, a voice indicator, a dev overlay). The overlay
// checks this each frame to decide whether to run the always-on HUD pass. Lock-free.
bool IsActive();

// Draw the chat feed (a borderless, input-transparent corner panel), the voice and radio indicators
// and the dev overlays. Called inside the overlay's ImGui frame (render thread) when IsActive().
void Render();

}  // namespace ui::hud
