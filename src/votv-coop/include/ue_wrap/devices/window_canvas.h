// ue_wrap/devices/window_canvas.h -- engine access for the base's big bay window (Ad_window_C),
// whose dirt is a 1645x512 render target that a sponge wipes clean one dab at a time. Principle-7
// wrapper: reflection offsets, the UFunctions and the draw; no network or coop state
// (coop::window_draw_stream owns those).
//
// A stroke is d_window_C::cleanPhys(sponge, Hit): it maps the hit to a texture pixel, opens the
// window's canvas session through its `Canvas`
// event (sets `cv`; the session closes itself 0.25 s after the last dab) and draws the sponge's
// brush with UCanvas::K2_DrawMaterial(dynmat, A, (size,size), (0,0), (1,1), 0, (.5,.5)). The window's
// periodic dirt splotch (`dirty`) draws the constant material mat_cleanBrush_glassDirt through a
// canvas of its own, at a random place, size and rotation. Each is a K2_DrawMaterial whose calling
// frame (FFrame::Object) is the window, which is how a pre hook names it: the draw's parameters carry
// its place, size and rotation, and the brush's opacity and colour sit in the material instance's
// ScalarParameterValues array, readable with plain loads. The window is a singleton without a save
// Key. External code must never call setDraw/endDraw (nor setCode): the session belongs to `Canvas`.

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace ue_wrap::window_canvas {

// One draw on the window's render target, in its pixel space.
struct Dab {
    float x = 0.f, y = 0.f;  // ScreenPosition: the draw's top-left corner
    float w = 0.f, h = 0.f;  // ScreenSize
    float rot = 0.f;         // Rotation, degrees
    float opac = 0.f;        // a sponge brush's scalar "opac"
    float col = 0.f;         // a sponge brush's scalar "col" (0 = paint clean)
    bool splotch = false;    // the window's own constant dirt material instead of a sponge brush
};

// What a K2_DrawMaterial pre hook reads of the call: the material and the four values that place the draw.
struct DrawCall {
    void* material = nullptr;
    float x = 0.f, y = 0.f, w = 0.f, h = 0.f, rot = 0.f;
};

// Resolve d_window_C (fields canv, size, cv; the Canvas event) and UCanvas::K2_DrawMaterial.
// Idempotent; false while the window's Blueprint class is not loaded. Game thread.
bool EnsureResolved();

// Resolve what ReadDrawCall and ReadBrushScalars read with: K2_DrawMaterial's parameter offsets, the layout of a material
// instance's scalar array and the parameter names, which the engine converts by a call. Idempotent; game thread, before a hook
// that reads them is armed. False while any of it did not resolve.
bool EnsureDrawRead();

// Class-pure: obj is a d_window_C. False if unresolved.
bool IsWindow(void* obj);

// Whether `sourceObject`, the frame that issued a K2_DrawMaterial, is exactly a d_window_C: one pointer compare, safe inside a hook.
bool IsWindowFrame(void* sourceObject);

// The call's own parameters, from the `parms` a pre hook is given. Plain loads. False before EnsureDrawRead.
bool ReadDrawCall(const uint8_t* parms, DrawCall& out);

// Whether `material` is a dynamic material instance (a sponge's brush) and not the constant dirt material. A pointer compare.
bool IsDynamicBrush(void* material);

// The brush's scalars read straight out of the instance's ScalarParameterValues array, with no engine call (a hook may not make
// one). `opac` and `col` are 0 when the array holds none of that name; false when the layout did not resolve or the array
// reads as corrupt, and then both are 0.
bool ReadBrushScalars(void* material, float& opac, float& col);

// The window's render target `rt_w`, or null. Game thread.
void* RenderTarget(void* window);

// Whether a stroke session is open on the window (its `cv`). A plain load.
bool SessionOpen(void* window);

// Signal playback owns the world's render-target canvas; the window refuses to draw meanwhile.
bool IsSignalPlaying();

// Replay one draw on `window`: open or join the session through Canvas, then draw with a brush material instance this module
// owns (a sponge) or the constant dirt material (a splotch). False when anything is unresolved. Game thread.
bool DrawDab(void* window, const Dab& d);

// The window's picture as the game's own getCode encodes it: JPEG bytes, read after the render thread is flushed so the last draw is on the
// target. False when it did not run. Game thread.
bool ReadPicture(void* window, std::vector<uint8_t>& out);

// Decode a JPEG with LowEntry's BytesToImage and draw it opaque over the whole target inside the window's own Canvas session (the
// picture replaces what the target held; the session closes itself). False when anything is unresolved, the decoder gave no texture, or a
// signal plays. Game thread.
bool DrawPicture(void* window, const uint8_t* jpeg, size_t len);

// The brush material instance of `sponge` (its dynmat), or null.
void* SpongeBrush(void* sponge);

// Whether the player's hand item (holding_actor) is `actor`. Game thread.
bool HoldsActor(void* mainPlayer, void* actor);

// The brush material instance this module owns (made on first use), for a caller that draws with it on a target of its own
// (the dev probe's scratch target). Null when unresolved. Game thread.
void* BrushMaterial(void* window);

// Release the owned brush material (session teardown). Game thread.
void ReleaseBrush();

}  // namespace ue_wrap::window_canvas
