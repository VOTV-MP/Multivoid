// coop/dev/content_measure.cpp -- see coop/dev/content_measure.h. The arm, the log shapes, the stroke job, the legs and the
// tick; the watch, the replay, the boards and the fresh-board arms are content_measure_{watch,replay,boards,ready}.cpp.
//
// Pacing: a leg waits on what it needs to be true (a board's render target exists, a stroke's ticks have run, the watch has
// settled), never on a clock. The fresh-render-target arms and board A's age count drill ticks, one per game frame, from the
// tick that first saw a board's render target non-null. The one clock is a bound on each wait for a spawned object to appear: it polls once per drill
// tick, and past kWaitMs it says INVALID, since nothing else ends a wait on an object that never comes.

#include "coop/dev/content_measure.h"

#include "content_measure_detail.h"

#include "ue_wrap/actors/whiteboard.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>

namespace coop::dev::content_measure {
namespace detail {

void Fact(const char* fact, const char* fmt, ...) {
    char buf[400];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    UE_LOGI("MEASURE %s = %s", fact, buf);
}

void Note(const char* fmt, ...) {
    char buf[400];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    UE_LOGI("[MEASURE-DRILL] %s", buf);
}

void Invalid(const char* fmt, ...) {
    char buf[400];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    coop::rig_verdict::Say(kTag, coop::rig_verdict::Outcome::Invalid, "%s", buf);
}

}  // namespace detail

namespace {

namespace D = detail;
namespace WB = ue_wrap::whiteboard_draw;
namespace E = ue_wrap::engine;
using D::Board;

using D::kSettleFrames;
using D::kWaitMs;

constexpr int kAimTicks = 3;             // ticks the camera is given to settle on a board before a trace
constexpr int kStrokeTicks = 40;         // ticks of a game stroke, the sheet's count
constexpr int kMidTick = 20;             // the tick a mid-stroke read happens at
constexpr float kYawSweep = 6.f;         // the camera's sweep over a board, degrees: about 16 uu at 150 uu
constexpr float kPitchSweep = 3.f;

enum class St : uint8_t {
    WaitWorld, Spawn, WaitReady, Ready, Watch, WaitWatch,
    L1Pre, L1Stroke, L1Read, L1Report,
    DetRep, DetRead, DetDestroy, DetSpawn, DetWait, L2Rep, L2Read,
    L3Destroy, L3Spawn, L3Wait, L3Pre, L3Rep, L3Read, L3Report,
    XDestroy, XSpawn, XWait, XPre, XRep, XRead, XReport,
    L4Destroy, L4Spawn, L4Wait, L4Pre, L4Stroke, L4Read, L4Report,
    Formats,
    Done
};

St g_st = St::WaitWorld;
uint64_t g_stAt = 0;
int g_wait = 0;              // ticks spent in the state, for Settled()
bool g_noisy = false;        // the determinism control found two identical replays reading differently
uint8_t g_encoding = 1;      // the LowEntry format byte whose readback is a PNG
bool g_encodingKnown = false;
std::string g_encodingFact;
bool g_off = false;          // a client, or the drill finished: nothing more to do
Board g_b[4];                // the ring's four slots
ue_wrap::CachedObjRef g_pen;
bool g_noRead = false;       // no render-target readback resolved
bool g_replayFailed[4] = {};  // a replay's engine calls did not all run, by board
bool g_nestedFailed = false;  // a nested-canvas replay's engine calls did not all run
double g_replayMs = -1.0;     // the game-thread cost of one segment of the exact replay
std::vector<D::Seg> g_segs;  // board A's recorded game calls, kept for the legs that run after A is destroyed
bool g_aInked = false;       // board A's game stroke changed its render target
uint64_t g_ticks = 0;        // drill ticks run, one per game frame
bool g_aReadySeen = false;   // board A's render target was seen non-null
uint64_t g_aReadyAt = 0;     // g_ticks at that tick
int g_aGate = 0;             // ticks board A's render target must have existed before its game stroke starts
WB::Image g_aPost;           // board A's read after its stroke, kept for the arms that run after A is destroyed
std::string g_rateFact;      // board A's stroke rate, said with the first-segment fact
int g_xRound = 0;            // 0 the first-segment arms (two boards), 1 the shared-canvas arms (three boards)
bool g_xFailed = false;      // a round's replay's engine calls did not all run

double NowSec() {
    static const double freq = [] { LARGE_INTEGER f; ::QueryPerformanceFrequency(&f); return static_cast<double>(f.QuadPart); }();
    LARGE_INTEGER t;
    ::QueryPerformanceCounter(&t);
    return static_cast<double>(t.QuadPart) / freq;
}

uint64_t Now() { return ::GetTickCount64(); }

void Go(St s) {
    g_st = s;
    g_stAt = Now();
    g_wait = 0;
}

// True once the state has waited kSettleFrames ticks: called once per tick by a state that reads a board, so the read is
// kSettleFrames frames after the state was entered, and the state was entered when the drawing ended.
bool Settled() { return ++g_wait > kSettleFrames; }

// The drill's one end other than DONE: INVALID said, the watch given back, nothing after it.
void Stop(const char* why) {
    D::Invalid("%s", why);
    g_st = St::Done;
    g_off = true;
    D::RemoveWatch();
}

void Late(const char* what) {
    if (Now() - g_stAt <= kWaitMs) return;
    char why[200];
    std::snprintf(why, sizeof(why), "%s did not come within %llu s", what, static_cast<unsigned long long>(kWaitMs / 1000));
    Stop(why);
}

int Fail(const char* why) {
    Stop(why);
    return -1;
}

bool On() {
    static const bool s = coop::config::ResolveEnum(::coop::config_registry::rows::content_drill) == "measure" || D::FormatsMode();
    return s;
}

// ---- readback and comparison ----------------------------------------------------------------------------------------

bool g_flushSeen = false;    // the engine's FlushRenderingCommands is a UFunction and ran

// The first read finds which LowEntry format byte gives a PNG: the game's own call passes 1, and a lossy format would make
// every count below a count of encoder noise. The byte found is the one every later read uses.
bool Read(Board& b, WB::Image& into) {
    if (WB::FlushRenderThread()) g_flushSeen = true;
    void* const surface = D::Surface(b);
    if (g_encodingKnown) {
        if (WB::ReadImage(surface, into, g_encoding)) return true;
        g_noRead = true;
        return false;
    }
    g_encodingKnown = true;
    std::string seen;
    for (const uint8_t enc : {uint8_t{1}, uint8_t{0}, uint8_t{2}, uint8_t{3}}) {
        if (!WB::ReadImage(surface, into, enc)) break;
        const char* const kind = into.raw ? "raw" : D::EncodingOf(into.bytes);
        if (into.raw || std::strcmp(kind, "png") == 0) {
            g_encoding = enc;
            char buf[80];
            std::snprintf(buf, sizeof(buf), "format %d (%s)", static_cast<int>(enc), kind);
            g_encodingFact = buf;
            return true;
        }
        seen += (seen.empty() ? "" : ", ") + std::string("format ") + std::to_string(enc) + " gave " + kind;
    }
    g_encodingFact = seen.empty() ? "UNMEASURABLE (no readback resolves)" : "UNMEASURABLE (no PNG: " + seen + ")";
    g_noRead = true;
    return false;
}

std::string Cmp(const WB::Image& a, const WB::Image& b) {
    const D::PixelDiff d = D::Compare(a, b);
    char buf[200];
    if (!d.ok) {
        std::snprintf(buf, sizeof(buf), "UNMEASURABLE (%s)", d.why);
        return buf;
    }
    if (d.px == 0 && d.maxDelta == 0) return "equal";
    std::snprintf(buf, sizeof(buf), "differs (%lld px, max delta %d)", static_cast<long long>(d.px), d.maxDelta);
    return buf;
}

// A pixel fact said after the determinism control found the readback noisy carries that in front of its value.
std::string Noisy(const std::string& v) { return g_noisy ? "(readback noisy) " + v : v; }

// ---- a game stroke ----------------------------------------------------------------------------------------------------

// A stroke by the game's own path: initDraw(true) opens the board's canvas, then for kStrokeTicks the camera is swept over
// the board by a fixed path so the board's tick traces it and draws, then initDraw(false) closes the canvas.
struct Job {
    enum class S : uint8_t { Aim, Trace, Open, Run, Close } s = S::Aim;
    Board* b = nullptr;
    bool midRead = false;           // read this board's render target at kMidTick
    WB::Image mid;
    int k = 0, aim = 0;
    int hold = 0;                   // ticks the stroke has stood still at kMidTick before the mid-stroke read
    bool flipped = false;
    D::Sights sights;               // what the stroke's ticks showed, said when it closes
    bool rate = false;              // count the board's makeTris calls against wall time while its canvas is open
    double t0 = 0.0;
    uint64_t ticks0 = 0;
    size_t calls0 = 0;
};
Job g_job;

void StartJob(Board& b, bool midRead, bool rate) {
    g_job = Job{};
    g_job.b = &b;
    g_job.midRead = midRead;
    g_job.rate = rate;
}

// The game's makeTris calls per second of the window the canvas was open, and the frame rate over the same window: the drill's
// ticks are one per game frame, so frames over the seconds spent is the fps, and the rate stands apart from it.
void CloseRate(const Job& j) {
    const double secs = NowSec() - j.t0;
    const uint64_t frames = g_ticks - j.ticks0;
    const size_t calls = D::SegsOf(D::Surface(*j.b), false).size() - j.calls0;
    char buf[200];
    if (!D::WatchLive()) {
        g_rateFact = "UNMEASURABLE (the gate's name watch on makeTris is not live)";
    } else if (secs <= 0.0 || frames == 0) {
        g_rateFact = "UNMEASURABLE (the stroke's window has no frames)";
    } else {
        std::snprintf(buf, sizeof(buf), "%.1f at %.1f fps", static_cast<double>(calls) / secs, static_cast<double>(frames) / secs);
        g_rateFact = buf;
    }
    D::Note("slot %d: %zu makeTris calls in %.3f s over %llu frames while the canvas was open", j.b->slot, calls, secs,
            static_cast<unsigned long long>(frames));
}

// 0 while it runs, 1 when the stroke is closed, -1 when it could not run (INVALID said).
int StepJob() {
    Job& j = g_job;
    void* const surface = D::Surface(*j.b);
    switch (j.s) {
    case Job::S::Aim:
        if (!D::Face(*j.b, j.flipped)) return Fail("a board's plane could not be read, or lies flat, so it cannot be faced");
        if (!D::LookAtBoard(*j.b, 0.f, 0.f)) return Fail("the camera could not be turned to a board");
        if (++j.aim >= kAimTicks) j.s = Job::S::Trace;
        return 0;
    case Job::S::Trace: {
        const int met = D::Sight(*j.b, j.flipped ? "turned, aim" : "aim", j.aim, j.sights);
        if (met < 0) return Fail("the board's lineTrace did not run");
        if (met > 0) {
            D::Note("slot %d: the camera's ray meets the board's plane%s", j.b->slot, j.flipped ? " (after turning it)" : "");
            j.sights = D::Sights{};
            j.s = Job::S::Open;
            return 0;
        }
        if (j.flipped) return Fail("the camera's ray does not meet a board's plane from either side at 150 uu");
        j.flipped = true;
        j.aim = 0;
        j.s = Job::S::Aim;
        return 0;
    }
    case Job::S::Open:
        if (!WB::InitDraw(surface, true, g_pen.Get())) return Fail("initDraw(true) did not run");
        // initDraw returns before it opens the canvas when the analog panels are playing a signal; then nothing can draw.
        if (!D::CanvasOpen(*j.b)) return Fail("initDraw(true) left the board's canvas closed or the board inactive");
        j.k = 0;
        if (j.rate) {
            j.calls0 = D::SegsOf(surface, false).size();
            j.ticks0 = g_ticks;
            j.t0 = NowSec();
        }
        j.s = Job::S::Run;
        return 0;
    case Job::S::Run: {
        const float k = static_cast<float>(j.k);
        D::LookAtBoard(*j.b, kYawSweep * std::sin(k * 0.35f), kPitchSweep * std::sin(k * 0.55f));
        // The stroke stands still at the mid tick for the settle frames, so that what the render thread was given up to
        // here has been drawn when the board is read; the held ticks are not sights and do not advance the stroke.
        if (j.midRead && j.k == kMidTick && j.hold < kSettleFrames) {
            ++j.hold;
            return 0;
        }
        if (D::Sight(*j.b, "stroke tick", j.k, j.sights) < 0) return Fail("the board's lineTrace did not run");
        if (j.k == kMidTick && j.midRead) Read(*j.b, j.mid);
        if (++j.k >= kStrokeTicks) j.s = Job::S::Close;
        return 0;
    }
    case Job::S::Close:
        if (j.rate) CloseRate(j);
        if (!WB::InitDraw(surface, false, g_pen.Get())) return Fail("initDraw(false) did not run");
        D::Note("slot %d: stroke closed; of %d ticks the ray met the plane on %d and the board's pointLoc moved on %d", j.b->slot,
                j.sights.ticks, j.sights.met, j.sights.moved);
        D::LookAtBoard(*j.b, 0.f, 0.f);
        return 1;
    }
    return 0;
}

// ---- legs -----------------------------------------------------------------------------------------------------------

bool AllReady(int n) {
    for (int i = 0; i < n; ++i)
        if (!D::Ready(g_b[i])) return false;
    return true;
}

bool SpawnAll(int n) {
    for (int i = 0; i < n; ++i)
        if (!D::SpawnBoard(g_b[i], i)) {
            Stop("a whiteboard did not spawn");
            return false;
        }
    return true;
}

void DestroyAll() {
    for (Board& b : g_b) D::Destroy(b);
}

// The carries the game's stroke shows across its recorded calls: what the next call's lastPos and vec2 hold.
void ReportCarries(const std::vector<D::Seg>& segs) {
    if (segs.size() < 2) {
        D::Fact("wb.lastpos_carry", "UNMEASURABLE (fewer than two recorded calls)");
        D::Fact("wb.vec2_carry", "UNMEASURABLE (fewer than two recorded calls)");
        return;
    }
    bool lastIsPoint = true, lastKept = true, vecIsVec1 = true;
    for (size_t i = 0; i + 1 < segs.size(); ++i) {
        const WB::StrokeState &a = segs[i].st, &n = segs[i + 1].st;
        lastIsPoint = lastIsPoint && n.lastPos[0] == a.pointLoc[0] && n.lastPos[1] == a.pointLoc[1];
        lastKept = lastKept && n.lastPos[0] == a.lastPos[0] && n.lastPos[1] == a.lastPos[1];
        vecIsVec1 = vecIsVec1 && n.vec2[0] == a.vec1[0] && n.vec2[1] == a.vec1[1];
    }
    D::Fact("wb.lastpos_carry", "%s", lastIsPoint ? "pointLoc" : lastKept ? "unchanged" : "other");
    D::Fact("wb.vec2_carry", "%s", vecIsVec1 ? "vec1" : "other");
}

void Leg1Report() {
    Board& a = g_b[0];
    const std::vector<D::Seg> segs = D::SegsOf(D::Surface(a), false);
    const std::string inked = Cmp(a.pre, a.post);
    const bool drew = inked.rfind("differs", 0) == 0;
    g_aInked = drew;
    {
        // A's read after its stroke closed and settled against A's own read before the stroke, and whether the render
        // target is the same object at both reads (a re-made one reads blank however the stroke went).
        const D::PixelDiff d = D::Compare(a.pre, a.post);
        void* const rtNow = WB::RtOf(D::Surface(a));
        if (d.ok)
            D::Note("slot 0: the game stroke inked %lld px against the board's own read before it (render target 0x%llX before, "
                    "0x%llX after: %s)",
                    static_cast<long long>(d.px), static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(a.rtPre)),
                    static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(rtNow)), a.rtPre == rtNow ? "the same" : "RE-MADE");
        else
            D::Note("slot 0: the board's two reads could not be compared (%s)", d.why);
    }
    if (!D::WatchLive()) D::Fact("wb.makeTris_seen", "UNMEASURABLE (the gate's name watch on makeTris is not live)");
    else if (!segs.empty()) D::Fact("wb.makeTris_seen", "%zu calls", segs.size());
    else if (drew) D::Fact("wb.makeTris_seen", "0 (the watch cannot see it: the stroke inked the board)");
    else D::Fact("wb.makeTris_seen", "0 (the stroke inked nothing, so nothing is proven)");
    D::Fact("wb.stroke_inked", "%s", inked == "equal" ? "no (the render target did not change)" : inked.c_str());
    ReportCarries(segs);
    int32_t rx = 0, ry = 0;
    if (WB::ResolutionOf(D::Surface(a), rx, ry)) D::Fact("wb.resolution", "%dx%d", rx, ry);
    else D::Fact("wb.resolution", "UNMEASURABLE (the member did not read)");
    g_segs = segs;
    // The echo: our own reflected call of makeTris on board B, and whether the watch fired for it.
    ue_wrap::field_io::TArrayView tris{};
    const uint64_t before = D::OursCount();
    if (!D::WatchLive()) D::Fact("wb.echo_refires", "UNMEASURABLE (the gate's name watch on makeTris is not live)");
    else if (!WB::MakeTris(D::Surface(g_b[1]), 2.f, tris)) D::Fact("wb.echo_refires", "UNMEASURABLE (the reflected call did not run)");
    else D::Fact("wb.echo_refires", "%s", D::OursCount() > before ? "yes" : "no");
    WB::FreeTris(tris);
    D::Fact("wb.readback_settle_frames", "%d", kSettleFrames);
    D::Fact("wb.readback_encoding", "%s", g_encodingFact.c_str());
    D::Fact("wb.flush_ufunction", "%s", g_flushSeen ? "yes (called before every readback)" : "no (KismetRenderingLibrary has none)");
}

