// coop/dev/tick_probe.cpp -- see coop/dev/tick_probe.h.
//
// Both functions of the detour run inside the engine's frame with no script on the stack. They only read memory; the
// console commands go through a posted task and the window calls are asynchronous. The plate measure calls the engine
// from before the tick, which runs no posted task (coop/dev/tick_probe_plate).

#include "coop/dev/tick_probe.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/game_window.h"
#include "coop/dev/presented_frame.h"
#include "coop/dev/tick_probe_plate.h"
#include "coop/element/mirror_managers.h"
#include "coop/element/npc.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/remote_prop.h"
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
#include "ue_wrap/engine/world_identity.h"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>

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
constexpr int kWorldSlots = 8;
constexpr size_t kCreatureSlots = 64;          // the creature copies, first in the mirrors' order, one is taken from
constexpr long kTickRate = 60;                 // above this cap some frames have no tick, and they are judged
constexpr double kStillShare = 0.05;           // of a moving copy's frames, the share it may stand still on
constexpr uint32_t kCopySamples = 200;         // fewer moving frames of a creature copy or a held prop say nothing
constexpr uint32_t kHeldVerdictSamples = 600;  // with tick_probe_held, the moving frames of a held prop the verdict waits for
constexpr int kHeldDeadlineSeconds = 240;      // and the seconds of gameplay without that verdict, after which it is INVALID
constexpr double kPlatePx = 0.5;               // the name plates' mean distance off their heads from which it fails
constexpr double kHeldMs = 100.0;              // frames without a move count when the copy moves again within this

enum Kind { kMenu, kGameplay, kOther, kKinds };
constexpr const char* kKindName[kKinds] = {"menu", "gameplay", "other"};

// A sampled copy as of the tick before.
struct Track {
    ue_wrap::FVector at{};
    uint32_t held = 0;       // frames without a move since it last moved
    double   movedMs = -1e18;  // when it last moved; far back until it is seen to
};

// The moving frames of a shown copy: the first other player's body, a creature copy or a held prop. Frames without a
// move are held back until it moves again: a stand between two moves counts, a start, a stop and a pause do not.
struct Steps {
    uint32_t seen = 0;               // frames on which it was read again, moved or not
    uint32_t samples = 0, same = 0;  // moving frames, and those of them it stood still on
    float    maxCm = 0.f;
    double   sumCm = 0.0;
    void Take(Track& t, const ue_wrap::FVector& to, double nowMs) {
        const float dx = to.X - t.at.X, dy = to.Y - t.at.Y, dz = to.Z - t.at.Z;
        t.at = to;
        ++seen;
        if (dx == 0.f && dy == 0.f && dz == 0.f) {
            ++t.held;
            return;
        }
        if (nowMs - t.movedMs <= kHeldMs) {
            samples += t.held;
            same += t.held;
        }
        t.held = 0;
        t.movedMs = nowMs;
        const float step = std::sqrt(dx * dx + dy * dy + dz * dz);
        ++samples;
        sumCm += step;
        if (step > maxCm) maxCm = step;
    }
    bool StoodStill() const { return same > samples * kStillShare; }
    double StillPercent() const { return samples ? 100.0 * same / samples : 0.0; }
    void Add(const Steps& o) {
        seen += o.seen;
        samples += o.samples;
        same += o.same;
        sumCm += o.sumCm;
        if (o.maxCm > maxCm) maxCm = o.maxCm;
    }
    double MeanCm() const { return samples ? sumCm / samples : 0.0; }
};

struct Counts {
    uint64_t ticks = 0, drainsInside = 0, drainsBetween = 0, sessionTicks = 0, frames = 0;
    double   ms = 0.0, maxGapMs = 0.0;
};

struct Total {
    Counts     counts;
    Steps      moving;    // the seconds in which the body moved
    Steps      creature;  // the seconds in which the creature copy moved
    Steps      held;      // the seconds in which the held prop moved
    PL::Errors plates;    // gameplay only
};

