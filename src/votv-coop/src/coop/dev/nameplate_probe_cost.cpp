// coop/dev/nameplate_probe_cost.cpp -- the nameplate probe's cost arm (see coop/dev/nameplate_probe.h): what N native plates
// cost a host in frame time, screen-space against world-space, against none.
//
// The steps run from the session's pump, where a spawn is safe; only the per-frame placement of the screen-space plates rides
// daynightCycle_C::ReceiveTick, once per frame. The frame time is the gap between presented frames (frame_gaps), which only a
// frame rate with no cap shows, so what holds the frame (coop/dev/frame_uncap) is lifted for the run and given back,
// re-read at the end of every phase (a holder the game set again is lifted and the phase redone once); a `none` phase that
// still reads one 60 Hz frame ends the run INVALID, since a capped frame hides what plates cost. The run starts once the
// host has seen its client's join finish and a while has passed, as the ragdoll cost arm does.

#include "nameplate_probe_detail.h"

#include "coop/dev/frame_gaps.h"
#include "coop/dev/frame_uncap.h"
#include "coop/dev/game_window.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/puppet_drive.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_snapshot.h"
#include "coop/save/join_window_baseline.h"
#include "harness/screenshot.h"

#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/widget_values.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/facts/function_row.h"

#include <windows.h>
#include <psapi.h>   // PROCESS_MEMORY_COUNTERS_EX + K32GetProcessMemoryInfo (a kernel32 export; no psapi.lib link)

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>

