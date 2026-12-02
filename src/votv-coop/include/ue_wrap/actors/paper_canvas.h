// ue_wrap/actors/paper_canvas.h -- a drawable paper's picture (prop_paper_drawable_C), read out and drawn back in.
// Engine-wrapper layer (principle 7): no network or coop state (coop::paper_draw_sync owns those).
//
// A drawable paper keeps its drawing in a 210x128 render target, `rt`, made by its setRT and drawn on by the pencil's
// drawing screen. The game saves it through RealtimeImport's TextureRenderTarget2D_ToByteArray and loads it back with
// LoadImageBytes and a canvas K2_DrawTexture onto `rt` at its begin play. Here the picture is read with LowEntry's
// TextureRenderTarget2DToBytes (PNG) and drawn back with BytesToImage and the same canvas draw. Game thread.

#pragma once

#include <cstdint>
#include <vector>

namespace ue_wrap::paper_canvas {

// The paper's picture as PNG bytes. False when the paper has no render target yet or a call did not resolve.
bool ReadPicture(void* paper, std::vector<uint8_t>& out);

// `png` (as ReadPicture made it) drawn over the paper's whole render target. False when the paper has no render target,
// the bytes do not decode, or a call did not resolve.
bool DrawPicture(void* paper, const std::vector<uint8_t>& png);

}  // namespace ue_wrap::paper_canvas
