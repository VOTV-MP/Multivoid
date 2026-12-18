// ui/scale.h -- the ONE owner of the overlay's resolution-scale axis.
//
// Every pixel constant in ui/ was authored on a 1080p screen, so on 1440p and 4K the whole
// overlay -- fonts, windows, paddings -- shrank relative to the screen. Ui() is the
// proportional factor clientHeight / 1080, quantized to sixths so the standard heights land
// exactly (720p = 2/3, 1080p = 1, 1440p = 4/3, 2160p = 2) and a windowed drag-resize does not
// re-bake the font atlas every frame. ui::style::MaybeRescale() polls the client rect each
// frame and performs the atlas/style rebuild when ConsumeRebuild() fires.
//
// The scale data is render-thread-only (the Present detour thread), like the rest of the overlay.
// The exception is two atomics: the row-changed flag (the row's subscriber stores it on the game
// thread) and the apply counter (RowApplies reads it from any thread).

#pragma once

#include <cstdint>

namespace ui::scale {

// Feed the current client-area size (render thread, once per frame). Marks a
// rebuild when the quantized factor changes.
void NoteViewport(float width, float height);

// Current combined scale factor (resolution factor x the player's size pref, capped at 4.0).
// Stable within a frame. Three consumers read it, all on the render thread: ui::fonts::Load()
// bakes the atlas at px * Ui(), a real rasterized size and NOT io.FontGlobalScale, which
// stretches the 1x bitmap and blurs; ImGuiStyle::ScaleAllSizes(Ui()) runs after a style reset,
// for paddings and spacing; and every explicit pixel constant in ui/ goes through S().
float Ui();

// The player's "UI size" preference (multivoid.ini ui.scale, default 1.25). Multiplies the
// resolution factor; the Settings > Multiplayer interface slider sets the ui.scale row and the render
// thread applies it (ApplyRowIfChanged).
float UserScale();
void  LoadUserPrefOnce();      // read ui.scale from the ini (bring-up, latched)

// Follow the `ui.scale` row: once, at boot.
void SubscribeRow();

// Render thread, once per frame: when the row changed since the last frame (one atomic exchange),
// re-resolve it and apply.
void ApplyRowIfChanged();

// How many times the row was applied since boot; any thread. The settings drill's readiness.
uint32_t RowApplies();

// The pref clamp range -- owned by the ui.scale registry row (arc 2); the F1
// slider consumes these so the slider and the clamp can never diverge.
float UserScaleMin();
float UserScaleMax();

// Scale a 1080p-authored pixel constant to the live resolution.
inline float S(float px) { return px * Ui(); }

// A consumer other than the viewport (ui::fonts::ApplyRowsIfChanged) wants the atlas/style
// rebuilt; it runs just before the per-frame ConsumeRebuild read, so the rebuild is that same frame.
void RequestRebuild();

// True exactly once after NoteViewport/RequestRebuild flagged a change; the
// caller (ui::style::MaybeRescale) then re-bakes fonts + rescales style.
bool ConsumeRebuild();

}  // namespace ui::scale