// The determinism control, before any replay fact: the recorded calls of board A replayed twice onto two fresh boards, B1 and
// B2. Two readbacks that differ make every later pixel fact noise, and each says so.
void DetReplay() {
    const std::vector<D::Seg> segs = D::SegsOf(D::Surface(g_b[0]), false);
    D::FoldFrame();
    D::Fact("wb.segments_per_tick_max", "%d", D::MaxPerFrame());
    double per = 0.0;
    if (segs.empty()) {
        D::Fact("wb.replay_deterministic", "UNMEASURABLE (no game call was recorded on board A)");
        Go(St::DetDestroy);
    } else if (!D::Replay(D::Surface(g_b[1]), g_pen.Get(), segs, D::Mode::F32, per) ||
               !D::Replay(D::Surface(g_b[2]), g_pen.Get(), segs, D::Mode::F32, per)) {
        D::Fact("wb.replay_deterministic", "UNMEASURABLE (the replay's engine calls did not all run)");
        Go(St::DetDestroy);
    } else {
        Go(St::DetRead);
    }
}

void DetReport() {
    Read(g_b[1], g_b[1].post);
    Read(g_b[2], g_b[2].post);
    const std::string r = Cmp(g_b[1].post, g_b[2].post);
    g_noisy = r.rfind("differs", 0) == 0;
    D::Fact("wb.replay_deterministic", "%s", r.c_str());
}

