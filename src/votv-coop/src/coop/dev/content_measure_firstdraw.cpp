// coop/dev/content_measure_firstdraw.cpp -- the measure drill's first-draw arm, on a client: whether the SESSION'S FIRST draw with
// a pen material inks, for each pen material, and whether a draw onto a scratch render target beforehand changes it.
//
// Per material, in order: a fresh board is spawned, given its render target and a fixed age, one fixed segment is drawn on it
// through the replay routine (content_measure_replay.cpp) with that material, the board is given the settle frames and read
// once against a blank reference (a board read after the same age with nothing drawn on it). That is the material's first
// draw in this process. Every material's second draw follows, each on another fresh board. With `content_prewarm` on, the
// blank board's tick first draws one segment with each material onto a 16x16 target made by CreateRenderTarget2D, never
// shown. A material is read by no board before its first draw. Seams: ue_wrap/actors/whiteboard, ue_wrap/core/asset_load,
// ue_wrap/core/reflection (the precache census).

#include "content_measure_detail.h"

#include "ue_wrap/actors/whiteboard.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/gc_pin.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <cstdio>
#include <string>
#include <vector>

namespace coop::dev::content_measure::detail {
namespace {

namespace E = ue_wrap::engine;
namespace R = ue_wrap::reflection;

constexpr const char* kFdTag = "firstdraw";
constexpr int kSlot = 0;                // the ring slot every board stands at
constexpr int kAgeFrames = 60;          // ticks a board's render target has existed before it is drawn on
constexpr int32_t kScratchSide = 16;    // the scratch target's width and height, pixels

struct Mat {
    const char* name;
    const wchar_t* path;
    float size;                         // the segment's size parameter: the game's own, 2 for a pen and 10 for the eraser
    ue_wrap::GcPin pin;                 // an asset we loaded and nothing else references
};
// The pens' draw materials (inst_wbPenDraw_<R|G|B|Bl>, one per prop_wbPen_<..>) and the eraser's (mat_wbEraser).
Mat g_mats[] = {
    {"R", L"/Game/meshes/whiteboard/inst_wbPenDraw_R.inst_wbPenDraw_R", 2.f, {}},
    {"G", L"/Game/meshes/whiteboard/inst_wbPenDraw_G.inst_wbPenDraw_G", 2.f, {}},
    {"B", L"/Game/meshes/whiteboard/inst_wbPenDraw_B.inst_wbPenDraw_B", 2.f, {}},
    {"Bl", L"/Game/meshes/whiteboard/inst_wbPenDraw_Bl.inst_wbPenDraw_Bl", 2.f, {}},
    {"eraser", L"/Game/materials/basic/mat_wbEraser.mat_wbEraser", 10.f, {}},
};
constexpr int kMatCount = static_cast<int>(sizeof(g_mats) / sizeof(g_mats[0]));

struct Trial {
    int mat;
    bool second;
};

enum class Ph : uint8_t { WaitWorld, Spawn, Wait, Age, Settle, Done };

Ph g_ph = Ph::WaitWorld;
bool g_off = false;
bool g_prewarm = false;
int g_age = 0, g_settle = 0;
int g_t = -1;                           // the trial running; -1 is the blank reference's board
uint64_t g_since = 0;
std::vector<Trial> g_trials;
Board g_f;
WB::Image g_blank;

bool On() {
    static const bool s = coop::config::ResolveEnum(::coop::config_registry::rows::content_drill) == "firstdraw";
    return s;
}

uint64_t Now() { return ::GetTickCount64(); }

void Release() {
    for (Mat& m : g_mats) m.pin.Release();
}

void Stop(const char* why) {
    coop::rig_verdict::Say(kFdTag, coop::rig_verdict::Outcome::Invalid, "%s", why);
    Release();
    Destroy(g_f);
    g_ph = Ph::Done;
    g_off = true;
}

bool WorldReady() {
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    return me && coop::net_pump::IsWorldSettled() && E::TryGetActorLocation(me, at);
}

std::string Narrow(const wchar_t* w) {
    std::string out;
    for (; *w; ++w) out += static_cast<char>(*w);
    return out;
}

// Whether the engine exposes, as a reflected function, a call that compiles or caches a material's shaders ahead of its use.
// The SDK dump names none; this asks the live classes, by the names the engine's C++ gives such methods.
void PrecacheFact() {
    static const wchar_t* const kClasses[] = {L"MaterialInterface", L"Material", L"MaterialInstance", L"MaterialInstanceConstant",
                                              L"MaterialInstanceDynamic", L"KismetMaterialLibrary", L"KismetRenderingLibrary"};
    static const wchar_t* const kNames[] = {L"PrecacheShaders", L"ForceRecompileForRendering", L"ForceRecompile", L"CacheShaders",
                                            L"RecompileShaders", L"EnsureIsComplete", L"CompileShaders"};
    std::string found;
    int resolved = 0, classes = 0;
    for (const wchar_t* cn : kClasses) {
        ++classes;
        void* const cls = R::FindClass(cn);
        if (!cls) continue;
        ++resolved;
        for (const wchar_t* fn : kNames)
            if (R::FindFunction(cls, fn)) found += (found.empty() ? "" : ", ") + Narrow(cn) + "::" + Narrow(fn);
    }
    if (!found.empty()) Fact("fd.precache_ufunctions", "%s", found.c_str());
    else Fact("fd.precache_ufunctions", "none (%zu names on %d of %d classes)", sizeof(kNames) / sizeof(kNames[0]), resolved, classes);
}

// One 16x16 target, one fixed segment in its own pixels, each loaded material drawn onto it; the target is dropped.
void Prewarm(void* board) {
    void* const rt = WB::CreateTarget(board, kScratchSide, kScratchSide);
    Seg seg{};
    seg.board = board;
    seg.ours = true;
    seg.size = 2.f;
    const float side = static_cast<float>(kScratchSide);
    seg.st = WB::StrokeState{{side * 0.25f, side * 0.5f}, {side * 0.75f, side * 0.5f}, {0.f, 1.f}, {0.f, 1.f}};
    for (Mat& m : g_mats) {
        std::string fact = std::string("fd.prewarm.") + m.name;
        if (!m.pin.Held()) Fact(fact.c_str(), "UNMEASURABLE (the material did not load)");
        else if (!rt) Fact(fact.c_str(), "UNMEASURABLE (CreateRenderTarget2D did not give a target)");
        else if (!DrawOneOn(board, rt, m.pin.Raw(), seg)) Fact(fact.c_str(), "UNMEASURABLE (the draw's engine calls did not all run)");
        else Fact(fact.c_str(), "drawn on a %dx%d target", kScratchSide, kScratchSide);
    }
}

bool Load() {
    std::string loaded, missing;
    for (Mat& m : g_mats) {
        void* const obj = ue_wrap::asset_load::LoadObjectByPath(m.path);
        if (obj) m.pin.Pin(obj);
        std::string& into = m.pin.Held() ? loaded : missing;
        into += (into.empty() ? "" : ", ") + std::string(m.name);
    }
    Fact("fd.pen_materials", "%s%s%s", loaded.empty() ? "none" : loaded.c_str(), missing.empty() ? "" : " (did not load: ",
         missing.empty() ? "" : (missing + ")").c_str());
    for (int i = 0; i < kMatCount; ++i)
        if (g_mats[i].pin.Held()) g_trials.push_back({i, false});
    for (int i = 0; i < kMatCount; ++i)
        if (g_mats[i].pin.Held()) g_trials.push_back({i, true});
    for (int i = 0; i < kMatCount; ++i) {
        if (g_mats[i].pin.Held()) continue;
        for (const char* which : {"fd.first_draw.", "fd.second_draw."})
            Fact((std::string(which) + g_mats[i].name).c_str(), "UNMEASURABLE (the material did not load)");
    }
    PrecacheFact();
    g_prewarm = coop::config::ResolveFlag(::coop::config_registry::rows::content_prewarm);
    Fact("fd.prewarm", "%s", g_prewarm ? "on" : "off");
    return !g_trials.empty();
}

void Finish() {
    Release();
    Fact("fd.done", "yes");
    UE_LOGI("rig: VERDICT %s DONE -- measured, nothing judged", kFdTag);
    g_ph = Ph::Done;
    g_off = true;
}

// The board is over: it goes, and the next one is spawned or the arm is done.
void Advance() {
    Destroy(g_f);
    ++g_t;
    if (g_t >= static_cast<int>(g_trials.size())) Finish();
    else g_ph = Ph::Spawn;
}

// The tick the board is acted on: the blank board takes the prewarm (when on), a trial board its one draw.
void Act() {
    g_settle = 0;
    g_ph = Ph::Settle;
    if (g_t < 0) {
        if (g_prewarm) Prewarm(Surface(g_f));
        return;
    }
    const Trial& t = g_trials[static_cast<size_t>(g_t)];
    const std::string fact = std::string(t.second ? "fd.second_draw." : "fd.first_draw.") + g_mats[t.mat].name;
    Seg seg{};
    const char* why = "";
    if (!FixedSegment(Surface(g_f), g_mats[t.mat].size, seg, why)) {
        Fact(fact.c_str(), "UNMEASURABLE (%s)", why);
        Advance();
    } else if (!DrawOneWith(Surface(g_f), g_mats[t.mat].pin.Raw(), seg)) {
        Fact(fact.c_str(), "UNMEASURABLE (the draw's engine calls did not all run)");
        Advance();
    }
}

// The read, after the settle: the blank board's becomes the reference, a trial board's is counted against it.
void Read() {
    if (!ReadBoard(g_f, g_t < 0 ? g_blank : g_f.post)) {
        Stop("a board's render-target read did not resolve");
        return;
    }
    if (g_t < 0) {
        Advance();
        return;
    }
    const Trial& t = g_trials[static_cast<size_t>(g_t)];
    const std::string fact = std::string(t.second ? "fd.second_draw." : "fd.first_draw.") + g_mats[t.mat].name;
    const PixelDiff d = Compare(g_blank, g_f.post);
    if (!d.ok) Fact(fact.c_str(), "UNMEASURABLE (%s)", d.why);
    else if (d.px > 0) Fact(fact.c_str(), "inked %lld", static_cast<long long>(d.px));
    else Fact(fact.c_str(), "lost");
    Advance();
}

void Step() {
    switch (g_ph) {
    case Ph::WaitWorld:
        if (!WorldReady()) return;
        if (!ue_wrap::asset_load::Available()) { Stop("the game's asset loader is absent"); return; }
        if (!Load()) { Stop("no pen material loaded"); return; }
        g_ph = Ph::Spawn;
        return;
    case Ph::Spawn:
        if (!SpawnBoard(g_f, kSlot)) { Stop("a whiteboard did not spawn"); return; }
        g_since = Now();
        g_ph = Ph::Wait;
        return;
    case Ph::Wait:
        if (Ready(g_f)) {
            g_age = 0;
            g_ph = Ph::Age;
        } else if (Now() - g_since > kWaitMs) {
            Stop("a board's render target did not come within 30 s");
        }
        return;
    case Ph::Age:
        if (++g_age >= kAgeFrames) Act();
        return;
    case Ph::Settle:
        if (++g_settle > kSettleFrames) Read();
        return;
    case Ph::Done:
        return;
    }
}

}  // namespace

void TickFirstDraw(coop::net::Session* session) {
    if (g_off || !On()) return;
    if (!session || !session->running()) return;
    if (session->role() != coop::net::Role::Client) {
        Note("firstdraw: this peer is not a client, so it measures nothing");
        g_off = true;
        return;
    }
    Step();
}

}  // namespace coop::dev::content_measure::detail
