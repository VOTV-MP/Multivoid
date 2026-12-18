// ue_wrap/engine/scene_capture.h -- a picture of one actor, drawn by the engine's own SceneCapture2D into a render target
// and read back as pixels. One capture rig owns the pair it needs, a render target made by KismetRenderingLibrary and a
// ASceneCapture2D actor drawing into it; nothing is cached by the caller beyond the rig. No gameplay or network logic.
//
// The capture never runs on its own: the component's capture-every-frame and capture-on-movement flags are cleared as the
// actor is spawned, so a picture exists only when Shoot is called. The primitives drawn are the ones the rig is aimed at
// (PRM_UseShowOnlyList), so the world behind the subject is the render target's clear colour.
//
// Shoot2 is the picture the mod keeps: two rigs, one drawing the albedo (BaseColor) and one the unlit final colour, read back
// and composited by the larger of each colour channel, opaque. The readback is LowEntry's TextureRenderTarget2DToBytes (the
// call the emoji sheet reads its render passes with), which returns PNG bytes that png_codec decodes.
//
// Every engine member is found by reflection and refused on a mismatch (a class, a function parameter or a property the
// build does not declare, or of another type), said once. Game thread only.

#pragma once

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/types.h"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace ue_wrap::scene_capture {

// ESceneCaptureSource values the wrapper offers (Engine_enums.hpp:2806 and 2811).
enum class Source : uint8_t { FinalColorLDR = 2, BaseColor = 7 };

// How a picture is taken. All of it is written to the capture component while its actor is still being spawned, before the
// component registers: the engine turns ShowFlagSettings into the flags a capture draws with as the component registers, so a
// write after that is never applied.
struct Config {
    Source source = Source::FinalColorLDR;     // what the picture holds of the scene
    std::vector<std::wstring> flagsOff;        // engine show flags turned off ("Lighting", "PostProcessing")
    bool manualExposure = false;               // the component's own post-process exposure method is AEM_Manual
};

// Where a rig stands to draw the top of `subject` as `mesh`, its visible mesh component, shows it: in front of the mesh box's
// centre (X and Y) along the subject's facing, looking back at it, on the level of the point `aimBelowTop` of the mesh box's
// height under the box's top, far enough off that the top `viewFraction` of the box's height fills a `fovDeg` view. The box is
// the mesh component's, not the actor's: a capsule is taller than some bodies. False, said, when the subject's place or the
// mesh's bounds cannot be read.
struct Framing {
    FVector location{};
    FRotator rotation{};
    float boxHeight = 0.f;   // the mesh box's height, for the caller's log
    float distance = 0.f;
};
bool FrameTop(void* subject, void* mesh, float aimBelowTop, float viewFraction, float fovDeg, Framing& out);

// The two settings Shoot2 draws with: the albedo from the GBuffer, and the final colour with Lighting off and a manual exposure.
Config BaseConfig();
Config UnlitConfig();

class Rig {
public:
    // A `width` x `height` RGBA8 render target cleared to `clear` and a SceneCapture2D with a `fovDeg` field of view drawing
    // into it, set up by `config` before it registers. False, said, when a piece is missing; nothing is left behind then.
    bool Create(int width, int height, float fovDeg, const FLinearColor& clear, const Config& config);

    // Stands the capture actor at `location` facing `rotation`, and makes `subject` the one actor it draws.
    bool Aim(void* subject, const FVector& location, const FRotator& rotation);

    // USceneCaptureComponent2D::CaptureScene: one picture into the render target. The call queues the draw; the readback of
    // Export waits for it.
    bool Shoot();

    // The render target's pixels as BGRA, width() * height() * 4 bytes (LowEntry's readback, decoded). Waits for the queued draw.
    // False, said, when the readback or the decode fails or the picture is not the size the target was made.
    bool ReadBgra(std::vector<uint8_t>& out);

    // Destroys the actor and gives the render target back to the engine (ReleaseRenderTarget2D). Safe when nothing is held.
    void Destroy();

    bool valid() const { return actor_.Get() != nullptr && target_.Get() != nullptr; }
    int width() const { return width_; }
    int height() const { return height_; }

private:
    CachedObjRef actor_;
    CachedObjRef component_;
    CachedObjRef target_;
    int width_ = 0;
    int height_ = 0;
};

// One picture from two rigs made with BaseConfig and UnlitConfig, of one size, aimed at one subject: both are shot, read back
// and composited into `outBgra` (the larger of each of B, G and R; alpha 255), width * height * 4 bytes. False, said, when a
// rig is not valid, the sizes differ, or a readback fails.
bool Shoot2(Rig& base, Rig& unlit, std::vector<uint8_t>& outBgra);

}  // namespace ue_wrap::scene_capture
