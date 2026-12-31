// ue_wrap/actors/whiteboard.h -- the whiteboard's drawing surface: the members its stroke math reads, the game's own
// makeTris and initDraw, and the canvas calls a stroke is drawn with.
//
// prop_whiteboard_C (a wall-attachable prop) carries a child actor of the Blueprint class whiteboard_C in its
// `whiteboardobj`. whiteboard_C owns a render target (`rt`), the stroke state (`lastPos`, `pointLoc`, `vec1`, `vec2`, in
// board pixels) and three functions: initDraw(active, pen) opens and closes the canvas of `rt`, makeTris(size) turns the
// state into the two triangles of one segment, and the tick draws them with the pen's material. Reading and writing that
// state and calling makeTris, BeginDrawCanvasToRenderTarget, K2_DrawMaterialTriangle and EndDrawCanvasToRenderTarget by
// reflection is all this layer does. The shapes are the game's own whiteboard Blueprint's.
//
// Engine-wrapper layer (principle 7): no network, no coop state. Game thread only.

#pragma once

#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/types.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace ue_wrap::whiteboard_draw {

// The four FVector2D members a segment is made of, as the board holds them.
struct StrokeState {
    float lastPos[2];
    float pointLoc[2];
    float vec1[2];
    float vec2[2];
};

// An open canvas: the UCanvas and the engine's draw context, an opaque struct kept as the bytes the engine wrote.
struct Canvas {
    void* canvas = nullptr;
    std::vector<uint8_t> context;
};

// A render target read back: the game's LowEntry encoding of the target, an image file the caller decodes.
struct Image {
    std::vector<uint8_t> bytes;
};

// The pen's `mat` and a board's members. Null / false while the board's class is not resolved or the object is dead.
void* SurfaceOf(void* prop);   // prop_whiteboard_C.whiteboardobj
void* RtOf(void* surface);
void* PlaneOf(void* surface);
void* PenMaterialOf(void* pen);
bool ResolutionOf(void* surface, int32_t& x, int32_t& y);
bool ReadState(void* surface, StrokeState& out);
bool WriteState(void* surface, const StrokeState& in);

// The game's own functions, called on the board. initDraw(active, pen).
bool InitDraw(void* surface, bool active, void* pen);

// What the board's own tick would see now: lineTrace (the local camera manager's ray, 1000 uu, against the board's plane)
// and, on a hit, transformPoint of the hit (the board pixel it lands on).
struct TraceView {
    bool hit = false;
    float at[3] = {0.f, 0.f, 0.f};       // the hit location, world
    float board[2] = {0.f, 0.f};         // the same point in board pixels
};
bool Trace(void* surface, TraceView& out);

// Whether the board holds an open canvas and its `active` flag, the two things initDraw(true) sets.
bool ReadFlags(void* surface, bool& canvasOpen, bool& active);

// makeTris(size) with the board's current state; `out` is the engine-allocated triangle array, to be given to FreeTris.
bool MakeTris(void* surface, float size, ue_wrap::field_io::TArrayView& out);
void FreeTris(ue_wrap::field_io::TArrayView& tris);

// A canvas of the board's render target: Begin, draw triangles with the pen's material, End. The draw is batched by the
// engine and lands in the target when End runs.
bool BeginCanvas(void* surface, Canvas& out);
// The same on any render target, `worldContext` being any live object of the world (a board).
bool BeginCanvasOn(void* worldContext, void* rt, Canvas& out);
// A render target made as the board's own makeRT makes its one (KismetRenderingLibrary::CreateRenderTarget2D, format 3,
// opaque black, no mips); null when the call is absent or refused. The engine owns it: the caller keeps no pointer.
void* CreateTarget(void* worldContext, int32_t width, int32_t height);
// KismetRenderingLibrary::ReleaseRenderTarget2D: a target's GPU side freed now, the object left to the collector. False
// when `rt` is not live or the call is absent or refused.
bool ReleaseTarget(void* rt);
// The canvas, target and size calls resolved ahead of a first use, so that use walks no object array.
bool ResolveCalls();
bool DrawTris(const Canvas& canvas, void* material, const ue_wrap::field_io::TArrayView& tris);
bool EndCanvas(void* surface, const Canvas& canvas);

