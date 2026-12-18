// coop/dev/nameplate_probe_cost.cpp -- the nameplate probe's cost arm (see coop/dev/nameplate_probe.h): what N native plates
// cost a host in frame time, screen-space against world-space, against none.
//
// The steps run from the frame tail, where a spawn is safe; only the per-frame placement of the screen-space plates rides
// daynightCycle_C::ReceiveTick, once per frame. The frame time is the gap between presented frames (frame_gaps), which only a
// frame rate with no cap shows, so t.MaxFPS and r.VSync are set to 0 for the run and given back.

#include "nameplate_probe_detail.h"

#include "coop/dev/frame_gaps.h"
#include "coop/player/players_registry.h"
#include "harness/screenshot.h"

#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_cvar.h"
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
using ue_wrap::FVector;

// The per-frame source of the screen plates' placement: the day cycle actor ticks once per frame while the world runs.
UE_FACT_FN(kRowFrameTick, "nameplate_probe", L"daynightCycle_C", L"ReceiveTick", Declared);

constexpr int kMaxPlates = 8;
constexpr uint64_t kWarmFrames = 300;      // after the uncap: the world has just loaded and the cap lifts at the next frame
constexpr uint64_t kSettleFrames = 60;     // a phase's own settle, after its plates are built
constexpr uint64_t kWindowFrames = 600;    // the frames one phase is read over
constexpr uint64_t kPlainFrames = 30;      // the frames a plain component is given to draw
constexpr uint64_t kMinFrames = 30;        // fewer presented frames than this and a window is not a measure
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

enum class Step { Wait, Warm, PlainWait1, PlainWait2, Settle, Measure, Done };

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
bool g_plainDone = false;
bool g_observing = false, g_uncapped = false, g_cvarsRead = false;
float g_origFps = 0.f, g_origVsync = 0.f;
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
        PlaceOnViewport(root, at.X, at.Y);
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

// The console variables as they were; true when both were given back.
bool GiveBackCvars() {
    if (!g_uncapped) return true;
    g_uncapped = false;
    if (!g_cvarsRead) {
        Fact("the console variables were not read before the uncap: t.MaxFPS and r.VSync stay as the uncap left them");
        return false;
    }
    wchar_t cmd[64];
    std::swprintf(cmd, 64, L"t.MaxFPS %g", static_cast<double>(g_origFps));
    const bool fps = E::ExecuteConsoleCommand(cmd);
    std::swprintf(cmd, 64, L"r.VSync %d", static_cast<int>(std::lround(g_origVsync)));
    return E::ExecuteConsoleCommand(cmd) && fps;
}

// Everything the probe changed, put back. Idempotent.
bool Release() {
    TearDownPlates();
    if (g_observing) {
        if (g_tickFn) GT::UnregisterObservers(g_tickFn.Fn(), &OnFrame);
        g_observing = false;
    }
    FG::Stop();
    return GiveBackCvars();
}

