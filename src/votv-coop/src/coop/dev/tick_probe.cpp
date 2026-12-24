// coop/dev/tick_probe.cpp -- see coop/dev/tick_probe.h.
//
// Both functions of the detour run inside the engine's frame with no script on the stack, so a UFunction called from
// them would be an outermost dispatch and would run the drain there, moving what is measured. They only read memory;
// the console commands go through a posted task and the window calls are asynchronous. The plate measure does call
// the engine, from before the tick, and holds the drain while it does (coop/dev/tick_probe_plate).

#include "coop/dev/tick_probe.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/game_window.h"
#include "coop/dev/presented_frame.h"
#include "coop/dev/tick_probe_plate.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_ready.h"
#include "coop/session/rig_verdict.h"
#include "coop/session/session_ended.h"

#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/late_class.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/world_tick.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_cvar.h"
#include "ue_wrap/engine/spawn_gate.h"
#include "ue_wrap/engine/world_identity.h"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <string>

namespace coop::dev::tick_probe {
namespace {

namespace E  = ue_wrap::engine;
namespace GT = ue_wrap::game_thread;
namespace LC = ue_wrap::late_class;
namespace PL = coop::dev::tick_probe_plate;
namespace R  = ue_wrap::reflection;
namespace WI = ue_wrap::world_identity;

constexpr const char* kTag = "tick-probe";
constexpr float kMovingCmPerS = 50.f;
constexpr int kVerdictLines = 60;
constexpr int kVerdictLinesWithTurn = 20;  // a plate gives a sample a frame: twenty seconds are over a thousand
constexpr int kBlindLines = 15;            // seconds beside another player's body with no plate in view: not measured
constexpr int kVerdictLinesWithMinimize = 75;
constexpr ULONGLONG kMinimizeAfterMs = 20000;
constexpr DWORD kMinimizedMs = 6000;
constexpr int kDispatchSlots = 16;
constexpr int kWorldSlots = 8;

enum Kind { kMenu, kGameplay, kOther, kKinds };
constexpr const char* kKindName[kKinds] = {"menu", "gameplay", "other"};

// The shown body of the first other player, from tick to tick.
struct Steps {
    uint32_t samples = 0, same = 0;
    float    maxCm = 0.f;
    double   sumCm = 0.0;
    void Add(const Steps& o) {
        samples += o.samples;
        same += o.same;
        sumCm += o.sumCm;
        if (o.maxCm > maxCm) maxCm = o.maxCm;
    }
    double MeanCm() const { return samples ? sumCm / samples : 0.0; }
};

struct Counts {
    uint64_t ticks = 0, drainsInside = 0, drainsBetween = 0, sessionTicks = 0, frames = 0, refused = 0;
    double   ms = 0.0, maxGapMs = 0.0;
};

struct Total {
    Counts     counts;
    Steps      moving;  // the seconds in which the body moved
    PL::Errors plates;  // gameplay only
};

struct Dispatch {
    void*    fn;
    uint32_t n;
};

// One second of ticks.
struct Window {
    uint32_t ticks[kKinds] = {};
    Counts   counts;
    Steps    body;
    PL::Errors plates;
    Dispatch dispatch[kDispatchSlots] = {};  // the functions that ran a drain between two ticks
    uint32_t unnamed = 0;                    // drains between two ticks with no function kept
    void*    worlds[kWorldSlots] = {};
    int      worldCount = 0;
    uint32_t sameFrame = 0;                  // ticks of another world with the delta of the tick before: one frame
    LONGLONG startQpc = 0;
};

std::atomic<bool> g_armed{false};
std::atomic<uint64_t> g_frames{0};
std::atomic<ULONGLONG> g_readyAtMs{0};  // the first world-ready milestone, said on any thread

// Read once at boot.
long g_fpsCap = 0;
bool g_minimize = false;
bool g_walk = false;
int g_blindLines = 0;
int g_turnDegrees = 0;  // a second; 0 = the plates are not measured

// Game thread only.
double g_qpcMs = 0.0;  // milliseconds per QPC tick
LONGLONG g_prevStartQpc = 0;
double g_gapMs = 0.0;
uint64_t g_drainAtBefore = 0, g_drainAtAfter = 0, g_between = 0, g_sessionAtAfter = 0, g_framesAtAfter = 0;
bool g_seeded = false;
void* g_prevWorld = nullptr;
float g_prevDelta = 0.f;
void* g_kindWorld = nullptr;  // the world g_kind was read for; dropped each second, so it is read again
Kind g_kind = kOther;
const void* g_body = nullptr;  // the puppet whose place was read at the tick before
ue_wrap::FVector g_bodyAt{};
Window g_win;
Total g_total[kKinds];
uint64_t g_saidTicks = 0;
bool g_played = false;  // a gameplay world has ticked, and no menu world since
void* g_playWorld = nullptr;  // the gameplay world as last ticked
int g_gameplayLines = 0;
int g_fastLines = 0;      // of g_gameplayLines, those that ran near the asked cap
uint64_t g_capCheckedAt = 0;
bool g_minimized = false;

LONGLONG Qpc() {
    LARGE_INTEGER t{};
    ::QueryPerformanceCounter(&t);
    return t.QuadPart;
}

// The menu is the level the game's own mode switch names "menu"; every other world that is not gameplay is "other".
Kind ReadKind(void* world) {
    if (WI::KindOfWorldOf(world) == WI::WorldKind::Gameplay) return kGameplay;
    return _wcsicmp(R::ToString(R::NameOf(world)).c_str(), L"menu") == 0 ? kMenu : kOther;
}

void NoteDispatch(void* fn, uint64_t drains) {
    for (Dispatch& d : g_win.dispatch) {
        if (d.fn && d.fn != fn) continue;
        d.fn = fn;
        ++d.n;
        g_win.unnamed += static_cast<uint32_t>(drains - 1);  // only the last drain's function is kept
        return;
    }
    g_win.unnamed += static_cast<uint32_t>(drains);
}

void BeforeTick(void* world, float) {
    const LONGLONG now = Qpc();
    g_gapMs = g_prevStartQpc ? (now - g_prevStartQpc) * g_qpcMs : 0.0;
    g_prevStartQpc = now;
    if (!g_win.startQpc) g_win.startQpc = now;
    const uint64_t drain = GT::DrainSerial();
    g_between = g_seeded ? drain - g_drainAtAfter : 0;
    if (g_between) NoteDispatch(GT::LastDrainDispatch(), g_between);
    g_drainAtBefore = drain;
    if (g_turnDegrees > 0 && world == g_playWorld) {
        const PL::Errors plates = PL::BeforeTick(g_turnDegrees);
        g_win.plates.Add(plates);
        g_total[kGameplay].plates.Add(plates);
    }
}

void SampleBody() {
    coop::players::Registry& registry = coop::players::Registry::Get();
    const uint8_t self = registry.LocalPeerId();
    for (int slot = 0; slot < coop::players::kMaxPeers; ++slot) {
        if (slot == self) continue;
        coop::RemotePlayer* const puppet = registry.Puppet(static_cast<uint8_t>(slot));
        ue_wrap::FVector at{};
        if (!puppet || !puppet->TryGetStreamedLocation(at)) continue;
        if (g_body == puppet) {
            const float dx = at.X - g_bodyAt.X, dy = at.Y - g_bodyAt.Y, dz = at.Z - g_bodyAt.Z;
            const float step = std::sqrt(dx * dx + dy * dy + dz * dz);
            Steps& s = g_win.body;
            ++s.samples;
            if (dx == 0.f && dy == 0.f && dz == 0.f) ++s.same;
            s.sumCm += step;
            if (step > s.maxCm) s.maxCm = step;
        }
        g_body = puppet;
        g_bodyAt = at;
        return;
    }
    g_body = nullptr;
}

DWORD WINAPI RestoreWindow(LPVOID window) {
    ::Sleep(kMinimizedMs);
    ::ShowWindowAsync(static_cast<HWND>(window), SW_SHOWNOACTIVATE);
    UE_LOGI("tick-probe: asked the window to restore, %lu ms after the minimize", kMinimizedMs);
    return 0;
}

// The minimize row: a thread restores, so the window comes back whether or not the world ticks while it is down.
void DriveMinimize() {
    const ULONGLONG ready = g_readyAtMs.load(std::memory_order_acquire);
    if (g_minimized || !ready || ::GetTickCount64() - ready < kMinimizeAfterMs) return;
    g_minimized = true;
    HWND const window = coop::dev::game_window::GameWindow();
    if (!window) {
        UE_LOGW("tick-probe: no game window, so it is not minimized");
        return;
    }
    HANDLE const thread = ::CreateThread(nullptr, 0, &RestoreWindow, window, CREATE_SUSPENDED, nullptr);
    if (!thread) {
        UE_LOGW("tick-probe: no thread to restore the window, so it is not minimized");
        return;
    }
    ::ShowWindowAsync(window, SW_SHOWMINNOACTIVE);
    UE_LOGI("tick-probe: asked the window to minimize without taking the focus");
    ::ResumeThread(thread);
    ::CloseHandle(thread);
}

// The game writes its own cap and vertical sync from its settings (lib_C), more than once: the values are read once a second
// from the world's readiness on, and asked for again when they are not the row's.
void DriveFpsCap() {
    const uint64_t now = ::GetTickCount64();
    if (!g_readyAtMs.load(std::memory_order_acquire) || now - g_capCheckedAt < 1000) return;
    g_capCheckedAt = now;
    GT::Post([cap = g_fpsCap] {
        float fps = -1.f, vsync = -1.f;
        if (E::ReadConsoleVariableFloat(L"t.MaxFPS", fps) && E::ReadConsoleVariableFloat(L"r.VSync", vsync) &&
            fps == static_cast<float>(cap) && vsync == 0.f)
            return;
        wchar_t command[32];
        std::swprintf(command, 32, L"t.MaxFPS %ld", cap);
        const bool ran = E::ExecuteConsoleCommand(L"r.VSync 0") && E::ExecuteConsoleCommand(command);
        UE_LOGI("tick-probe: fps row: found t.MaxFPS %.0f, r.VSync %.0f; asked for %ld and 0 (%s)", fps, vsync, cap,
                ran ? "taken" : "NOT taken");
    });
}

// The three commonest functions of the drains between two ticks, by name, into `out`.
void NameDispatches(char* out, size_t size) {
    size_t at = 0;
    out[0] = '\0';
    for (int rank = 0; rank < 3; ++rank) {
        Dispatch* best = nullptr;
        for (Dispatch& d : g_win.dispatch)
            if (d.fn && d.n && (!best || d.n > best->n)) best = &d;
        if (!best) return;
        std::wstring name = L"(gone)";
        if (R::IsLive(best->fn))
            name = R::ToString(R::NameOf(R::OuterOf(best->fn))) + L"." + R::ToString(R::NameOf(best->fn));
        const int n = std::snprintf(out + at, size - at, "%s%ls %u", rank ? ", " : "", name.c_str(), best->n);
        if (n < 0 || static_cast<size_t>(n) >= size - at) return;
        at += static_cast<size_t>(n);
        best->n = 0;
    }
}

unsigned long long Late(LC::Reader reader) { return static_cast<unsigned long long>(LC::Total(reader)); }

void SayVerdict() {
    const Total& t = g_total[kGameplay];
    uint64_t refused = 0, ticks = 0;  // of every kind of world: the menu's and a load's count
    for (const Total& each : g_total) {
        refused += each.counts.refused;
        ticks += each.counts.ticks;
    }
    if (g_fpsCap > 0 && g_fastLines * 2 < g_gameplayLines) {
        coop::rig_verdict::Say(kTag, coop::rig_verdict::Outcome::Invalid,
                               "only %d of %d s ran near the asked %ld fps, so nothing is said of that rate", g_fastLines,
                               g_gameplayLines, g_fpsCap);
        return;
    }
    coop::rig_verdict::Say(kTag, coop::rig_verdict::Outcome::Pass,
                           "%d s of gameplay: %.0f ticks/s, drains inside %llu between %llu, max gap %.0f ms; "
                           "body moving n=%u same=%u max %.1f mean %.1f cm; spawns refused at %llu of %llu ticks; "
                           "plates off their head n=%u mean %.2f max %.1f px, under 2 px %.1f%%",
                           g_gameplayLines, t.counts.ms > 0 ? t.counts.ticks * 1000.0 / t.counts.ms : 0.0,
                           static_cast<unsigned long long>(t.counts.drainsInside),
                           static_cast<unsigned long long>(t.counts.drainsBetween), t.counts.maxGapMs, t.moving.samples,
                           t.moving.same, t.moving.maxCm, t.moving.MeanCm(), static_cast<unsigned long long>(refused),
                           static_cast<unsigned long long>(ticks), t.plates.n, t.plates.MeanPx(), t.plates.maxPx,
                           t.plates.Under2Percent());
}

void SayLine(double elapsedMs) {
    Kind most = kMenu;
    for (int k = 1; k < kKinds; ++k)
        if (g_win.ticks[k] > g_win.ticks[most]) most = static_cast<Kind>(k);

    char dispatches[384];
    NameDispatches(dispatches, sizeof dispatches);

    // The body moves when its path over the second is longer than the walking floor.
    char body[128];
    const Steps& s = g_win.body;
    const bool moving = s.sumCm * 1000.0 / elapsedMs > kMovingCmPerS;
    if (moving) {
        g_total[most].moving.Add(s);
        std::snprintf(body, sizeof body, "moving n=%u same=%u max=%.1fcm mean=%.1fcm", s.samples, s.same, s.maxCm,
                      s.MeanCm());
    } else {
        std::snprintf(body, sizeof body, s.samples ? "still n=%u" : "none", s.samples);
    }

    HWND const window = coop::dev::game_window::GameWindow();
    const Counts& c = g_win.counts;
    UE_LOGI("tick-probe: %.2fs ticks menu=%u gameplay=%u other=%u worlds=%d sameframe=%u maxgap=%.0fms | "
            "frames=%llu%s | drains inside=%llu between=%llu [%s] unnamed=%u | session=%llu | refused=%llu | "
            "late walker=%llu clump=%llu | plates n=%u mean=%.2fpx max=%.1fpx under2=%.1f%% | body %s",
            elapsedMs / 1000.0, g_win.ticks[kMenu], g_win.ticks[kGameplay], g_win.ticks[kOther], g_win.worldCount,
            g_win.sameFrame, c.maxGapMs, static_cast<unsigned long long>(c.frames),
            window && ::IsIconic(window) ? " (window minimized)" : "",
            static_cast<unsigned long long>(c.drainsInside), static_cast<unsigned long long>(c.drainsBetween),
            dispatches, g_win.unnamed, static_cast<unsigned long long>(c.sessionTicks),
            static_cast<unsigned long long>(c.refused), Late(LC::Reader::Walker), Late(LC::Reader::Clump), g_win.plates.n,
            g_win.plates.MeanPx(), g_win.plates.maxPx, g_win.plates.Under2Percent(), body);

    // With the plates asked for, a second in which no frame of theirs was measured does not count, and a stand that
    // shows none ends the run.
    if (most != kGameplay || (g_walk && !moving)) return;
    if (g_turnDegrees > 0 && !g_win.plates.n) {
        if (s.samples && ++g_blindLines == kBlindLines)
            coop::rig_verdict::Say(kTag, coop::rig_verdict::Outcome::Invalid,
                                   "%d s beside another player with no name plate in view", kBlindLines);
        return;
    }
    if (g_win.ticks[kGameplay] * 1000.0 / elapsedMs > g_fpsCap * 0.75) ++g_fastLines;
    const int enough = g_minimize ? kVerdictLinesWithMinimize : g_turnDegrees > 0 ? kVerdictLinesWithTurn : kVerdictLines;
    if (++g_gameplayLines == enough) SayVerdict();
}

void Add(Counts& into, const Counts& tick) {
    into.ticks += tick.ticks;
    into.drainsInside += tick.drainsInside;
    into.drainsBetween += tick.drainsBetween;
    into.sessionTicks += tick.sessionTicks;
    into.frames += tick.frames;
    into.refused += tick.refused;
    into.ms += tick.ms;
    if (tick.maxGapMs > into.maxGapMs) into.maxGapMs = tick.maxGapMs;
}

void NoteWorld(void* world, float deltaSeconds) {
    if (g_prevWorld && world != g_prevWorld && deltaSeconds == g_prevDelta) ++g_win.sameFrame;
    g_prevWorld = world;
    g_prevDelta = deltaSeconds;
    for (int i = 0; i < g_win.worldCount; ++i)
        if (g_win.worlds[i] == world) return;
    if (g_win.worldCount < kWorldSlots) g_win.worlds[g_win.worldCount++] = world;
}

void AfterTick(void* world, float deltaSeconds) {
    if (world != g_kindWorld) {
        g_kindWorld = world;
        g_kind = ReadKind(world);
    }
    const uint64_t drain = GT::DrainSerial();
    const uint64_t session = coop::net_pump::TickSerial();
    const uint64_t frames = g_frames.load(std::memory_order_relaxed);
    Counts tick;
    tick.ticks = 1;
    tick.drainsInside = drain - g_drainAtBefore;
    tick.drainsBetween = g_between;
    tick.sessionTicks = g_seeded ? session - g_sessionAtAfter : 0;
    tick.frames = g_seeded ? frames - g_framesAtAfter : 0;
    tick.refused = ue_wrap::spawn_gate::WorldRefusesSpawns() ? 1 : 0;
    tick.ms = tick.maxGapMs = g_gapMs;
    g_drainAtAfter = drain;
    g_sessionAtAfter = session;
    g_framesAtAfter = frames;
    g_seeded = true;

    Add(g_win.counts, tick);
    Add(g_total[g_kind].counts, tick);
    ++g_win.ticks[g_kind];
    NoteWorld(world, deltaSeconds);
    SampleBody();
    if (g_kind == kGameplay)
        g_playWorld = world;
    else if (world == g_playWorld)
        g_playWorld = nullptr;
    // A quit to the menu says the totals, with or without a session to end.
    if (g_kind == kGameplay) g_played = true;
    if (g_kind == kMenu && g_played) {
        g_played = false;
        SayTotals();
    }
    if (g_fpsCap > 0 && g_kind == kGameplay) DriveFpsCap();
    if (g_minimize) DriveMinimize();

    const LONGLONG now = Qpc();
    const double elapsedMs = (now - g_win.startQpc) * g_qpcMs;
    if (elapsedMs < 1000.0) return;
    SayLine(elapsedMs);
    g_win = Window{};
    g_win.startQpc = now;
    g_kindWorld = nullptr;
}

void OnMilestone(const char* milestone) {
    if (!milestone || (std::strcmp(milestone, "hosting") != 0 && std::strcmp(milestone, "world-ready") != 0 &&
                       std::strcmp(milestone, "solo-world") != 0))
        return;
    ULONGLONG none = 0;
    g_readyAtMs.compare_exchange_strong(none, ::GetTickCount64(), std::memory_order_acq_rel);
}

}  // namespace

void OnBoot() {
    if (!coop::config::ResolveFlag(::coop::config_registry::rows::tick_probe)) return;
    g_fpsCap = coop::config::ResolveInt(::coop::config_registry::rows::tick_probe_fps);
    g_minimize = coop::config::ResolveFlag(::coop::config_registry::rows::tick_probe_minimize);
    g_walk = coop::config::ResolveFlag(::coop::config_registry::rows::tick_probe_walk);
    g_turnDegrees = coop::config::ResolveInt(::coop::config_registry::rows::tick_probe_turn);
    LARGE_INTEGER frequency{};
    ::QueryPerformanceFrequency(&frequency);
    g_qpcMs = 1000.0 / static_cast<double>(frequency.QuadPart);
    coop::dev::presented_frame::Need("tick_probe");
    coop::rig_ready::milestones.Add(&OnMilestone);
    coop::session_ended::surfaces.Add(&SayTotals);
    g_armed.store(true, std::memory_order_release);
    LC::SetCounting(true);
    if (!ue_wrap::world_tick::SetProbe(&BeforeTick, &AfterTick)) {
        g_armed.store(false, std::memory_order_release);
        coop::rig_verdict::Say(kTag, coop::rig_verdict::Outcome::Fail, "the detour of the world's tick was refused");
        return;
    }
    UE_LOGI("tick-probe: ON (fps cap %ld, minimize %d, turn %d deg/s)", g_fpsCap, g_minimize ? 1 : 0, g_turnDegrees);
}

void NoteFrame() {
    if (g_armed.load(std::memory_order_relaxed)) g_frames.fetch_add(1, std::memory_order_relaxed);
}

void SayTotals() {
    if (!g_armed.load(std::memory_order_acquire)) return;
    uint64_t ticks = 0;
    for (const Total& t : g_total) ticks += t.counts.ticks;
    if (ticks == g_saidTicks) return;
    g_saidTicks = ticks;
    for (int k = 0; k < kKinds; ++k) {
        const Counts& c = g_total[k].counts;
        const Steps& s = g_total[k].moving;
        if (!c.ticks) continue;
        UE_LOGI("tick-probe: SUMMARY %s: %.1fs ticks=%llu (%.1f/s) frames=%llu maxgap=%.0fms | drains inside=%llu "
                "between=%llu | session=%llu | refused=%llu | body moving n=%u same=%u max=%.1fcm mean=%.1fcm",
                kKindName[k], c.ms / 1000.0, static_cast<unsigned long long>(c.ticks),
                c.ms > 0 ? c.ticks * 1000.0 / c.ms : 0.0, static_cast<unsigned long long>(c.frames), c.maxGapMs,
                static_cast<unsigned long long>(c.drainsInside), static_cast<unsigned long long>(c.drainsBetween),
                static_cast<unsigned long long>(c.sessionTicks), static_cast<unsigned long long>(c.refused), s.samples,
                s.same, s.maxCm, s.MeanCm());
    }
    UE_LOGI("tick-probe: SUMMARY late class answers: walker=%llu clump=%llu", Late(LC::Reader::Walker),
            Late(LC::Reader::Clump));
    const PL::Errors& plates = g_total[kGameplay].plates;
    UE_LOGI("tick-probe: SUMMARY plates off their head: n=%u mean=%.2fpx max=%.1fpx under2=%.1f%%", plates.n,
            plates.MeanPx(), plates.maxPx, plates.Under2Percent());
}

}  // namespace coop::dev::tick_probe