// The board's render target as the image file LowEntry encodes it (EncodeBoard, quality 1). False when the call is absent or
// did not run. `encoding` is the LowEntry format byte it is asked for (the game's own TextureToString passes 1). This game
// build's KismetRenderingLibrary has no ReadRenderTargetRaw, so ReadTargetPixels below is the one raw read.
bool ReadImage(void* surface, Image& out, uint8_t encoding);
// The whole render target as pixels in one call: LowEntry's TextureRenderTarget2DToPixels, its parameters found by their
// property classes (a render target in, an FColor array out, the size in int outputs when it has them, checked against
// the array's element struct). `out` is the FColor bytes in memory order B, G, R, A, `width` x `height` read from the call's
// own int outputs (0 when it has none). False with `*why` set, one reason per ending, when a step did not run.
bool ReadTargetPixels(void* rt, std::vector<uint8_t>& out, int32_t& width, int32_t& height, const char** why = nullptr);
// One pixel of the target with its own alpha (KismetRenderingLibrary::ReadRenderTargetPixel; ReadTargetPixels answers every
// pixel opaque). Each call waits for the render thread: a drill's read. False when the target is not live or it did not run.
struct Pixel {
    uint8_t b = 0, g = 0, r = 0, a = 0;
};
bool ReadTargetPixel(void* worldContext, void* rt, int32_t x, int32_t y, Pixel& out);
// LowEntry's PixelsToTexture2D: a texture made from `width` x `height` FColor pixels (B, G, R, A in memory), `bgra` read and
// not kept. Null with `*why` set when a step did not run. The texture is referenced by nothing afterwards.
void* PixelsToTexture(const uint8_t* bgra, int32_t width, int32_t height, const char** why = nullptr);
// LowEntry's static TextureUpdateResource on `texture`, the call the game's importAssets makes on each texture it loads after
// setting its Filter (UTexture reflects no UpdateResource of its own): the render resource is made again from the object's
// pixels and settings. False when the texture is not live, the function does not resolve or it did not run.
bool TextureUpdateResource(void* texture);
// The texture's Filter set to TF_Nearest, as importAssets does on each texture it loads (the picture is then drawn texel by
// texel, with no smoothing). Takes effect at the next TextureUpdateResource. False when the texture is not live or has no Filter.
bool TextureSetFilterNearest(void* texture);
// The board's render target through LowEntry's TextureRenderTarget2DToBytes with a given format byte and quality (1 = PNG and
// 2 = JPEG by the measure drill's reading). False when the call is absent or did not run.
bool EncodeBoard(void* surface, uint8_t format, int32_t quality, std::vector<uint8_t>& out);
// The same encode of any render target (EncodeBoard is this on the board's own).
bool EncodeTarget(void* rt, uint8_t format, int32_t quality, std::vector<uint8_t>& out);

// How DrawImage ended. Unavailable: a function it needs did not resolve. NoCanvas: no render target, or its canvas did not
// open (the board is untouched). NoDecode: the engine's decoder returned no texture, or the call faulted. DrawFailed: the
// canvas opened and the draw did not run.
enum class DrawResult : uint8_t { Drawn, Unavailable, NoCanvas, NoDecode, DrawFailed };

// K2_DrawTexture's blend byte: Opaque (0) replaces what the target held; Masked (1) is the blend the game's paper redraws its saved
// picture with, a replace of the texels whose alpha is 128 or more and nothing of the others; Translucent (2) lays the colour over
// what is there by the source's alpha and leaves the target's alpha; Additive (3) adds the colour to what is there.
enum class Blend : uint8_t { Opaque = 0, Masked = 1, Translucent = 2, Additive = 3 };

// Decodes a PNG with LowEntry's BytesToImage and draws it over the whole render target of `surface`, `width` x `height`
// pixels, in one canvas (K2_DrawTexture, opaque blend: the picture replaces what the target held). The decoded texture is
// referenced by nothing afterwards and goes to the next garbage collection. A fault inside the engine's decoder is
// absorbed by the ProcessEvent firewall and answered NoDecode. Game thread.
DrawResult DrawImage(void* surface, const uint8_t* bytes, size_t len, int32_t width, int32_t height);

// DrawImage in its two halves. DecodeImage: LowEntry's BytesToImage of a PNG, the decoded UTexture2D or null when the call is
// unavailable or the decoder gave none; nothing references the texture afterwards, so the caller pins it or hands it to an
// engine array before the next garbage collection. DrawTexture: `texture` drawn over the whole of the render target `rt`,
// `width` x `height` pixels, in one canvas; `worldContext` is any live object of the world. Its results are DrawImage's but
// NoDecode. These, EncodeTarget, BeginCanvasOn, CreateTarget and the pixel calls use only the engine's and LowEntry's own functions:
// none needs a whiteboard class loaded (the board's own members do).
void* DecodeImage(const uint8_t* bytes, size_t len);
DrawResult DrawTexture(void* worldContext, void* rt, void* texture, int32_t width, int32_t height, Blend blend);
// The texture beside its own alpha, on a target of 2 * `width` x `height`, in one canvas: the left half is the texture as it is
// (opaque), the right half white times one minus the texture's alpha (white, then the texture in black, translucent), stored with
// the target's transfer curve. ReadTargetPixels answers every pixel opaque, so the alpha crosses as that colour. Results as
// DrawTexture's.
DrawResult DrawTextureWithMask(void* worldContext, void* rt, void* texture, int32_t width, int32_t height);
// The texture times `keep` plus `add`, per channel, in one canvas: DrawTexture, opaque, in the colour `keep`, then an additive
// K2_DrawTexture of no texture (which the engine draws white) in the colour `add`. Both alphas are 1. The additive draw writes
// colour alone, so the target keeps the picture's alpha, which a cut-out material reads.
DrawResult DrawTextureTinted(void* worldContext, void* rt, void* texture, int32_t width, int32_t height, const FLinearColor& keep,
                             const FLinearColor& add);

// A texture's size in pixels: a render target's own SizeX and SizeY, else whichever accessor the live class exposes
// (UTexture2D's Blueprint_GetSizeX and Y, else UTexture's GetSurfaceWidth and Height). False when the texture is not live or
// nothing resolved and ran. Game thread.
bool TextureSize(void* texture, int32_t& width, int32_t& height);

// KismetRenderingLibrary's FlushRenderingCommands, called when the class exposes it as a UFunction; false when it does not.
bool FlushRenderThread();

}  // namespace ue_wrap::whiteboard_draw