void Leg2Replays() {
    const std::vector<D::Seg> segs = D::SegsOf(D::Surface(g_b[0]), false);
    struct Arm { const char* fact; int board; D::Mode mode; } arms[] = {
        {"wb.replay_f32_exact", 1, D::Mode::F32},
        {"wb.replay_points_only", 2, D::Mode::Points},
        {"wb.replay_u16", 3, D::Mode::U16},
    };
    for (const Arm& arm : arms) {
        if (segs.empty()) continue;
        double per = 0.0;
        if (!D::Replay(D::Surface(g_b[arm.board]), g_pen.Get(), segs, arm.mode, per)) g_replayFailed[arm.board] = true;
        else if (arm.mode == D::Mode::F32) g_replayMs = per;
    }
}

void Leg2Report() {
    const std::vector<D::Seg> segs = D::SegsOf(D::Surface(g_b[0]), false);
    struct Arm { const char* fact; int board; } arms[] = {
        {"wb.replay_f32_exact", 1}, {"wb.replay_points_only", 2}, {"wb.replay_u16", 3},
    };
    for (const Arm& arm : arms) {
        Board& b = g_b[arm.board];
        if (segs.empty()) {
            D::Fact(arm.fact, "UNMEASURABLE (no game call was recorded on board A)");
        } else if (!g_aInked) {
            D::Fact(arm.fact, "UNMEASURABLE (board A's game stroke inked nothing, so there is no inked board to compare with)");
        } else if (g_replayFailed[arm.board]) {
            D::Fact(arm.fact, "UNMEASURABLE (the replay's engine calls did not all run)");
        } else {
            Read(b, b.post);
            D::Fact(arm.fact, "%s", Noisy(Cmp(g_b[0].post, b.post)).c_str());
        }
    }
    if (g_replayMs >= 0.0) D::Fact("wb.draw_ms_per_segment", "%.3f ms", g_replayMs);
    else D::Fact("wb.draw_ms_per_segment", "UNMEASURABLE (no replay ran)");
}