namespace coop::dev::nameplate_probe::detail {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace GT = ue_wrap::game_thread;
namespace OI = ue_wrap::object_index;
namespace FG = coop::dev::frame_gaps;
namespace FU = coop::dev::frame_uncap;
using ue_wrap::FVector;

// The per-frame source of the screen plates' placement: the day cycle actor ticks once per frame while the world runs.
UE_FACT_FN(kRowFrameTick, "nameplate_probe", L"daynightCycle_C", L"ReceiveTick", Declared);

constexpr int kMaxPlates = 8;
constexpr uint64_t kWarmFrames = 300;      // after the uncap: the world has just loaded and the cap lifts at the next frame
constexpr uint64_t kSettleFrames = 60;     // a phase's own settle, after its plates are built
constexpr uint64_t kWindowFrames = 600;    // the frames one phase is read over
constexpr uint64_t kProbeFrames = 30;      // the frames a world plate is given to draw its render target
constexpr double kCappedMs = 1000.0 / 60.0;   // one 60 Hz frame
constexpr double kCappedBandMs = 1.0;      // a `none` mean this near it is a held frame
constexpr uint64_t kJoinSettleMs = 10000;   // after the client's join finished, before the uncap: its replay and spawns are over
constexpr uint64_t kProgressMs = 15000;     // the longest the arm waits without a line
constexpr uint64_t kJoinBoundMs = 300000;  // the join may take this long to finish; past it the run is INVALID
constexpr uint64_t kMinFrames = 30;       // fewer presented frames than this and a window is not a measure
constexpr int kStepBoundPolls = 12000;     // frame-tail ticks a step may take: a bound that only says INVALID

struct Phase {
    const char* name;
    bool world;
    int n;
    bool shot;   // a screenshot is taken at the end of its window, with the plates up
};
constexpr Phase kPhases[] = {
    {"none", false, 0, false},       {"screen-1", false, 1, false}, {"screen-4", false, 4, false},
    {"screen-8", false, 8, true},    {"world-1", true, 1, false},   {"world-4", true, 4, false},
    {"world-8", true, 8, true},      {"none-end", false, 0, false},
};
constexpr int kPhaseCount = static_cast<int>(sizeof(kPhases) / sizeof(kPhases[0]));

enum class Step { Wait, Warm, Ladder, Settle, Measure, Done };

struct Result {
    double mean = 0.0, p95 = 0.0;
    size_t frames = 0;
};
struct Rss {
    double workingSet = -1.0, priv = -1.0;   // MB
};

Step g_step = Step::Wait;
int g_phase = 0;
int g_polls = 0;
uint64_t g_serial0 = 0;       // the frame serial a step counts from
uint64_t g_window0 = 0;       // the first frame of the window being read
// The ladder of draw conditions: how many of its steps the first world plate needed to draw (-1 until it has), and the rung
// it is on.
int g_extras = -1, g_rung = 0;
uint64_t g_waitSince = 0, g_joinedSince = 0;   // wall clock (ms): the first wait tick; the first tick the client's join read finished
uint64_t g_lastProgress = 0;                   // wall clock (ms) of the last waiting line
bool g_redone = false;                        // this phase has been run again once, after a frame holder came back
bool g_observing = false;
Rss g_rss0;
Result g_result[kPhaseCount];
double g_rssWs[kPhaseCount] = {}, g_rssPriv[kPhaseCount] = {};

FVector g_points[kMaxPlates];
float g_anchorYaw = 0.f;
ue_wrap::CachedObjRef g_pc;
ue_wrap::CachedObjRef g_screen[kMaxPlates];
WorldPlate g_world[kMaxPlates];
ue_wrap::facts::Resolved g_tickFn;
// The screen plates' per-frame placement: how many are up, and how often a point was behind the camera.
int g_screenUp = 0;
uint64_t g_behind = 0, g_placed = 0;

Rss ReadRss() {
    Rss r;
    PROCESS_MEMORY_COUNTERS_EX pmc{};
    pmc.cb = sizeof(pmc);
    if (::K32GetProcessMemoryInfo(::GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof(pmc))) {
        r.workingSet = static_cast<double>(pmc.WorkingSetSize) / 1048576.0;
        r.priv = static_cast<double>(pmc.PrivateUsage) / 1048576.0;
    }
    return r;
}

// ---- the per-frame placement ----------------------------------------------------------------------------------------------

void OnFrame(void* /*self*/, void* /*function*/, void* /*params*/) {
    if (g_screenUp == 0) return;
    void* const pc = g_pc.Get();
    if (!pc) return;
    for (int i = 0; i < g_screenUp; ++i) {
        void* const root = g_screen[i].Get();
        ue_wrap::FVector2D at{};
        if (!root) continue;
        if (!E::ProjectWorldToScreen(pc, g_points[i], at, false)) { ++g_behind; continue; }
        ue_wrap::umg::SetPositionInViewport(root, at.X, at.Y);
        ++g_placed;
    }
}

// ---- building and tearing down a phase --------------------------------------------------------------------------------------

void TearDownPlates() {
    g_screenUp = 0;
    for (int i = 0; i < kMaxPlates; ++i) {
        if (void* const root = g_screen[i].Get()) E::RemoveWidgetFromViewport(root);
        g_screen[i].Reset();
        DestroyWorldPlate(g_world[i]);
    }
}

// Everything the probe changed, put back. Idempotent.
bool Release() {
    TearDownPlates();
    if (g_observing) {
        if (g_tickFn) GT::UnregisterObservers(g_tickFn.Fn(), &OnFrame);
        g_observing = false;
    }
    FG::Stop();
    return FU::GiveBack();
}

void Abort(const char* why) {
    g_step = Step::Done;
    const bool restored = Release();
    Invalid("%s%s", why, restored ? "" : " (the frame settings were not given back)");
}

bool BuildPhase(const Phase& ph) {
    void* const outer = E::GetWorldContext();
    for (int i = 0; i < ph.n; ++i) {
        if (!ph.world) {
            PlateParts parts;
            if (!BuildPlate(outer, 18, 120.f, 8.f, parts) || !ShowOnViewport(parts.root)) {
                Fact("phase %s: screen plate %d did not build or attach", ph.name, i);
                return false;
            }
            g_screen[i].Set(parts.root);
        } else if (!BuildWorldPlate(g_points[i], g_anchorYaw, g_extras, g_world[i])) {
            Fact("phase %s: world plate %d did not build", ph.name, i);
            return false;
        }
    }
    g_screenUp = ph.world ? 0 : ph.n;
    g_behind = g_placed = 0;
    return true;
}

// ---- reading a window ---------------------------------------------------------------------------------------------------------

bool Collect(uint64_t from, uint64_t frames, Result& out) {
    std::vector<float> g;
    if (!FG::Read(from, from + frames, g) || g.size() < kMinFrames) {
        Abort("a window held fewer presented frames than it needs (the frame clock did not run)");
        return false;
    }
    double sum = 0.0;
    for (const float v : g) sum += static_cast<double>(v);
    out.frames = g.size();
    out.mean = sum / static_cast<double>(g.size());
    const size_t k = static_cast<size_t>(0.95 * static_cast<double>(g.size() - 1) + 0.5);
    std::nth_element(g.begin(), g.begin() + static_cast<std::ptrdiff_t>(k), g.end());
    out.p95 = static_cast<double>(g[static_cast<size_t>(k)]);
    return true;
}

// How many of the world plates' components have a render target now.
int WorldDrawn(int n) {
    int drawn = 0;
    for (int i = 0; i < n; ++i) {
        const RenderState s = ReadRender(g_world[i].comp.Get());
        if (s.readable && s.target) ++drawn;
    }
    return drawn;
}

// One world plate's state as a log line, the same fields in every line so a plate that stayed dark names the one that is wrong.
void LogRender(const char* what, int plate, const RenderState& s) {
    char state[200];
    FormatRender(s, state, sizeof(state));
    Fact("%s plate %d: %s", what, plate, state);
}

// The world plates of `ph`, each logged; the first without a render target is named in `why` and false is returned.
bool CheckWorldDrawn(const Phase& ph, char* why, size_t size) {
    bool all = true;
    for (int i = 0; i < ph.n; ++i) {
        const RenderState s = ReadRender(g_world[i].comp.Get());
        LogRender(ph.name, i, s);
        if (all && !(s.readable && s.target)) {
            char state[200];
            FormatRender(s, state, sizeof(state));
            std::snprintf(why, size, "world plate %d of %s never drew after the settle (%s)", i, ph.name, state);
            all = false;
        }
    }
    return all;
}

void Finish() {
    const bool restored = Release();
    g_step = Step::Done;
    char sum[300];
    int n = std::snprintf(sum, sizeof(sum), "ran, mean/p95 ms per %llu frames:", static_cast<unsigned long long>(kWindowFrames));
    for (int i = 0; i < kPhaseCount && n > 0 && n < static_cast<int>(sizeof(sum)); ++i)
        n += std::snprintf(sum + n, sizeof(sum) - static_cast<size_t>(n), " %s %.2f/%.2f", kPhases[i].name, g_result[i].mean,
                           g_result[i].p95);
    if (restored) Pass("%s", sum);
    else Invalid("%s; the frame settings were not given back", sum);
}

// ---- the steps -----------------------------------------------------------------------------------------------------------------

void EnterPhase();

void NextStep(Step s) {
    g_step = s;
    g_polls = 0;
}

// The settle is over: world plates must have drawn by now, or the window would time plates that are not there.
void StartPhaseWindow() {
    const Phase& ph = kPhases[g_phase];
    if (ph.world) {
        char why[300];
        if (!CheckWorldDrawn(ph, why, sizeof(why))) { Abort(why); return; }
    }
    g_window0 = FG::Serial();
    NextStep(Step::Measure);
}

// A `none` mean at one 60 Hz frame says a limiter is still on: nothing measured under it can show what a plate costs.
bool FrameIsHeld(const Result& none) {
    const double fps = none.mean > 0.0 ? 1000.0 / none.mean : 0.0;
    Fact("none: %.2f ms per frame, %.1f fps achieved with the cap lifted", none.mean, fps);
    return std::fabs(none.mean - kCappedMs) < kCappedBandMs;
}

void EndPhase() {
    const Phase& ph = kPhases[g_phase];
    Result& r = g_result[g_phase];
    if (!Collect(g_window0, kWindowFrames, r)) return;
    const HWND game = coop::dev::game_window::GameWindow();
    Fact("%s: the game window %s the foreground window", ph.name, game && ::GetForegroundWindow() == game ? "is" : "is NOT");
    char back[160];
    if (FU::Relift(ph.name, back, sizeof(back))) {
        if (g_redone) {
            Fact("%s: %s came back again after the phase was run again; this reading stands", ph.name, back);
        } else {
            Fact("%s: %s came back during the phase (set again by the game); lifted again, the phase runs once more", ph.name, back);
            g_redone = true;
            TearDownPlates();
            EnterPhase();
            return;
        }
    }
    g_redone = false;
    if (g_phase == 0 && FrameIsHeld(r)) {
        char why[300];
        std::snprintf(why, sizeof(why),
                      "the frame stayed at %.2f ms (60 fps) with the frame cap lifted, so a plate's cost cannot show; what still holds it is "
                      "outside the console variables, the engine's smoothing and the game settings' limit read at the start",
                      r.mean);
        Abort(why);
        return;
    }
    const Rss now = ReadRss();
    g_rssWs[g_phase] = (now.workingSet >= 0 && g_rss0.workingSet >= 0) ? now.workingSet - g_rss0.workingSet : 0.0;
    g_rssPriv[g_phase] = (now.priv >= 0 && g_rss0.priv >= 0) ? now.priv - g_rss0.priv : 0.0;
    char extra[96] = "";
    if (!ph.world && ph.n > 0)
        std::snprintf(extra, sizeof(extra), " placed=%llu behind=%llu", static_cast<unsigned long long>(g_placed),
                      static_cast<unsigned long long>(g_behind));
    if (ph.world) std::snprintf(extra, sizeof(extra), " drew=%d/%d", WorldDrawn(ph.n), ph.n);
    Fact("cost %-8s frames=%zu mean=%.3f p95=%.3f ms  rss working set %+.1f MB private %+.1f MB%s", ph.name, r.frames, r.mean, r.p95,
         g_rssWs[g_phase], g_rssPriv[g_phase], extra);
    if (ph.shot) {
        wchar_t file[64];
        std::swprintf(file, 64, L"nameplate_probe_%hs.png", ph.name);
        const bool ok = harness::screenshot::CaptureNamed(file);
        UE_LOGW("rig: SHOT-READY nameplate_probe %s -> coop-screenshots/nameplate_probe_%s.png saved=%d", ph.name, ph.name, ok ? 1 : 0);
    }
    TearDownPlates();
    if (++g_phase >= kPhaseCount) { Finish(); return; }
    EnterPhase();
}

// One world plate on the recipe plus `g_rung` steps of the ladder, given kProbeFrames to draw its render target. The first rung
// that draws is the one every world phase is built with; none drawing ends the run, naming the plate's fields.
void StartRung() {
    if (!BuildWorldPlate(g_points[0], g_anchorYaw, g_rung, g_world[0])) { Abort("the probe world plate did not build"); return; }
    g_serial0 = FG::Serial();
    NextStep(Step::Ladder);
}

void LadderTick() {
    if (FG::Serial() < g_serial0 + kProbeFrames) return;
    const RenderState s = ReadRender(g_world[0].comp.Get());
    char what[48];
    std::snprintf(what, sizeof(what), "ladder rung %d (the recipe plus %d extra step%s)", g_rung, g_rung, g_rung == 1 ? "" : "s");
    LogRender(what, 0, s);
    const bool drew = s.readable && s.target;
    DestroyWorldPlate(g_world[0]);
    if (drew) {
        g_extras = g_rung;
        Fact("the world plate draws on the recipe plus %d extra step%s", g_extras, g_extras == 1 ? "" : "s");
        EnterPhase();
        return;
    }
    if (++g_rung > kExtraSteps) {
        char state[200], why[300];
        FormatRender(s, state, sizeof(state));
        std::snprintf(why, sizeof(why), "the world plate never drew its render target, even with all %d extra steps (%s)", kExtraSteps, state);
        Abort(why);
        return;
    }
    StartRung();
}

void EnterPhase() {
    const Phase& ph = kPhases[g_phase];
    g_rss0 = ReadRss();
    if (ph.world && g_extras < 0) { g_rung = 0; StartRung(); return; }
    if (!BuildPhase(ph)) { Abort("a plate did not build"); return; }
    g_serial0 = FG::Serial();
    NextStep(Step::Settle);
}

// The points the plates stand at, 3 to 10 m in front of the camera, alternating either side of its line.
void PlacePoints(const FVector& cam, float yawDeg) {
    const float rad = yawDeg * 0.01745329252f;
    const float fx = std::cos(rad), fy = std::sin(rad);
    for (int k = 0; k < kMaxPlates; ++k) {
        const float dist = 300.f + 100.f * static_cast<float>(k);
        const float side = ((k % 2 == 0) ? 1.f : -1.f) * (40.f + 25.f * static_cast<float>(k / 2));
        g_points[k] = FVector{cam.X + fx * dist - fy * side, cam.Y + fy * dist + fx * side, cam.Z};
    }
    g_anchorYaw = yawDeg + 180.f;   // the anchors face the camera
}

bool WorldReady() {
    return coop::players::Registry::Get().Local() && ue_wrap::world_identity::CurrentWorldKind() == ue_wrap::world_identity::WorldKind::Gameplay &&
           OI::Backlog() == 0;
}

// The host has seen its client (slot 1) finish joining: world-ready, the snapshot bracket closed, the late window shut, and
// its puppet standing with a pose (the ragdoll cost arm's readiness).
bool ClientJoined(const coop::net::Session& s) {
    if (!s.IsSlotWorldReady(1) || !coop::prop_snapshot::IsBracketClosed(1) || coop::join_window_baseline::IsLateWindowOpen(1)) return false;
    const coop::RemotePlayer& puppet = coop::puppet_drive::Puppet(1);
    return puppet.valid() && puppet.HasPose();
}

void Prepare() {
    void* const local = coop::players::Registry::Get().Local();
    void* const pc = local ? E::GetController(local) : nullptr;
    if (!pc) { Abort("the local player has no controller to project through"); return; }
    g_pc.Set(pc);
    PlacePoints(E::GetCameraLocation(), E::GetCameraRotation().Yaw);

    g_tickFn = ue_wrap::facts::Resolve(kRowFrameTick);
    if (!g_tickFn || !GT::RegisterPostObserver(g_tickFn, &OnFrame)) { Abort("daynightCycle_C::ReceiveTick was not taken as the frame tick"); return; }
    g_observing = true;

    if (!FU::Uncap()) { Abort("the frame cap was not lifted (a value was unread or the console refused)"); return; }
    FG::Start();
    g_serial0 = FG::Serial();
    Fact("armed: the frame cap is lifted and the frame clock runs; the plates stand 3 to 10 m ahead of the camera");
    NextStep(Step::Warm);
}

// What a step needs to still be true: the controller and the world the plates were built for.
bool StillHere() {
    if (g_step == Step::Wait || g_step == Step::Done) return true;
    return g_pc.Get() != nullptr && coop::players::Registry::Get().Local() != nullptr;
}

// A line every kProgressMs while the arm waits, so a silent wait reads as a wait: what it waits for and how long the arm has run.
void Progress(uint64_t now, const char* what) {
    if (g_lastProgress == 0) g_lastProgress = now;
    if (now - g_lastProgress < kProgressMs) return;
    g_lastProgress = now;
    Fact("waiting: %s (%llu s)", what, static_cast<unsigned long long>((now - g_waitSince) / 1000));
}

}  // namespace

