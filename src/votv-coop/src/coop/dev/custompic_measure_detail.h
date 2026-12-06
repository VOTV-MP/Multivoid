// coop/dev/custompic_measure_detail.h -- what the custom-picture measure drill's files share: its log shape (the whiteboard
// measure drill's, one line shape for every drill of the family), the captures' record and the two legs' steps.
// Impl-private: nothing outside coop/dev includes it. Game thread.

#pragma once

#include "content_measure_detail.h"

#include "ue_wrap/core/reflection.h"

#include <cstdint>
#include <string>
#include <vector>

namespace coop::dev::custompic_measure::detail {

using ::coop::dev::content_measure::detail::Fact;
using ::coop::dev::content_measure::detail::Note;

inline constexpr uint64_t kWaitMs = 30000;   // a spawned object must appear within this
// Game frames the drill waits after a call that may run on later frames, said in a MEASURE line where it is used.
inline constexpr int kSettleFrames = 5;

// `MEASURE cp.<step> = skipped (<why>)`: a step that cannot run says so and the drill goes on.
void Skipped(const char* step, const char* why);

// One capture of the source texture: the PNG the whiteboard's own encoder wrote and what it cost.
struct Capture {
    bool ok = false;
    const char* why = "";
    std::vector<uint8_t> png;
    double msDraw = -1.0;     // the texture's draw and the render-thread flush, wall time on the game thread
    double msEncode = -1.0;   // LowEntry's encode of the target: its readback and the PNG compression
    double rtMs = -1.0;       // CreateRenderTarget2D alone
    uint32_t crc = 0;
    int32_t w = 0, h = 0;
};

// ---- M1 (custompic_measure_capture.cpp) ----

// A texture's pixel size by whichever size accessor the live class exposes (UTexture2D's Blueprint_GetSizeX/Y, else UTexture's
// GetSurfaceWidth/Height); `how` names the accessor. False, `how` untouched, when none resolves or runs.
bool TextureSize(void* tex, int32_t& w, int32_t& h, std::string& how);

// The render-target size for `side` px on the long side of a `srcW` x `srcH` source (square when the size is unknown).
void TargetSize(int32_t srcW, int32_t srcH, int32_t side, int32_t& w, int32_t& h);
// One fresh render target of `w` x `h`, `tex` drawn over it and encoded by the whiteboard's capture; false with `out.why` set
// when a step did not run. `world` is any live object of the world.
bool TakeCapture(void* world, void* tex, int32_t w, int32_t h, Capture& out);
// The strict PNG walk's answer over `png` as a picture of `w` x `h` ("ok", "grammar", "allowlist" or "dimensions"), with the
// bound the whiteboard derives from the size.
const char* WalkAnswer(const uint8_t* png, size_t len, int32_t w, int32_t h);
// The facts of the source's capture `a` at `side` and its second capture `b`, as `MEASURE cp.src<src>.S<side>.*`.
void ReportSize(int src, int32_t side, const Capture& a, const Capture& b);

// ---- the raw leg (custompic_measure_raw.cpp) ----

// One source at `side` px on the long side, drawn into a fresh target and read back as raw pixels on the game thread, then
// PNG-encoded by miniz on a worker thread (the game thread waits on it, in the drill only), walked, compared with the LowEntry
// encode's `lowBytes`, and decoded as a client would decode it. `MEASURE cp.src<src>.S<side>.{ms_readback, ms_swizzle,
// ms_miniz, ms_miniz_wall, miniz_bytes, miniz_walk, miniz_vs_lowentry, ms_decode, decode_dims}`; a step that cannot run says so.
void RawLeg(void* world, int src, void* tex, int32_t srcW, int32_t srcH, int32_t side, size_t lowBytes);
// Whether the raw leg has run the first source's 1024 px miniz PNG through the raw-texture timing (`cp.rawtex.{source,
// ms_inflate, ms_rawtex, dims}`: inflated on a worker, then made a texture by LowEntry's PixelsToTexture2D).
bool RawTexMeasured();

// ---- the raw-texture search (custompic_measure_rawtex.cpp) ----

// Whether any UFUNCTION of the loaded library classes makes a texture from raw pixels (a byte or colour array in, a width and
// a height, a texture out): `cp.rawtex`, with every candidate and the near misses as lines, and the timings it owes.
void ReportRawTexture();

// ---- the sources and the loop over them (custompic_measure_sources.cpp) ----

// One tick per call: up to four photo-sized textures found, loaded and said, then for each, at each size, two fresh captures
// and their facts, the step-down answer and a streaming check. 0 while it runs, 1 when every fact is said; `s1024` then holds
// the first source's 1024 px capture (ok false when it did not run). `world` is any live object of the world.
int StepCapture(void* world, Capture& s1024);

// ---- M3 (custompic_measure_apply.cpp) ----

// One tick per call: the 1024 px bytes decoded, appended to the gamemode's `posters` under `mv_measure0`, a spawned poster
// painted from it and read back, then importAssets, the re-append and the second paint, then the paint gate's two routes on the
// same poster (custompic_measure_gate.cpp). 0 while it runs, 1 when every fact is said.
int StepApply(void* world, const Capture& s1024);

// The spawned poster as the gate leg needs it: the actor, the texture appended for it and the name the lists hold it under.
// The helpers read and paint the same poster M3 painted.
struct PosterInfo {
    void* actor = nullptr;
    void* appended = nullptr;
    ue_wrap::reflection::FName name{};
};
PosterInfo ThePoster();
bool PosterPaint();                  // poster_C::setPoster, by the dispatch an instance of its class makes
bool PosterTex(void*& tex);          // the material's "tex" parameter; false when the engine call did not run
bool PosterClearTex();               // "tex" set to null, so the next paint's effect is the only thing it can show
const char* TexClass(void* tex);     // "appended" (the pinned texture), "other" or "null"
void* PosterMaterial();              // the poster's dynamic material, or null
bool MaterialTex(void* mat, void*& tex);   // a dynamic material's "tex" through K2_GetTextureParameterValue; false when it did not run

// ---- the default-picture leg (custompic_measure_defaults.cpp) ----

// One tick per call, after M3's restore: each piece class's default "tex" (its dynamic material's PARENT's, read through a fresh
// dynamic material made from it) as `cp.default.<class>`, then on the poster the default written back over its host picture
// (`cp.default.hide`) and a null written (`cp.default.null`); the poster is repainted from `mv_measure0` after. 0 while it runs,
// 1 when every fact is said and the spawned pieces are gone. `world` is any live object of the world.
int StepDefaults(void* world);
// Every default fact not yet said says skipped with `why`: M3 ended before it reached the leg.
void SkipDefaults(const char* why);

// ---- the paint gate's two routes (custompic_measure_gate.cpp) ----

// One tick per call, on the spawned poster painted from `mv_measure0`: a script_gate watch on poster_C::setPoster is
// registered and settles, then the CANCEL route (a call through ProcessEvent and a call the poster's own Blueprint makes), the
// SWAP route (the host's name in `filename`, the appended name for the body only) and a repaint from inside the POST are read.
// 0 while it runs, 1 when every fact is said and the watch is given back.
int StepGate();
// Every gate fact says skipped with `why`: M3 ended before it reached the gate.
void SkipGate(const char* why);

}  // namespace coop::dev::custompic_measure::detail
