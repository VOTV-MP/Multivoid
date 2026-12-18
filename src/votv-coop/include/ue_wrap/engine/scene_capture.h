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

class Rig {
public:
    // A `width` x `height` RGBA8 render target cleared to `clear` and a SceneCapture2D with a `fovDeg` field of view drawing
    // into it, the source FinalColorLDR. False, said, when a piece is missing; nothing is left behind then.
    bool Create(int width, int height, float fovDeg, const FLinearColor& clear);

    // Stands the capture actor at `location` facing `rotation`, and makes `subject` the one actor it draws.
    bool Aim(void* subject, const FVector& location, const FRotator& rotation);

    // What the picture holds of the scene (ESceneCaptureSource): the final tone-mapped colour, or the albedo straight from the
    // GBuffer.
    bool SetSource(Source source);

    // Makes the named engine show flags the only ones turned off, for the pictures that follow ("Lighting", "PostProcessing"):
    // the component's ShowFlagSettings, a TArray of {FString name, bool enabled} the engine applies to each capture's view;
    // an empty list clears it. False, said, on a layout this wrapper does not know.
    bool DisableShowFlags(const std::vector<std::wstring>& names);

    // The ShowFlagSettings array as the engine holds it now: each name with its Enabled bit.
    std::vector<std::pair<std::wstring, bool>> ReadShowFlags() const;

    // The capture component's own post-process exposure: on, the method is manual (AEM_Manual, overridden); off, the override
    // is cleared and the view keeps the engine's auto exposure.
    bool SetManualExposure(bool on);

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
