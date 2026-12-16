// ui/ping_view.h -- the players' pings on the screen (coop/comms/ping): rings like a drop in water, and an
// arrow at the screen's edge for a ping off screen.
//
// Pure presentation (principle 7): coop::ping projects each live ping on the game thread; this draws the
// snapshot on ImGui's background list, over the world (no geometry hides a ring) and under every window.
#pragma once

namespace ui::ping_view {

// Draw the live pings. Inside the overlay's ImGui frame (render thread), from ui::hud's pass.
void Draw();

}  // namespace ui::ping_view