// One second of ticks.
struct Window {
    uint32_t ticks[kKinds] = {};
    Counts   counts;
    Steps    body;
    Steps    creature;
    Steps    held;
    PL::Errors plates;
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
bool g_heldRow = false;  // tick_probe_held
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
Track g_bodyTrack;
// A creature copy's shown place at the tick before.
struct Place {
    coop::element::ElementId id = coop::element::kInvalidId;
    ue_wrap::FVector at{};
};
coop::element::ElementId g_creature = coop::element::kInvalidId;  // the copy that is sampled
Track g_creatureTrack;
Place g_places[kCreatureSlots];  // while none is: each copy's place, by its place in the mirrors' order
const void* g_held = nullptr;    // the driven prop whose place was read at the tick before
Track g_heldTrack;
int g_heldSeconds = 0;           // with tick_probe_held, the seconds of gameplay without its verdict
bool g_heldJudged = false;       // with tick_probe_held, the verdict was said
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

void BeforeTick(void* world, float) {
    const LONGLONG now = Qpc();
    g_gapMs = g_prevStartQpc ? (now - g_prevStartQpc) * g_qpcMs : 0.0;
    g_prevStartQpc = now;
    if (!g_win.startQpc) g_win.startQpc = now;
    const uint64_t drain = GT::DrainSerial();
    g_between = g_seeded ? drain - g_drainAtAfter : 0;
    g_drainAtBefore = drain;
    if (g_turnDegrees > 0 && world == g_playWorld) {
        const PL::Errors plates = PL::BeforeTick(g_turnDegrees);
        g_win.plates.Add(plates);
        g_total[kGameplay].plates.Add(plates);
    }
}

void SampleBody(double nowMs) {
    coop::players::Registry& registry = coop::players::Registry::Get();
    const uint8_t self = registry.LocalPeerId();
    for (int slot = 0; slot < coop::players::kMaxPeers; ++slot) {
        if (slot == self) continue;
        coop::RemotePlayer* const puppet = registry.Puppet(static_cast<uint8_t>(slot));
        ue_wrap::FVector at{};
        if (!puppet || !puppet->TryGetStreamedLocation(at)) continue;
        if (g_body == puppet)
            g_win.body.Take(g_bodyTrack, at, nowMs);
        else
            g_bodyTrack = Track{at};
        g_body = puppet;
        return;
    }
    g_body = nullptr;
}

// The prop another player's drive moves, the first slot's that has one: the actor's own place, it has no shown one.
void SampleHeld(double nowMs) {
    const uint8_t self = coop::players::Registry::Get().LocalPeerId();
    for (int slot = 0; slot < coop::players::kMaxPeers; ++slot) {
        if (slot == self) continue;
        void* const actor = coop::remote_prop::DrivenActorOf(slot);
        ue_wrap::FVector at{};
        if (!actor || !E::TryGetRootLocationRaw(actor, at)) continue;
        if (g_held == actor)
            g_win.held.Take(g_heldTrack, at, nowMs);
        else
            g_heldTrack = Track{at};
        g_held = actor;
        return;
    }
    g_held = nullptr;
}

// The sampled creature copy is let go, and the places seen before it was taken with it.
void DropCreature() {
    g_creature = coop::element::kInvalidId;
    for (Place& p : g_places) p = Place{};
}

// One creature copy with a pose: the first in the mirrors' order found moved since the tick before, kept until a second
// in which it did not move (SayLine).
void SampleCreature(double nowMs) {
    static std::vector<coop::element::Npc*> s_copies;  // reused: no allocation once grown
    coop::element::NpcMirrors().Snapshot(s_copies);
    ue_wrap::FVector at{};
    if (g_creature != coop::element::kInvalidId) {
        for (const coop::element::Npc* copy : s_copies) {
            if (copy->GetId() != g_creature || !copy->TryGetShownPosition(at)) continue;
            g_win.creature.Take(g_creatureTrack, at, nowMs);
            return;
        }
        DropCreature();
    }
    for (size_t i = 0; i < s_copies.size() && i < kCreatureSlots; ++i) {
        const coop::element::Npc* const copy = s_copies[i];
        if (!copy->IsMirror() || !copy->TryGetShownPosition(at)) continue;
        Place& seen = g_places[i];
        const bool moved = seen.id == copy->GetId() && (at.X != seen.at.X || at.Y != seen.at.Y || at.Z != seen.at.Z);
        seen = {copy->GetId(), at};
        if (moved) {
            g_creature = seen.id;
            g_creatureTrack = Track{at, 0, nowMs};
            return;
        }
    }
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

unsigned long long Late(LC::Reader reader) { return static_cast<unsigned long long>(LC::Total(reader)); }

// Above sixty frames a second the frames between two ticks are judged too: a moving copy may stand still on few of them,
// and a name plate stays at its head. True when the FAIL or the INVALID was said.
bool SayBetweenTicks(const Total& t) {
    using coop::rig_verdict::Outcome;
    if (t.moving.StoodStill()) {
        coop::rig_verdict::Say(kTag, Outcome::Fail, "the body stood still on %u of %u moving frames (%.1f%%)",
                               t.moving.same, t.moving.samples, t.moving.StillPercent());
        return true;
    }
    if (t.creature.samples >= kCopySamples && t.creature.StoodStill()) {
        coop::rig_verdict::Say(kTag, Outcome::Fail, "the creature copy stood still on %u of %u moving frames (%.1f%%)",
                               t.creature.same, t.creature.samples, t.creature.StillPercent());
        return true;
    }
    if (t.held.samples >= kCopySamples && t.held.StoodStill()) {
        coop::rig_verdict::Say(kTag, Outcome::Fail, "the held prop stood still on %u of %u moving frames (%.1f%%)",
                               t.held.same, t.held.samples, t.held.StillPercent());
        return true;
    }
    if (g_turnDegrees > 0 && t.plates.MeanPx() >= kPlatePx) {
        coop::rig_verdict::Say(kTag, Outcome::Fail, "the name plates were %.2f px off their heads in the mean (n=%u)",
                               t.plates.MeanPx(), t.plates.n);
        return true;
    }
    if (!t.moving.samples && t.creature.samples < kCopySamples && t.held.samples < kCopySamples && !t.plates.n) {
        coop::rig_verdict::Say(kTag, Outcome::Invalid,
                               "nothing was there to judge: no moving body, no creature copy or held prop with %u moving "
                               "frames, no plate",
                               kCopySamples);
        return true;
    }
    return false;
}

void SayVerdict() {
    const Total& t = g_total[kGameplay];
    if (g_fpsCap > 0 && g_fastLines * 2 < g_gameplayLines) {
        coop::rig_verdict::Say(kTag, coop::rig_verdict::Outcome::Invalid,
                               "only %d of %d s ran near the asked %ld fps, so nothing is said of that rate", g_fastLines,
                               g_gameplayLines, g_fpsCap);
        return;
    }
    if (g_fpsCap > kTickRate && SayBetweenTicks(t)) return;
    coop::rig_verdict::Say(kTag, coop::rig_verdict::Outcome::Pass,
                           "%d s of gameplay: %.0f ticks/s, drains inside %llu between %llu, max gap %.0f ms; "
                           "body moving n=%u same=%u max %.1f mean %.1f cm; "
                           "plates off their head n=%u mean %.2f max %.1f px, under 2 px %.1f%%; "
                           "creature moving n=%u same=%u max %.1f mean %.1f cm; "
                           "held moving n=%u same=%u max %.1f mean %.1f cm",
                           g_gameplayLines, t.counts.ms > 0 ? t.counts.ticks * 1000.0 / t.counts.ms : 0.0,
                           static_cast<unsigned long long>(t.counts.drainsInside),
                           static_cast<unsigned long long>(t.counts.drainsBetween), t.counts.maxGapMs, t.moving.samples,
                           t.moving.same, t.moving.maxCm, t.moving.MeanCm(), t.plates.n, t.plates.MeanPx(), t.plates.maxPx,
                           t.plates.Under2Percent(), t.creature.samples, t.creature.same, t.creature.maxCm,
                           t.creature.MeanCm(), t.held.samples, t.held.same, t.held.maxCm, t.held.MeanCm());
}

// A second of gameplay toward the verdict, which is said here once enough of them count. With the plates asked for, a
// second in which no frame of theirs was measured does not count, and a stand that shows none ends the run.
void CountToVerdict(double elapsedMs) {
    if (g_turnDegrees > 0 && !g_win.plates.n) {
        if (g_win.body.seen && ++g_blindLines == kBlindLines)
            coop::rig_verdict::Say(kTag, coop::rig_verdict::Outcome::Invalid,
                                   "%d s beside another player with no name plate in view", kBlindLines);
        return;
    }
    if (g_win.ticks[kGameplay] * 1000.0 / elapsedMs > g_fpsCap * 0.75) ++g_fastLines;
    ++g_gameplayLines;
    if (g_heldRow) {
        if (!g_heldJudged && g_total[kGameplay].held.samples >= kHeldVerdictSamples) {
            g_heldJudged = true;
            SayVerdict();
        }
        return;
    }
    const int enough = g_minimize ? kVerdictLinesWithMinimize : g_turnDegrees > 0 ? kVerdictLinesWithTurn : kVerdictLines;
    if (g_gameplayLines == enough) SayVerdict();
}

// One second of a copy's steps in words. It moves when its path over the second is longer than the walking floor, and
// only then does the second go to the totals.
bool DescribeSecond(const Steps& s, double elapsedMs, Steps& total, char* out, size_t size) {
    const bool moving = s.sumCm * 1000.0 / elapsedMs > kMovingCmPerS;
    if (moving) {
        total.Add(s);
        std::snprintf(out, size, "moving n=%u same=%u max=%.1fcm mean=%.1fcm", s.samples, s.same, s.maxCm, s.MeanCm());
    } else {
        std::snprintf(out, size, s.seen ? "still n=%u" : "none", s.seen);
    }
    return moving;
}

void SayLine(double elapsedMs) {
    Kind most = kMenu;
    for (int k = 1; k < kKinds; ++k)
        if (g_win.ticks[k] > g_win.ticks[most]) most = static_cast<Kind>(k);

    char body[128], creature[128], held[128];
    const Steps& s = g_win.body;
    const bool moving = DescribeSecond(s, elapsedMs, g_total[most].moving, body, sizeof body);
    if (!DescribeSecond(g_win.creature, elapsedMs, g_total[most].creature, creature, sizeof creature) &&
        g_win.creature.seen)
        DropCreature();  // it stood: the next copy found moving is taken
    DescribeSecond(g_win.held, elapsedMs, g_total[most].held, held, sizeof held);

    HWND const window = coop::dev::game_window::GameWindow();
    const Counts& c = g_win.counts;
    UE_LOGI("tick-probe: %.2fs ticks menu=%u gameplay=%u other=%u worlds=%d sameframe=%u maxgap=%.0fms | "
            "frames=%llu%s | drains inside=%llu between=%llu | session=%llu | "
            "late walker=%llu clump=%llu | plates n=%u mean=%.2fpx max=%.1fpx under2=%.1f%% | body %s | creature %s | held %s",
            elapsedMs / 1000.0, g_win.ticks[kMenu], g_win.ticks[kGameplay], g_win.ticks[kOther], g_win.worldCount,
            g_win.sameFrame, c.maxGapMs, static_cast<unsigned long long>(c.frames),
            window && ::IsIconic(window) ? " (window minimized)" : "",
            static_cast<unsigned long long>(c.drainsInside), static_cast<unsigned long long>(c.drainsBetween),
            static_cast<unsigned long long>(c.sessionTicks), Late(LC::Reader::Walker), Late(LC::Reader::Clump), g_win.plates.n,
            g_win.plates.MeanPx(), g_win.plates.maxPx, g_win.plates.Under2Percent(), body, creature, held);

    if (most != kGameplay) return;
    if (!g_walk || moving) CountToVerdict(elapsedMs);
    // A time bound says only INVALID, after this second's own chance at the verdict: the held prop was not judged in
    // the whole of it.
    if (g_heldRow && !g_heldJudged && ++g_heldSeconds == kHeldDeadlineSeconds) {
        g_heldJudged = true;
        coop::rig_verdict::Say(kTag, coop::rig_verdict::Outcome::Invalid,
                               "no verdict in %d s of gameplay: %u moving samples of a prop in another player's hand, of %u",
                               kHeldDeadlineSeconds, g_total[kGameplay].held.samples, kHeldVerdictSamples);
    }
}

void Add(Counts& into, const Counts& tick) {
    into.ticks += tick.ticks;
    into.drainsInside += tick.drainsInside;
    into.drainsBetween += tick.drainsBetween;
    into.sessionTicks += tick.sessionTicks;
    into.frames += tick.frames;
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
    tick.ms = tick.maxGapMs = g_gapMs;
    g_drainAtAfter = drain;
    g_sessionAtAfter = session;
    g_framesAtAfter = frames;
    g_seeded = true;

    Add(g_win.counts, tick);
    Add(g_total[g_kind].counts, tick);
    ++g_win.ticks[g_kind];
    NoteWorld(world, deltaSeconds);
    const double sampledMs = Qpc() * g_qpcMs;
    SampleBody(sampledMs);
    SampleCreature(sampledMs);
    SampleHeld(sampledMs);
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
    g_heldRow = coop::config::ResolveFlag(::coop::config_registry::rows::tick_probe_held);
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
    UE_LOGI("tick-probe: ON (fps cap %ld, minimize %d, turn %d deg/s, held %d)", g_fpsCap, g_minimize ? 1 : 0,
            g_turnDegrees, g_heldRow ? 1 : 0);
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
                "between=%llu | session=%llu | body moving n=%u same=%u max=%.1fcm mean=%.1fcm",
                kKindName[k], c.ms / 1000.0, static_cast<unsigned long long>(c.ticks),
                c.ms > 0 ? c.ticks * 1000.0 / c.ms : 0.0, static_cast<unsigned long long>(c.frames), c.maxGapMs,
                static_cast<unsigned long long>(c.drainsInside), static_cast<unsigned long long>(c.drainsBetween),
                static_cast<unsigned long long>(c.sessionTicks), s.samples, s.same, s.maxCm, s.MeanCm());
    }
    UE_LOGI("tick-probe: SUMMARY late class answers: walker=%llu clump=%llu", Late(LC::Reader::Walker),
            Late(LC::Reader::Clump));
    const PL::Errors& plates = g_total[kGameplay].plates;
    UE_LOGI("tick-probe: SUMMARY plates off their head: n=%u mean=%.2fpx max=%.1fpx under2=%.1f%%", plates.n,
            plates.MeanPx(), plates.maxPx, plates.Under2Percent());
}

}  // namespace coop::dev::tick_probe