// The nested-canvas replays: board A's recorded calls through our canvas on board E, whose one canvas stays open across the
// whole replay (a local writer's open canvas); halfway, F's own canvas is opened, drawn into and closed. E' is the same
// replay with no F, and E'' is E' again: the control, deterministic, so it must read equal to E'.
void Leg3Replays() {
    Board &e = g_b[0], &f = g_b[1], &e1 = g_b[2], &e2 = g_b[3];
    void* const pen = g_pen.Get();
    g_nestedFailed = !D::ReplayNested(D::Surface(e), pen, g_segs, D::Surface(f)) ||
                     !D::ReplayNested(D::Surface(e1), pen, g_segs, nullptr) ||
                     !D::ReplayNested(D::Surface(e2), pen, g_segs, nullptr);
}

void Leg3Report() {
    Board &e = g_b[0], &e1 = g_b[2], &e2 = g_b[3];
    if (g_segs.size() < 2) {
        D::Fact("wb.nested_canvas", "UNMEASURABLE (fewer than two recorded calls to replay)");
        return;
    }
    if (g_nestedFailed) {
        D::Fact("wb.nested_canvas", "UNMEASURABLE (the replay's engine calls did not all run)");
        return;
    }
    D::Fact("wb.nested_canvas", "%s", Noisy(Cmp(e.post, e1.post)).c_str());
    D::Fact("wb.nested_canvas_control", "%s", Noisy(Cmp(e1.post, e2.post)).c_str());
}