void Abort(const char* why) {
    g_step = Step::Done;
    const bool restored = Release();
    Invalid("%s%s", why, restored ? "" : " (the console variables were not given back)");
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
        } else if (!BuildWorldPlate(g_points[i], g_anchorYaw, false, g_world[i])) {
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

void LogRender(const char* when, const RenderState& s) {
    Fact("world-1 %s: RenderTarget=%s MaterialInstance=%s BlendMode=%d%s", when, !s.readable ? "unreadable" : s.target ? "set" : "NULL",
         !s.readable ? "unreadable" : s.material ? "set" : "NULL", s.blend, s.readable ? "" : " (the RenderTarget property was not found)");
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
    else Pass("%s; the console variables were not given back", sum);
}

// ---- the steps -----------------------------------------------------------------------------------------------------------------

void EnterPhase();

void NextStep(Step s) {
    g_step = s;
    g_polls = 0;
}

void StartPhaseWindow() {
    g_window0 = FG::Serial();
    NextStep(Step::Measure);
}

void EndPhase() {
    const Phase& ph = kPhases[g_phase];
    Result& r = g_result[g_phase];
    if (!Collect(g_window0, kWindowFrames, r)) return;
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

// A plain world plate, before the recipe: whether it drew its render target as a runtime caller gets it, and after the
// draw workarounds the recipe applies once the component is registered.
void StartPlain() {
    if (!BuildWorldPlate(g_points[0], g_anchorYaw, true, g_world[0])) { Abort("the plain world plate did not build"); return; }
    g_serial0 = FG::Serial();
    NextStep(Step::PlainWait1);
}

void EnterPhase() {
    const Phase& ph = kPhases[g_phase];
    g_rss0 = ReadRss();
    if (ph.world && ph.n == 1 && !g_plainDone) { StartPlain(); return; }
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

void Prepare() {
    void* const local = coop::players::Registry::Get().Local();
    void* const pc = local ? E::GetController(local) : nullptr;
    if (!pc) { Abort("the local player has no controller to project through"); return; }
    g_pc.Set(pc);
    PlacePoints(E::GetCameraLocation(), E::GetCameraRotation().Yaw);

    g_tickFn = ue_wrap::facts::Resolve(kRowFrameTick);
    if (!g_tickFn || !GT::RegisterPostObserver(g_tickFn, &OnFrame)) { Abort("daynightCycle_C::ReceiveTick was not taken as the frame tick"); return; }
    g_observing = true;

    g_cvarsRead = E::ReadConsoleVariableFloat(L"t.MaxFPS", g_origFps) && E::ReadConsoleVariableFloat(L"r.VSync", g_origVsync);
    g_uncapped = true;   // before the calls: the release gives back whatever was tried
    if (!E::ExecuteConsoleCommand(L"r.VSync 0") || !E::ExecuteConsoleCommand(L"t.MaxFPS 0")) { Abort("the console did not take the uncap"); return; }
    FG::Start();
    g_serial0 = FG::Serial();
    Fact("armed: uncapped (t.MaxFPS was %s%.0f, r.VSync %s%.0f), the frame clock runs; the plates stand 3 to 10 m ahead of the camera",
         g_cvarsRead ? "" : "unread ", static_cast<double>(g_origFps), g_cvarsRead ? "" : "unread ", static_cast<double>(g_origVsync));
    NextStep(Step::Warm);
}

// What a step needs to still be true: the controller and the world the plates were built for.
bool StillHere() {
    if (g_step == Step::Wait || g_step == Step::Done) return true;
    return g_pc.Get() != nullptr && coop::players::Registry::Get().Local() != nullptr;
}

}  // namespace

void CostTick() {
    if (g_step == Step::Done) return;
    if (g_step == Step::Wait) {
        if (WorldReady()) Prepare();
        return;
    }
    if (!StillHere()) { Abort("the controller or the local player is gone (the world changed under the probe)"); return; }
    if (++g_polls > kStepBoundPolls) { Abort("a step did not complete (the frame clock stopped)"); return; }
    switch (g_step) {
        case Step::Warm:
            if (FG::Serial() >= g_serial0 + kWarmFrames) EnterPhase();
            return;
        case Step::PlainWait1:
            if (FG::Serial() < g_serial0 + kPlainFrames) return;
            LogRender("plain component after 30 frames, no workaround", ReadRender(g_world[0].comp.Get()));
            ApplyDrawWorkarounds(g_world[0].comp.Get());
            g_serial0 = FG::Serial();
            NextStep(Step::PlainWait2);
            return;
        case Step::PlainWait2:
            if (FG::Serial() < g_serial0 + kPlainFrames) return;
            LogRender("same component 30 frames after tick, render update, redraw and manual redraw off", ReadRender(g_world[0].comp.Get()));
            DestroyWorldPlate(g_world[0]);
            g_plainDone = true;
            EnterPhase();
            return;
        case Step::Settle:
            if (FG::Serial() >= g_serial0 + kSettleFrames) StartPhaseWindow();
            return;
        case Step::Measure:
            if (FG::Serial() >= g_window0 + kWindowFrames) EndPhase();
            return;
        case Step::Wait:
        case Step::Done:
            return;
    }
}

}  // namespace coop::dev::nameplate_probe::detail
