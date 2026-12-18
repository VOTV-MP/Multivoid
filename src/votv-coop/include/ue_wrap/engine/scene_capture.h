// ue_wrap/engine/scene_capture.h -- a picture of one actor, drawn by the engine's own SceneCapture2D into a render target
// and written to a file. One capture rig owns the pair it needs, a render target made by KismetRenderingLibrary and a
// ASceneCapture2D actor drawing into it; nothing is cached by the caller beyond the rig. No gameplay or network logic.
//
// The capture never runs on its own: the component's capture-every-frame and capture-on-movement flags are cleared as the
// actor is spawned, so a picture exists only when Shoot is called. The primitives drawn are the ones the rig is aimed at
// (PRM_UseShowOnlyList), so the world behind the subject is the render target's clear colour.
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

class Rig {
public:
    // A `width` x `height` RGBA8 render target cleared to `clear` and a SceneCapture2D with a `fovDeg` field of view drawing
    // into it, set up by `config` before it registers. False, said, when a piece is missing; nothing is left behind then.
    bool Create(int width, int height, float fovDeg, const FLinearColor& clear, const Config& config);

    // Stands the capture actor at `location` facing `rotation`, and makes `subject` the one actor it draws.
    bool Aim(void* subject, const FVector& location, const FRotator& rotation);

    // The ShowFlagSettings array as the engine holds it now: each name with its Enabled bit.
    std::vector<std::pair<std::wstring, bool>> ReadShowFlags() const;

    // USceneCaptureComponent2D::CaptureScene: one picture into the render target. The call queues the draw; the readback of
    // Export waits for it.
    bool Shoot();

    // KismetRenderingLibrary::ExportRenderTarget(<dir>, <file>). True when the call went through; what lands on disk is the
    // caller's to read.
    bool Export(const std::wstring& dir, const std::wstring& file);

    // Destroys the actor and gives the render target back to the engine (ReleaseRenderTarget2D). Safe when nothing is held.
    void Destroy();

    bool valid() const { return actor_.Get() != nullptr && target_.Get() != nullptr; }

private:
    CachedObjRef actor_;
    CachedObjRef component_;
    CachedObjRef target_;
};

}  // namespace ue_wrap::scene_capture