// The extra legs, after the nested-canvas facts. Round 0: board A's recorded stroke replayed from its points alone, the first
// segment too, with vec2 as the first segment's vec1 (board 0) and as zero (board 1), against A's own read. Round 1: board E's
// one open canvas given the first half of the replay and then the second half as a remote batch with E's four state members
// saved and restored around it (board 0), against the same replay with no batch (board 1), and that replay again (board 2).
int XBoards() { return g_xRound == 0 ? 2 : 3; }

void XReplays() {
    if (g_xRound == 0) {
        g_xFailed = !D::ReplayFromPoints(D::Surface(g_b[0]), g_pen.Get(), g_segs, D::FirstVec2::Vec1) ||
                    !D::ReplayFromPoints(D::Surface(g_b[1]), g_pen.Get(), g_segs, D::FirstVec2::Zero);
    } else {
        g_xFailed = !D::ReplaySharedCanvas(D::Surface(g_b[0]), g_pen.Get(), g_segs, true) ||
                    !D::ReplaySharedCanvas(D::Surface(g_b[1]), g_pen.Get(), g_segs, false) ||
                    !D::ReplaySharedCanvas(D::Surface(g_b[2]), g_pen.Get(), g_segs, false);
    }
}

void XReport() {
    if (g_xRound == 0) {
        const char* why = nullptr;
        if (g_segs.empty()) why = "no game call was recorded on board A";
        else if (!g_aInked) why = "board A's game stroke inked nothing, so there is no inked board to compare with";
        else if (g_xFailed) why = "the replay's engine calls did not all run";
        if (why) {
            D::Fact("wb.first_segment_from_points", "UNMEASURABLE (%s)", why);
        } else {
            const std::string withVec1 = Cmp(g_aPost, g_b[0].post), withZero = Cmp(g_aPost, g_b[1].post);
            if (withVec1 == "equal")
                D::Fact("wb.first_segment_from_points", "%s", Noisy(withVec1).c_str());
            else
                D::Fact("wb.first_segment_from_points", "%s with the first vec2 = vec1; with the first vec2 zero: %s",
                        Noisy(withVec1).c_str(), withZero.c_str());
        }
        D::Fact("wb.segments_per_second", "%s", g_rateFact.c_str());
    } else if (g_segs.size() < 2) {
        D::Fact("wb.shared_canvas", "UNMEASURABLE (fewer than two recorded calls to replay)");
    } else if (g_xFailed) {
        D::Fact("wb.shared_canvas", "UNMEASURABLE (the replay's engine calls did not all run)");
    } else {
        D::Fact("wb.shared_canvas", "%s", Noisy(Cmp(g_b[0].post, g_b[1].post)).c_str());
        D::Fact("wb.shared_canvas_control", "%s", Noisy(Cmp(g_b[1].post, g_b[2].post)).c_str());
    }
}