void CostTick(coop::net::Session& session) {
    if (g_step == Step::Done) return;
    if (g_step == Step::Wait) {
        const uint64_t now = ::GetTickCount64();
        if (g_waitSince == 0) g_waitSince = now;
        if (now - g_waitSince > kJoinBoundMs && g_joinedSince == 0) {
            Abort(session.running() ? "the host never saw its client's join finish" : "the session never started, so its role is unknown");
            return;
        }
        const char* what = "the session to run";
        // The session's own role, known once it runs; the roster's flag follows a refresh and is false before the host has started.
        if (session.running()) {
            if (session.role() != coop::net::Role::Host) { Abort("the cost arm measures the host, and this peer is a client"); return; }
            what = "the world to be ready";
            if (WorldReady()) {
                what = "the client's join to finish";
                if (!ClientJoined(session)) {
                    g_joinedSince = 0;
                } else {
                    if (g_joinedSince == 0) {
                        g_joinedSince = now;
                        Fact("the client's join finished; the run starts in %llu s", static_cast<unsigned long long>(kJoinSettleMs / 1000));
                    }
                    if (now - g_joinedSince >= kJoinSettleMs) { Prepare(); return; }
                    what = "the settle after the client's join";
                }
            }
        }
        Progress(now, what);
        return;
    }
    if (!StillHere()) { Abort("the controller or the local player is gone (the world changed under the probe)"); return; }
    if (++g_polls > kStepBoundPolls) { Abort("a step did not complete (the frame clock stopped)"); return; }
    switch (g_step) {
        case Step::Warm:
            if (FG::Serial() >= g_serial0 + kWarmFrames) { EnterPhase(); return; }
            Progress(::GetTickCount64(), "the warm-up frames");
            return;
        case Step::Ladder:
            LadderTick();
            if (g_step == Step::Ladder) Progress(::GetTickCount64(), "the world plate's render target");
            return;
        case Step::Settle:
            if (FG::Serial() >= g_serial0 + kSettleFrames) { StartPhaseWindow(); return; }
            Progress(::GetTickCount64(), "a phase's settle frames");
            return;
        case Step::Measure:
            if (FG::Serial() >= g_window0 + kWindowFrames) { EndPhase(); return; }
            Progress(::GetTickCount64(), "a phase's window frames");
            return;
        case Step::Wait:
        case Step::Done:
            return;
    }
}

}  // namespace coop::dev::nameplate_probe::detail
