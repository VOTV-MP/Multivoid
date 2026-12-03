// coop/dev/content_measure.cpp -- see coop/dev/content_measure.h. The arm, the log shapes, the stroke job, the legs and the
// tick; the watch, the replay and the boards are content_measure_{watch,replay,boards}.cpp.
//
// Pacing: a leg waits on what it needs to be true (a board's render target exists, a stroke's ticks have run, the watch has
// settled), never on a clock. The one clock is a bound on each wait for a spawned object to appear: it polls once per drill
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

constexpr uint64_t kWaitMs = 30000;      // a spawned object must appear within this
constexpr int kAimTicks = 3;             // ticks the camera is given to settle on a board before a trace
constexpr int kStrokeTicks = 40;         // ticks of a game stroke, the sheet's count
constexpr int kMidTick = 20;             // the tick an interference or a mid-stroke read happens at
constexpr float kYawSweep = 6.f;         // the camera's sweep over a board, degrees: about 16 uu at 150 uu
constexpr float kPitchSweep = 3.f;

enum class St : uint8_t {
    WaitWorld, Spawn, WaitReady, Watch, WaitWatch,
    L1Pre, L1Stroke, L1Read, L1Report,
    L3Destroy, L3Spawn, L3Wait, L3Pre, L3Stroke, L3Read, L3Report,
    L4Destroy, L4Spawn, L4Wait, L4Pre, L4Stroke, L4Report,
    Done
};

St g_st = St::WaitWorld;
uint64_t g_stAt = 0;
bool g_off = false;          // a client, or the drill finished: nothing more to do
Board g_b[4];                // the ring's four slots
ue_wrap::CachedObjRef g_pen;
bool g_noRead = false;       // no render-target readback resolved
int g_j = 0;                 // the stroke index inside leg 3
D::Seg g_ref{};              // a recorded segment of board A, for the nested-canvas leg
bool g_haveRef = false;

uint64_t Now() { return ::GetTickCount64(); }

void Go(St s) {
    g_st = s;
    g_stAt = Now();
}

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
    static const bool s = coop::config::ResolveEnum(::coop::config_registry::rows::content_drill) == "measure";
    return s;
}

// ---- readback and comparison ----------------------------------------------------------------------------------------

bool Read(Board& b, WB::Image& into) {
    if (WB::ReadImage(D::Surface(b), into)) return true;
    g_noRead = true;
    return false;
}

std::string Cmp(const WB::Image& a, const WB::Image& b) {
    if (a.bytes.empty() || b.bytes.empty()) return "UNMEASURABLE (no render-target readback resolves)";
    const int64_t d = WB::Diff(a, b);
    char buf[120];
    if (d < 0) return "UNMEASURABLE (the two readbacks are not comparable)";
    if (d == 0) return "equal";
    if (a.raw) std::snprintf(buf, sizeof(buf), "differs (%lld pixels)", static_cast<long long>(d));
    else std::snprintf(buf, sizeof(buf), "differs (encoded file: no pixel count)");
    return buf;
}

// ---- a game stroke ----------------------------------------------------------------------------------------------------

// A stroke by the game's own path: initDraw(true) opens the board's canvas, then for kStrokeTicks the camera is swept over
// the board by a fixed path so the board's tick traces it and draws, then initDraw(false) closes the canvas.
struct Job {
    enum class S : uint8_t { Aim, Trace, Open, Run, Close } s = S::Aim;
    Board* b = nullptr;
    Board* interfereOn = nullptr;   // a board to draw one segment on at kMidTick, inside this stroke
    bool midRead = false;           // read this board's render target at kMidTick
    WB::Image mid;
    int k = 0, aim = 0;
    bool flipped = false;
    D::Sights sights;               // what the stroke's ticks showed, said when it closes
};
Job g_job;

void StartJob(Board& b, Board* interfereOn, bool midRead) {
    g_job = Job{};
    g_job.b = &b;
    g_job.interfereOn = interfereOn;
    g_job.midRead = midRead;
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
        j.s = Job::S::Run;
        return 0;
    case Job::S::Run: {
        const float k = static_cast<float>(j.k);
        D::LookAtBoard(*j.b, kYawSweep * std::sin(k * 0.35f), kPitchSweep * std::sin(k * 0.55f));
        if (D::Sight(*j.b, "stroke tick", j.k, j.sights) < 0) return Fail("the board's lineTrace did not run");
        if (j.k == kMidTick) {
            if (j.midRead) Read(*j.b, j.mid);
            if (j.interfereOn && g_haveRef && !D::DrawOne(D::Surface(*j.interfereOn), g_pen.Get(), g_ref))
                return Fail("the interfering canvas did not draw");
        }
        if (++j.k >= kStrokeTicks) j.s = Job::S::Close;
        return 0;
    }
    case Job::S::Close:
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
    if (!D::WatchLive()) D::Fact("wb.makeTris_seen", "UNMEASURABLE (the gate's name watch on makeTris is not live)");
    else if (!segs.empty()) D::Fact("wb.makeTris_seen", "%zu calls", segs.size());
    else if (drew) D::Fact("wb.makeTris_seen", "0 (the watch cannot see it: the stroke inked the board)");
    else D::Fact("wb.makeTris_seen", "0 (the stroke inked nothing, so nothing is proven)");
    D::Fact("wb.stroke_inked", "%s", inked == "equal" ? "no (the render target did not change)" : inked.c_str());
    ReportCarries(segs);
    int32_t rx = 0, ry = 0;
    if (WB::ResolutionOf(D::Surface(a), rx, ry)) D::Fact("wb.resolution", "%dx%d", rx, ry);
    else D::Fact("wb.resolution", "UNMEASURABLE (the member did not read)");
    if (!segs.empty()) {
        g_ref = segs[0];
        g_haveRef = true;
    }
    // The echo: our own reflected call of makeTris on board B, and whether the watch fired for it.
    ue_wrap::field_io::TArrayView tris{};
    const uint64_t before = D::OursCount();
    if (!D::WatchLive()) D::Fact("wb.echo_refires", "UNMEASURABLE (the gate's name watch on makeTris is not live)");
    else if (!WB::MakeTris(D::Surface(g_b[1]), 2.f, tris)) D::Fact("wb.echo_refires", "UNMEASURABLE (the reflected call did not run)");
    else D::Fact("wb.echo_refires", "%s", D::OursCount() > before ? "yes" : "no");
    WB::FreeTris(tris);
}

