// ui/scale.cpp -- see ui/scale.h.

#include "ui/scale.h"

#include <cmath>

namespace ui::scale {
namespace {

// Reference design height: all ui/ pixel constants were authored at 1080p.
constexpr float kRefHeight = 1080.f;

// Clamp so a tiny window can't shrink the UI unreadable and an 8K screen
// can't explode the atlas (glyph area grows quadratically).
constexpr float kResMin = 0.5f;
constexpr float kResMax = 3.0f;

// The overlay's own size, on top of the resolution's factor.
constexpr float kOverlaySize = 1.25f;

// All render-thread only (the Present detour thread), like the rest of ui/.
float g_res = 1.0f;      // quantized resolution factor (height / 1080)
float g_scale = kOverlaySize;   // published factor = res * kOverlaySize
bool  g_rebuild = false;

// VIEWPORT DEBOUNCE. The rebuild is edge-triggered off a CONTINUOUS signal, the live client height,
// which was tolerable only while a bake cost 5-16 ms. It now costs 58-80 ms, on the RENDER THREAD
// inside the Present detour, so the whole game stalls for each one.
//
// Two failures, one root. There are fifteen sixth-boundaries inside [0.5, 3.0], so a full-range
// drag fired fifteen rebakes back to back, about a second of freeze; and with no hysteresis a
// window edge parked ON a boundary re-baked EVERY FRAME forever. Neither is a font problem: the
// atlas is being asked to follow a value that is still moving, so the pending factor has to hold
// still before it counts.
//
// Counted in FRAMES, not milliseconds, because the caller IS the frame and a wall-clock hold would
// tie the answer to the frame rate it exists to protect.
constexpr int kViewportSettleFrames = 12;
float g_pendingRes   = 0.f;
int   g_pendingHeld  = 0;

void Recombine() {
    const float s = g_res * kOverlaySize;
    if (s != g_scale) {
        g_scale = s;
        g_rebuild = true;
    }
}

}  // namespace

void NoteViewport(float width, float height) {
    (void)width;  // height drives the factor (widescreen shouldn't inflate text)
    if (height <= 0.f) return;
    float raw = height / kRefHeight;
    if (raw < kResMin) raw = kResMin;
    if (raw > kResMax) raw = kResMax;
    // Quantize to sixths: 720/1080/1440/2160 all land exactly.
    float q = std::round(raw * 6.f) / 6.f;
    // HYSTERESIS. Plain rounding flips at the midpoint, so a height sitting on a
    // boundary alternates on sub-pixel noise. Widen the dead zone around the step
    // we are ALREADY on: leaving it costs 1.5x the normal half-step.
    constexpr float kStep = 1.f / 6.f;
    if (std::fabs(raw - g_res) < kStep * 0.75f) q = g_res;

    if (q == g_res) { g_pendingHeld = 0; return; }   // settled where we already are
    if (q != g_pendingRes) { g_pendingRes = q; g_pendingHeld = 1; return; }
    if (++g_pendingHeld < kViewportSettleFrames) return;   // still moving
    g_pendingHeld = 0;
    g_res = q;
    Recombine();
}

float Ui() { return g_scale; }

bool ConsumeRebuild() {
    const bool r = g_rebuild;
    g_rebuild = false;
    return r;
}

}  // namespace ui::scale
