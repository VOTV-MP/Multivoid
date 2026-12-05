// coop/dev/custompic_measure_detail.h -- what the custom-picture measure drill's files share: its log shape (the whiteboard
// measure drill's, one line shape for every drill of the family), the captures' record and the two legs' steps.
// Impl-private: nothing outside coop/dev includes it. Game thread.

#pragma once

#include "content_measure_detail.h"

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
// The facts of the source's capture `a` at `side` and its second capture `b`, as `MEASURE cp.src<src>.S<side>.*`.
void ReportSize(int src, int32_t side, const Capture& a, const Capture& b);

// ---- the sources and the loop over them (custompic_measure_sources.cpp) ----

// One tick per call: up to four photo-sized textures found, loaded and said, then for each, at each size, two fresh captures
// and their facts, the step-down answer and a streaming check. 0 while it runs, 1 when every fact is said; `s1024` then holds
// the first source's 1024 px capture (ok false when it did not run). `world` is any live object of the world.
int StepCapture(void* world, Capture& s1024);

// ---- M3 (custompic_measure_apply.cpp) ----

// One tick per call: the 1024 px bytes decoded, appended to the gamemode's `posters` under `mv_measure0`, a spawned poster
// painted from it and read back, then importAssets, the re-append and the second paint. 0 while it runs, 1 when every fact is said.
int StepApply(void* world, const Capture& s1024);

}  // namespace coop::dev::custompic_measure::detail