void Leg4Report() {
    Board& g = g_b[0];
    const WB::Image& mid = g_job.mid;
    if (g.pre.bytes.empty() || g.post.bytes.empty() || mid.bytes.empty()) {
        D::Fact("wb.rt_midstroke", "UNMEASURABLE (no render-target readback resolves)");
        return;
    }
    const D::PixelDiff stroke = D::Compare(g.pre, g.post), toPre = D::Compare(mid, g.pre), toPost = D::Compare(mid, g.post);
    if (!stroke.ok || !toPre.ok || !toPost.ok) {
        D::Fact("wb.rt_midstroke", "UNMEASURABLE (%s)", !stroke.ok ? stroke.why : !toPre.ok ? toPre.why : toPost.why);
        return;
    }
    if (stroke.px == 0) {
        D::Fact("wb.rt_midstroke", "UNMEASURABLE (the stroke inked nothing)");
        return;
    }
    const char* const verdict = toPost.px == 0 ? "holds_stroke" : toPre.px == 0 ? "blank" : "partial";
    char buf[160];
    std::snprintf(buf, sizeof(buf), "%s (%lld px from the board before the stroke, %lld px from the board after it, %lld px inked)",
                  verdict, static_cast<long long>(toPre.px), static_cast<long long>(toPost.px), static_cast<long long>(stroke.px));
    D::Fact("wb.rt_midstroke", "%s", Noisy(buf).c_str());
}

