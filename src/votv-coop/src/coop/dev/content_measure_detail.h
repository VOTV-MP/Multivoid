// coop/dev/content_measure_detail.h -- what the measure drill's files share: its log shapes, the recorded makeTris calls,
// the replay routine and the boards it spawns. Impl-private: nothing outside coop/dev includes it. Game thread.

#pragma once

#include "ue_wrap/actors/whiteboard.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/types.h"

#include <cstdint>
#include <vector>

namespace coop::dev::content_measure::detail {

namespace WB = ue_wrap::whiteboard_draw;

inline constexpr const char* kTag = "measure";

// `MEASURE <fact> = <value>`: the one line shape the drill's findings are read from.
void Fact(const char* fact, const char* fmt, ...);
// A progress line; not a finding.
void Note(const char* fmt, ...);
// The drill's one INVALID, said where a bound ends it.
void Invalid(const char* fmt, ...);

// ---- the recorded makeTris calls (content_measure_watch.cpp) ----

// One call of whiteboard_C::makeTris as the script gate saw it: the board, whether our own reflected call made it, the
// size parameter, and the board's state members at the body's entry.
struct Seg {
    void* board;
    bool ours;
    float size;
    WB::StrokeState st;
};

// Register the name watch and hold the gate; false when the gate refused the row. Settled says the watch is live or dead.
bool InstallWatch();
bool WatchSettled();
bool WatchLive();
void RemoveWatch();

// The calls recorded so far, all boards, in order. A game stroke's calls are the ones with `ours` false.
const std::vector<Seg>& Segs();
std::vector<Seg> SegsOf(void* board, bool ours);
uint64_t OursCount();
// Folds the calls since the last frame into the maximum per frame; call once at the start of each drill tick.
void FoldFrame();
int MaxPerFrame();

// ---- the replay (content_measure_replay.cpp) ----

enum class Mode : uint8_t { F32, Points, U16 };
// Draws `segs` on `board` through our own canvas: the board's state members set from the record (F32) or recomputed from
// the points as the ubergraph does (Points, U16 after rounding the points to u16). `msPerSeg` receives the game-thread
// cost of one segment (state write, makeTris, draw).
bool Replay(void* board, void* pen, const std::vector<Seg>& segs, Mode mode, double& msPerSeg);
// One segment drawn into the board's own canvas, opened and closed here.
bool DrawOne(void* board, void* pen, const Seg& seg);

// ---- the boards (content_measure_boards.cpp) ----

struct Board {
    ue_wrap::CachedObjRef prop;
    ue_wrap::CachedObjRef surface;
    int slot = 0;
    WB::Image pre, post;
};

// The ring the boards stand on is fixed at the first call: the camera's place and heading, 150 uu out, a quarter turn per slot.
bool SpawnBoard(Board& b, int slot);
bool SpawnPen(ue_wrap::CachedObjRef& pen);
// The surface and its render target exist (the board's own makeRT has run).
bool Ready(Board& b);
// The board turned to face the camera, and the control rotation that looks at its plane (`flip` turns it half a circle first).
bool Face(Board& b, bool flip);
bool LookAtBoard(Board& b, float yawOffset, float pitchOffset);
void Destroy(Board& b);
void* Surface(Board& b);

}  // namespace coop::dev::content_measure::detail
