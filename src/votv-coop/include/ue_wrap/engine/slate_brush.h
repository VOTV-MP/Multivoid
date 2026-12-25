// ue_wrap/engine/slate_brush.h -- an FSlateBrush and an FButtonStyle built from the game's own material and sound
// assets, with no donor widget: the look of the game's ui_mess message box (a 9-slice frame, fill and button, the
// click and rollover sounds) for a widget tree we build ourselves; and a brush that shows one cell of a texture.
//
// Engine-wrapper layer (principle 7): no coop state. Every struct size and member offset is read from the live
// reflection (UImage::Brush, UButton::WidgetStyle and the structs they hold), never from a hand-written table; the
// two spans reflection cannot see (a brush's shared-pointer handle, a sound's cache) are the sdk_profile constants,
// checked against the reflected layout before first use. The base of every blob is the widget's own current value, so
// the members this file does not name keep the engine's defaults. Applied through the reflected UImage::SetBrush and
// UButton::SetStyle. Game thread only.

#pragma once

#include "ue_wrap/core/types.h"

namespace ue_wrap::slate_brush {

// The five assets of the message-box look, loaded by path through ue_wrap::asset_load.
struct Art {
    void* background    = nullptr;  // /Game/textures/ui/inst_uiBackground (MaterialInstanceConstant): window and title fill
    void* border        = nullptr;  // /Game/textures/ui/inst_uiBorder: the 9-slice frame
    void* button        = nullptr;  // /Game/textures/ui/inst_uiButton: the button face
    void* clickSound    = nullptr;  // /Game/audio/ui/buttonclick (SoundWave)
    void* rolloverSound = nullptr;  // /Game/audio/ui/buttonrollover
};

// Loads the five assets (once; a held object that is no longer live is loaded again). False when any is missing, each
// missing one named in the log once. `out` holds what loaded either way.
bool LoadArt(Art& out);

// UImage::SetBrush with a Box (9-slice) brush of `material`: margin on all four sides, `tint` as the specified colour.
// False, said in the log, when the reflected layout is not what this was written against or the dispatch failed.
bool SetImageBox(void* image, void* material, const FLinearColor& tint = FLinearColor{1.f, 1.f, 1.f, 1.f},
                 float margin = 0.5f);

// UImage::SetBrush with an Image brush showing one cell of `texture`, `px` square: the UV rectangle (u0, v0) to (u1, v1)
// of it, written in the brush's own UVRegion, which the engine draws when it is valid. A texture blends as it stands, unlike
// a masked material. Same refusals as SetImageBox.
bool SetImageCell(void* image, void* texture, float u0, float v0, float u1, float v1, float px);

// What an image widget's brush holds of a cell: its resource and UV region.
struct ImageCell {
    void* resource = nullptr;
    float u0 = 0.f, v0 = 0.f, u1 = 0.f, v1 = 0.f;
    bool  regionValid = false;
};
// Reads the widget's own brush. False when it cannot be read.
bool ReadImageCell(void* image, ImageCell& out);

// How a button is dressed: one face material in the four states (Normal as authored, Hovered and Pressed tinted down,
// Disabled as Pressed), no padding, the two sounds.
struct ButtonLook {
    void* face = nullptr;
    void* clickSound = nullptr;
    void* rolloverSound = nullptr;
    float hoverTint = 0.8f;
    float pressedTint = 0.5f;
    float margin = 0.5f;
};

// UButton::SetStyle with the look above. Same refusals as SetImageBox.
bool SetButtonStyle(void* button, const ButtonLook& look);

// Loads the assets, builds one brush and one style on throwaway widgets and reads them back. Latched: the first call
// decides, later ones return its verdict. Logs `native_brush: selftest PASS` or the missing piece. Game thread, with a
// world context (the menu is up).
bool RunSelftest();

}  // namespace ue_wrap::slate_brush