void Finish() {
    D::RemoveWatch();
    D::Fact("wb.done", "%s", g_noRead ? "yes (some readbacks were unavailable)" : "yes");
    UE_LOGI("rig: VERDICT %s DONE -- measured, nothing judged", D::kTag);
    Go(St::Done);
    g_off = true;
}

bool WorldReady() {
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    return me && coop::host_world_settle::Settled() && E::TryGetActorLocation(me, at);
}

void Step() {
    switch (g_st) {
    case St::WaitWorld:
        if (WorldReady()) Go(St::Spawn);
        return;
    case St::Spawn:
        if (!D::SpawnPen(g_pen)) { Stop("the pen did not spawn"); return; }
        if (!SpawnAll(4)) return;
        Go(St::WaitReady);
        return;
    case St::WaitReady:
        if (!g_aReadySeen && D::Ready(g_b[0])) {
            g_aReadySeen = true;
            g_aReadyAt = g_ticks;
        }
        if (AllReady(4) && g_pen.Get()) Go(St::Ready);
        else Late("a board's render target");
        return;
    case St::Ready: {
        const char* why = "";
        const int r = D::StepReady(g_pen.Get(), why);
        if (r < 0) {
            Stop(why);
        } else if (r > 0) {
            g_aGate = D::ReadyGate();
            D::Note("board A's game stroke starts %d frames after its render target appeared", g_aGate);
            Go(St::Watch);
        }
        return;
    }
    case St::Watch:
        if (!D::InstallWatch()) D::Note("the gate refused the makeTris watch; its facts will say so");
        Go(St::WaitWatch);
        return;
    case St::WaitWatch:
        if (D::WatchSettled()) {
            D::Note("the makeTris watch is %s", D::WatchLive() ? "live" : "NOT live");
            Go(St::L1Pre);
        } else Late("the makeTris watch");
        return;
    case St::L1Pre:
        // Board A's game stroke starts only once its render target has existed for the fresh-target fact's offset plus a margin.
        if (g_ticks - g_aReadyAt < static_cast<uint64_t>(g_aGate)) return;
        if (!Settled()) return;
        Read(g_b[0], g_b[0].pre);
        g_b[0].rtPre = WB::RtOf(D::Surface(g_b[0]));
        StartJob(g_b[0], false, true);
        Go(St::L1Stroke);
        return;
    case St::L1Stroke: {
        const int r = StepJob();
        if (r > 0) Go(St::L1Read);
        return;
    }
    case St::L1Read:
        if (!Settled()) return;
        Read(g_b[0], g_b[0].post);
        g_aPost = g_b[0].post;
        if (D::FormatsMode()) { Go(St::Formats); return; }
        Go(St::L1Report);
        return;
    case St::L1Report:
        Leg1Report();
        Go(St::DetRep);
        return;
    case St::DetRep:
        DetReplay();
        return;
    case St::DetRead:
        if (!Settled()) return;
        DetReport();
        Go(St::DetDestroy);
        return;
    case St::DetDestroy:
        D::Destroy(g_b[1]);
        D::Destroy(g_b[2]);
        Go(St::DetSpawn);
        return;
    case St::DetSpawn:
        if (!D::SpawnBoard(g_b[1], 1) || !D::SpawnBoard(g_b[2], 2)) { Stop("a whiteboard did not spawn"); return; }
        Go(St::DetWait);
        return;
    case St::DetWait:
        if (D::Ready(g_b[1]) && D::Ready(g_b[2])) Go(St::L2Rep);
        else Late("a board's render target");
        return;
    case St::L2Rep:
        Leg2Replays();
        Go(St::L2Read);
        return;
    case St::L2Read:
        if (!Settled()) return;
        Leg2Report();
        Go(St::L3Destroy);
        return;
    case St::L3Destroy:
        DestroyAll();
        Go(St::L3Spawn);
        return;
    case St::L3Spawn:
        if (!SpawnAll(4)) return;
        Go(St::L3Wait);
        return;
    case St::L3Wait:
        if (AllReady(4)) Go(St::L3Pre);
        else Late("a board's render target");
        return;
    case St::L3Pre:
        if (!Settled()) return;
        Go(St::L3Rep);
        return;
    case St::L3Rep:
        Leg3Replays();
        Go(St::L3Read);
        return;
    case St::L3Read:
        if (!Settled()) return;
        for (int i : {0, 2, 3}) Read(g_b[i], g_b[i].post);
        Go(St::L3Report);
        return;
    case St::L3Report:
        Leg3Report();
        Go(St::XDestroy);
        return;
    case St::XDestroy:
        DestroyAll();
        Go(St::XSpawn);
        return;
    case St::XSpawn:
        if (!SpawnAll(XBoards())) return;
        Go(St::XWait);
        return;
    case St::XWait:
        if (AllReady(XBoards())) Go(St::XPre);
        else Late("a board's render target");
        return;
    case St::XPre:
        if (!Settled()) return;
        XReplays();
        Go(St::XRead);
        return;
    case St::XRead:
        if (!Settled()) return;
        for (int i = 0; i < XBoards(); ++i) Read(g_b[i], g_b[i].post);
        Go(St::XReport);
        return;
    case St::XReport:
        XReport();
        if (++g_xRound < 2) Go(St::XDestroy);
        else Go(St::L4Destroy);
        return;
    case St::L4Destroy:
        DestroyAll();
        Go(St::L4Spawn);
        return;
    case St::L4Spawn:
        if (!D::SpawnBoard(g_b[0], 0)) { Stop("a whiteboard did not spawn"); return; }
        Go(St::L4Wait);
        return;
    case St::L4Wait:
        if (AllReady(1)) Go(St::L4Pre);
        else Late("a board's render target");
        return;
    case St::L4Pre:
        if (!Settled()) return;
        Read(g_b[0], g_b[0].pre);
        StartJob(g_b[0], true, false);
        Go(St::L4Stroke);
        return;
    case St::L4Stroke:
        if (StepJob() > 0) Go(St::L4Read);
        return;
    case St::L4Read:
        if (!Settled()) return;
        Read(g_b[0], g_b[0].post);
        Go(St::L4Report);
        return;
    case St::L4Report:
        Leg4Report();
        Finish();
        return;
    case St::Formats: {
        const char* why = "";
        if (D::StepFormats(g_b[0], why) < 0) Stop(why);
        else Finish();
        return;
    }
    case St::Done:
        return;
    }
}

}  // namespace

namespace detail {
bool ReadBoard(Board& b, WB::Image& into) { return Read(b, into); }
}  // namespace detail

void Tick(coop::net::Session* session) {
    D::TickFirstDraw(session);   // the client's first-draw arm; a latched enum read unless content_drill=firstdraw
    if (g_off || !On()) return;
    if (session && session->running() && session->role() == coop::net::Role::Client) {
        D::Note("host only: this peer is a client, so it measures nothing");
        g_off = true;
        return;
    }
    ++g_ticks;
    D::FoldFrame();
    Step();
}

}  // namespace coop::dev::content_measure
