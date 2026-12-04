// coop/dev/content_measure_detail.h -- what the measure drill's files share: its log shapes, the recorded makeTris calls,
// the replay routine and the boards it spawns. Impl-private: nothing outside coop/dev includes it. Game thread.

#pragma once

#include "ue_wrap/actors/whiteboard.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/types.h"

#include <cstdint>
#include <string>
#include <vector>

namespace coop::net { class Session; }

namespace coop::dev::content_measure::detail {

namespace WB = ue_wrap::whiteboard_draw;

inline constexpr const char* kTag = "measure";

inline constexpr uint64_t kWaitMs = 30000;   // a spawned object must appear within this
// Game frames a board is given after its last draw before it is read. A canvas's draws are commands on the render thread,
// which runs frames behind the game thread; a readback taken in the frame that ended the drawing can see the board before
// the last triangles landed. The count is of the drill's own ticks, one per game frame, and is said in a MEASURE line.
inline constexpr int kSettleFrames = 5;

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
// The same segment drawn with a given material (a pen's `mat` or any other), and on a given render target through the board's
// makeTris (a scratch target, which the board's own state members are written for).
bool DrawOneWith(void* board, void* material, const Seg& seg);
bool DrawOneOn(void* board, void* rt, void* material, const Seg& seg);
// `segs` replayed exactly (F32) through ONE canvas on `board`, standing in for a local writer's open canvas. When `other` is
// set, halfway through, while that canvas is still open, the first recorded segment is drawn on `other` by its own canvas,
// opened and closed there.
bool ReplayNested(void* board, void* pen, const std::vector<Seg>& segs, void* other);
// What the BP leaves in vec2 at a stroke's first segment: nothing sets it before then (a fresh board holds zero), or the
// segment's own vec1.
enum class FirstVec2 : uint8_t { Zero, Vec1 };
// `segs` replayed through ONE canvas from their POINTS alone, the first segment included: the pen-down point is the first
// recorded lastPos, every later lastPos the point drawn before it, vec1 the rotated normal of each step, vec2 the previous
// vec1 and, for the first segment, `first`. Nothing else is read from the record. The size is the pen's, 2.
bool ReplayFromPoints(void* board, void* pen, const std::vector<Seg>& segs, FirstVec2 first);
// `segs` replayed exactly through ONE open canvas on `board`, standing in for a local writer's. With `remoteBatch`, the second
// half is drawn as a remote batch into that same open canvas: the board's lastPos, pointLoc, vec1 and vec2 are saved before it
// and restored after it, and only then is the canvas closed.
bool ReplaySharedCanvas(void* board, void* pen, const std::vector<Seg>& segs, bool remoteBatch);

// ---- the pixels (content_measure_pixels.cpp) ----

struct Rgba {
    int w = 0, h = 0;
    std::vector<uint8_t> px;   // w * h * 4, RGBA, rows top to bottom
};
// "png", "jpeg", "bmp" or "unknown", from the file's first bytes.
const char* EncodingOf(const std::vector<uint8_t>& file);
// A PNG (8-bit, colour type 2 or 6, no interlacing) decoded to RGBA; false with `why` set when it is anything else.
bool DecodePng(const std::vector<uint8_t>& file, Rgba& out, const char*& why);
// Two readbacks compared pixel by pixel (an encoded one decoded first): `px` pixels differ in some channel, by `maxDelta`
// at most. `ok` false means they could not be compared, and `why` says so.
struct PixelDiff {
    bool ok = false;
    const char* why = "";
    int64_t px = 0;
    int maxDelta = 0;
};
PixelDiff Compare(const WB::Image& a, const WB::Image& b);

// ---- the boards (content_measure_boards.cpp) ----

struct Board {
    ue_wrap::CachedObjRef prop;
    ue_wrap::CachedObjRef surface;
    int slot = 0;
    void* rtPre = nullptr;   // the render target at the board's read before its stroke, to tell a re-made one
    WB::Image pre, post;
};

// The ring the boards stand on is fixed at the first call: the camera's place and heading, 150 uu out, a quarter turn per slot.
bool SpawnBoard(Board& b, int slot);
bool SpawnPen(ue_wrap::CachedObjRef& pen);
// The surface and its render target exist (the board's own makeRT has run).
bool Ready(Board& b);
// The board turned about the vertical until its plane component's normal (not the actor's axis) points at the camera, or
// away from it with `flip`; the same target every call, so repeating it is harmless.
bool Face(Board& b, bool flip);
// The control rotation that looks at the plane component's world centre, plus the offsets.
bool LookAtBoard(Board& b, float yawOffset, float pitchOffset);

// What a stroke's ticks have shown so far, for the closing line.
struct Sights {
    int ticks = 0, met = 0, moved = 0;
    float prevPoint[2] = {0.f, 0.f};
    bool havePrev = false;
};
// One line saying what the board's own tick would see now: the camera manager actor's place and forward (what lineTrace
// reads), the ray's hit and the board pixel it lands on, and the state the board's last tick left (`pointLoc` moves only
// when a tick got as far as its draw). 1 the ray met the plane, 0 it did not, -1 the call did not run.
int Sight(Board& b, const char* when, int k, Sights& s);
// Whether the board holds an open canvas and is active, the two things initDraw(true) sets, and a line saying so.
bool CanvasOpen(Board& b);
void Destroy(Board& b);
void* Surface(Board& b);

// ---- the readiness arms (content_measure_ready.cpp) ----

// One board's render target read back through the drill's own readback (content_measure.cpp: it finds the PNG format byte).
bool ReadBoard(Board& b, WB::Image& into);
// The fresh-board arms, one drill tick per call: 0 while they run, 1 when every arm has reported, -1 when the drill cannot go
// on, with `why` set. No arm reads a board before its draw; each is read once, after the settle, against a blank reference.
int StepReady(void* pen, const char*& why);
// Frames after a board's render target appeared that board A's game stroke waits, from the arms' first inking offset.
int ReadyGate();
// The one fixed segment every fresh-board draw makes: a horizontal run across the middle of the board's resolution.
bool FixedSegment(void* surface, float size, Seg& out, const char*& why);

// ---- the picture formats (content_measure_formats.cpp) ----

// `[dev] content_drill=formats`: the host's drill runs the measure drill's stroke legs, then this arm.
bool FormatsMode();
// The stroked board `a` read through the game's encoders, the bay window's getCode, and initDraw(false) twice, each as a MEASURE
// line: 1 when they are said, -1 with `why` set when the drill cannot go on.
int StepFormats(Board& a, const char*& why);

// ---- the format walks (content_measure_formats_walk.cpp) ----

// A PNG's IHDR: `ok` false when the bytes hold none.
struct PngHead {
    bool ok = false;
    uint32_t w = 0, h = 0;
    uint8_t depth = 0, colour = 0, interlace = 0;
};
PngHead PngHeaderOf(const std::vector<uint8_t>& file);
// The chunk types in order with each length (a run of one type folded), and what follows IEND.
std::string PngChunkList(const std::vector<uint8_t>& file);
// The byte count, each marker with its length, the SOF's precision, size and components, the SOS and RSTn counts, the bytes
// after EOI.
std::string JpegSegmentList(const std::vector<uint8_t>& file);
// A list cut to what one MEASURE line holds.
std::string ClipFact(const std::string& s);

// ---- a material's first draw, on a client (content_measure_firstdraw.cpp) ----

// `[dev] content_drill=firstdraw`: once this client's world is up, every pen material's first draw in the process and its
// second on a fresh board, with `content_prewarm` a draw of each onto a scratch target first. A latched read when off.
void TickFirstDraw(coop::net::Session* session);

}  // namespace coop::dev::content_measure::detail
