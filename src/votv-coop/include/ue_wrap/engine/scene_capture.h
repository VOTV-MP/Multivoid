// ue_wrap/engine/scene_capture.h -- a picture of one actor, drawn by the engine's own SceneCapture2D into a render target
// and read back as pixels. One capture rig owns the pair it needs, a render target made by KismetRenderingLibrary and a
// ASceneCapture2D actor drawing into it; nothing is cached by the caller beyond the rig. No gameplay or network logic.
//
// The capture never runs on its own: the component's capture-every-frame and capture-on-movement flags are cleared as the
// actor is spawned, so a picture exists only when Shoot is called. The primitives drawn are the ones the rig is aimed at
// (PRM_UseShowOnlyList), so nothing of the world stands behind the subject.
//
// ShootPortrait is the picture the mod keeps: a body in its own colours, unlit, on one background, framed as its head and
// shoulders or as its whole figure. The readback is LowEntry's TextureRenderTarget2DToBytes, which returns PNG bytes that png_codec decodes.
//
// Every engine member is found by reflection and refused on a mismatch (a class, a function parameter or a property the
// build does not declare, or of another type), said once. Game thread only.

#pragma once

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/types.h"

#include <cstdint>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace ue_wrap::scene_capture {

// ESceneCaptureSource values the wrapper offers (Engine_enums.hpp:2806 and 2811).
enum class Source : uint8_t { FinalColorLDR = 2, DeviceDepth = 5, BaseColor = 7 };

// How a picture is taken. All of it is written to the capture component while its actor is still being spawned, before the
// component registers: the engine turns ShowFlagSettings into the flags a capture draws with as the component registers, so a
// write after that is never applied.
struct Config {
    Source source = Source::FinalColorLDR;     // what the picture holds of the scene
    std::vector<std::wstring> flagsOff;        // engine show flags turned off ("Lighting", "PostProcessing")
    bool manualExposure = false;               // the component's own post-process exposure method is AEM_Manual
    bool srgbTarget = false;                   // the target encodes what is drawn as a picture's bytes are (a linear source)
};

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

// What a portrait holds. Head: a square, `pixels` on a side, of the head and shoulders, a view `viewCm` high around the
// head bone, and higher when what stands above that bone (antlers, a large head) would be cut off. Figure: `width` by
// `height` pixels of the whole body by its own box, with a margin of 6% of the picture on each side.
struct Head {
    int pixels;
    float viewCm;
};
struct Figure {
    int width;
    int height;
};
using Framing = std::variant<Head, Figure>;

// A picture of `subject`, whose body is the skeletal `mesh`, taken from straight in front of the actor. Three drawings, made
// and destroyed here: the albedo, the unlit final colour (what glows), of which each pixel keeps the larger of each channel,
// and the depth, which tells the body from the background, painted `background` (B, G, R). `out` is BGRA, alpha 255. Null
// when it was taken, else a literal saying which step failed.
const char* ShootPortrait(void* subject, void* mesh, const Framing& framing, const uint8_t (&background)[3],
                          std::vector<uint8_t>& out);

}  // namespace ue_wrap::scene_capture
