// coop/dev/nameplate_probe_detail.h -- private to nameplate_probe*.cpp: what the probe's modules share. See
// coop/dev/nameplate_probe.h for the probe and its two arms.

#pragma once

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/types.h"

#include <cstdint>

namespace coop::dev::nameplate_probe::detail {

// ---- the log and the verdict (nameplate_probe.cpp) ----------------------------------------------------------------------------
// A line of the probe, `[nameplate_probe] ...`.
void Fact(const char* fmt, ...);
// The verdict, said once and ending the probe (a second one is dropped by the rig's latch).
void Pass(const char* fmt, ...);
void Invalid(const char* fmt, ...);

// The arms, each ticked from the frame tail while the row selects it.
void GlyphsTick();
void CostTick();

// ---- the widgets (nameplate_probe_plates.cpp) -----------------------------------------------------------------------------------
// One plate's parts: a UserWidget whose tree is Border { VerticalBox { TextBlock nick, SizeBox { ProgressBar } } }.
struct PlateParts {
    void* root = nullptr;
    void* nick = nullptr;
};

// Builds the plate under `outer` (a persistent object, the GameInstance or an anchor actor). `fontPx` is the nick's size,
// `barW` x `barH` the health bar's, in Slate units.
bool BuildPlate(void* outer, int fontPx, float barW, float barH, PlateParts& out);

// Screen space: the plate on the viewport, input-transparent, pivoted at its bottom centre; and where it stands, in pixels.
bool ShowOnViewport(void* root);
bool PlaceOnViewport(void* root, float x, float y);

// World space: an anchor actor with one UWidgetComponent that holds a plate.
struct WorldPlate {
    ue_wrap::CachedObjRef anchor;
    ue_wrap::CachedObjRef comp;
};
// `plain` builds the component as a runtime caller gets it with nothing done (no deferred finish, no blend or sidedness
// write, no tick, no redraw request); otherwise it gets the recipe the first native plate was verified on.
bool BuildWorldPlate(const ue_wrap::FVector& at, float yawDeg, bool plain, WorldPlate& out);
// What the recipe does AFTER the component is registered: tick enabled, a render update and a redraw requested, manual redraw
// off and no redraw interval. Applied to a plain component to see what they change.
void ApplyDrawWorkarounds(void* comp);
struct RenderState {
    bool readable = false;      // the component's RenderTarget property was found and read
    void* target = nullptr;     // its render target; null until the component has drawn
    void* material = nullptr;   // the material instance it draws the target with
    int blend = -1;             // its BlendMode (0 opaque, 1 masked, 2 transparent), -1 unread
};
RenderState ReadRender(void* comp);
void DestroyWorldPlate(WorldPlate& p);

// ---- the frame cap (nameplate_probe_uncap.cpp) -----------------------------------------------------------------------------------
// Reads what can hold the frame at a fixed rate (logging each), lifts it, and gives back every one it changed. False when
// nothing could be changed (a value unread) or a console call was refused; GiveBackFrame is idempotent and true when all
// were given back.
bool UncapFrame();
bool GiveBackFrame();

}  // namespace coop::dev::nameplate_probe::detail