void Leg2() {
    const std::vector<D::Seg> segs = D::SegsOf(D::Surface(g_b[0]), false);
    D::FoldFrame();
    D::Fact("wb.segments_per_tick_max", "%d", D::MaxPerFrame());
    struct Arm { const char* fact; int board; D::Mode mode; } arms[] = {
        {"wb.replay_f32_exact", 1, D::Mode::F32},
        {"wb.replay_points_only", 2, D::Mode::Points},
        {"wb.replay_u16", 3, D::Mode::U16},
    };
    double ms = -1.0;
    for (const Arm& arm : arms) {
        if (segs.empty()) {
            D::Fact(arm.fact, "UNMEASURABLE (no game call was recorded on board A)");
            continue;
        }
        double per = 0.0;
        Board& b = g_b[arm.board];
        if (!D::Replay(D::Surface(b), g_pen.Get(), segs, arm.mode, per)) {
            D::Fact(arm.fact, "UNMEASURABLE (the replay's engine calls did not all run)");
            continue;
        }
        if (arm.mode == D::Mode::F32) ms = per;
        Read(b, b.post);
        D::Fact(arm.fact, "%s", Cmp(g_b[0].post, b.post).c_str());
    }
    if (ms >= 0.0) D::Fact("wb.draw_ms_per_segment", "%.3f ms", ms);
    else D::Fact("wb.draw_ms_per_segment", "UNMEASURABLE (no replay ran)");
}

void Leg3Report() {
    Board &e = g_b[0], &e1 = g_b[2], &e2 = g_b[3];
    if (!g_haveRef) {
        D::Fact("wb.nested_canvas", "UNMEASURABLE (no segment was recorded to draw inside the stroke)");
        return;
    }
    D::Fact("wb.nested_canvas", "%s", Cmp(e.post, e1.post).c_str());
    D::Fact("wb.nested_canvas_control", "%s", Cmp(e1.post, e2.post).c_str());
}

void Leg4Report() {
    Board& g = g_b[0];
    const WB::Image& mid = g_job.mid;
    if (g.pre.bytes.empty() || g.post.bytes.empty() || mid.bytes.empty()) {
        D::Fact("wb.rt_midstroke", "UNMEASURABLE (no render-target readback resolves)");
        return;
    }
    const int64_t dPre = WB::Diff(g.pre, g.post);
    if (dPre <= 0) {
        D::Fact("wb.rt_midstroke", "UNMEASURABLE (the stroke inked nothing)");
        return;
    }
    const int64_t toPre = WB::Diff(mid, g.pre), toPost = WB::Diff(mid, g.post);
    D::Fact("wb.rt_midstroke", "%s", toPost == 0 ? "holds_stroke" : toPre == 0 ? "blank" : "partial");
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
        if (AllReady(4) && g_pen.Get()) Go(St::Watch);
        else Late("a board's render target");
        return;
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
        Read(g_b[0], g_b[0].pre);
        StartJob(g_b[0], nullptr, false);
        Go(St::L1Stroke);
        return;
    case St::L1Stroke: {
        const int r = StepJob();
        if (r > 0) Go(St::L1Read);
        return;
    }
    case St::L1Read:
        Read(g_b[0], g_b[0].post);
        Go(St::L1Report);
        return;
    case St::L1Report:
        Leg1Report();
        Leg2();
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
        for (int i : {0, 2, 3}) Read(g_b[i], g_b[i].pre);
        g_j = 0;
        StartJob(g_b[0], &g_b[1], false);
        Go(St::L3Stroke);
        return;
    case St::L3Stroke:
        if (StepJob() > 0) Go(St::L3Read);
        return;
    case St::L3Read: {
        const int idx = g_j == 0 ? 0 : g_j == 1 ? 2 : 3;
        Read(g_b[idx], g_b[idx].post);
        if (++g_j < 3) {
            StartJob(g_b[g_j == 1 ? 2 : 3], nullptr, false);
            Go(St::L3Stroke);
        } else Go(St::L3Report);
        return;
    }
    case St::L3Report:
        Leg3Report();
        Go(St::L4Destroy);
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
        Read(g_b[0], g_b[0].pre);
        StartJob(g_b[0], nullptr, true);
        Go(St::L4Stroke);
        return;
    case St::L4Stroke:
        if (StepJob() > 0) {
            Read(g_b[0], g_b[0].post);
            Go(St::L4Report);
        }
        return;
    case St::L4Report:
        Leg4Report();
        Finish();
        return;
    case St::Done:
        return;
    }
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (g_off || !On()) return;
    if (session && session->running() && session->role() == coop::net::Role::Client) {
        D::Note("host only: this peer is a client, so it measures nothing");
        g_off = true;
        return;
    }
    D::FoldFrame();
    Step();
}

}  // namespace coop::dev::content_measure
