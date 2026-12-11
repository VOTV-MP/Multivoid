// coop/dev/window_probe.cpp -- [dev] the bay window's measure probe (the window_probe row, both peers). Lines start
// `window_probe:`; each measure ends `window_probe: MEASURE <n> <result>`, and `window_probe: DONE` follows the fourth.
//   MEASURE 1  at world-ready: the d_window_C actors of the world, each with its portable key.
//   MEASURE 2  the host, 10 s after world-ready: two overlapping 75 px dabs both ways on a scratch copy of rt_w, hashed
//              (window_probe_order.cpp). A client says n/a.
//   MEASURE 3  60 s from world-ready: a PRE hook on UCanvas::K2_DrawMaterial, gated first by a class-pointer compare of the
//              frame's object against d_window_C, logs every draw the window makes: brush, place, size, rotation, the BP
//              function that drew, and the brush's "opac" read straight out of its ScalarParameterValues array (no
//              ProcessEvent in the hook), cross-checked here by the engine's own getter. The host calls the game's `dirtify`
//              once at 20 s so a splotch is in the log.
//   MEASURE 4  the same draws: whether the brush is the dynmat of a sponge, and what this peer's prop code says of that
//              sponge (held in the local hand, a client's syncer table, a host row, a peer's drive).
// The hook only copies fields into a preallocated vector; the lines are said from Tick.

#include "coop/dev/window_probe.h"

#include "window_probe_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/portable_identity.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_drive_host.h"
#include "coop/props/prop_syncer.h"
#include "coop/props/remote_prop.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/core/ufunction_hook.h"
#include "ue_wrap/devices/window_canvas.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/facts/function_row.h"

#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace coop::dev::window_probe {
namespace {

namespace R = ue_wrap::reflection;
namespace OI = ue_wrap::object_index;
namespace UH = ue_wrap::ufunction_hook;
namespace sg = ue_wrap::script_gate;
namespace E = ue_wrap::engine;
using ue_wrap::FVector2D;
using detail::kTag;

UE_FACT_FN(kRowDrawMaterial, "window_probe", L"Canvas", L"K2_DrawMaterial", Declared);

constexpr uint64_t kOrderAtMs = 10000;     // MEASURE 2, from world-ready
constexpr uint64_t kDirtifyAtMs = 20000;   // the host's forced dirtify
constexpr uint64_t kWatchMs = 60000;       // the draw log's length
constexpr size_t kMaxRecs = 1024;          // a draw's record waits here until Tick says it; past it a draw is counted lost
constexpr int32_t kMaxScalars = 64;        // a corrupt TArray count never drives a runaway loop

uint64_t Now() { return ::GetTickCount64(); }

bool Enabled() {
    static const bool on = ::coop::config::ResolveFlag(::coop::config_registry::rows::window_probe);
    return on;
}

// ---- the draw hook ----
struct Rec {
    uint64_t atMs;
    void* mat;
    void* callerFn;
    R::FName matName;
    float x, y, w, h, rot;
    float opac;
    int32_t scalars;   // entries of the brush's ScalarParameterValues, -1 when it is no material instance
    bool opacRead;
};

void* g_winCls = nullptr;
void* g_miCls = nullptr;   // MaterialInstance: ScalarParameterValues is its member
void* g_drawFn = nullptr;
int32_t g_pMat = -1, g_pPos = -1, g_pSize = -1, g_pRot = -1;
int32_t g_arrOff = -1, g_elemSize = 0, g_infoOff = -1, g_valOff = -1;
R::FName g_opacName{0, 0};
void* g_lastMatCls = nullptr;
bool g_lastMatIsInstance = false;
std::vector<Rec> g_recs;
uint32_t g_lost = 0;

// The FName of the parameter sits first in FMaterialParameterInfo, which sits at ParameterInfo in each element; the
// probe's own log line says what it read, so a layout that differs shows as `opac_read=0`.
bool ReadOpac(void* mat, float& opac, int32_t& count) {
    void* const cls = R::ClassOf(mat);
    if (cls != g_lastMatCls) {
        void* bases[1] = {g_miCls};
        g_lastMatCls = cls;
        g_lastMatIsInstance = cls && R::IsDescendantOfAny(cls, bases, 1);
    }
    count = -1;
    if (!g_lastMatIsInstance || g_arrOff < 0 || g_infoOff < 0 || g_valOff < 0 || g_elemSize <= 0) return false;
    struct { const uint8_t* data; int32_t num, max; } arr{};
    std::memcpy(&arr, static_cast<const uint8_t*>(mat) + g_arrOff, sizeof(arr));
    if (arr.num < 0 || arr.num > kMaxScalars || (arr.num > 0 && !arr.data)) return false;
    count = arr.num;
    for (int32_t i = 0; i < arr.num; ++i) {
        const uint8_t* const e = arr.data + static_cast<size_t>(i) * static_cast<size_t>(g_elemSize);
        R::FName n{};
        std::memcpy(&n, e + g_infoOff, sizeof(n));
        if (n.ComparisonIndex != g_opacName.ComparisonIndex || n.Number != g_opacName.Number) continue;
        std::memcpy(&opac, e + g_valOff, sizeof(opac));
        return true;
    }
    return false;
}

sg::Verdict OnDrawPre(void* /*canvas*/, void* sourceObject, const uint8_t* parms) {
    if (!sourceObject || R::ClassOf(sourceObject) != g_winCls || detail::g_inMeasure) return sg::Verdict::Run;
    if (g_recs.size() >= kMaxRecs) {
        ++g_lost;
        return sg::Verdict::Run;
    }
    Rec r{};
    r.atMs = Now();
    r.callerFn = UH::CurrentCallerFrame().function;
    std::memcpy(&r.mat, parms + g_pMat, sizeof(void*));
    FVector2D pos{}, size{};
    std::memcpy(&pos, parms + g_pPos, sizeof(pos));
    std::memcpy(&size, parms + g_pSize, sizeof(size));
    std::memcpy(&r.rot, parms + g_pRot, sizeof(float));
    r.x = pos.X;
    r.y = pos.Y;
    r.w = size.X;
    r.h = size.Y;
    if (r.mat && R::IsLive(r.mat)) {
        r.matName = R::NameOf(r.mat);
        r.opacRead = ReadOpac(r.mat, r.opac, r.scalars);
    } else {
        r.scalars = -1;
    }
    g_recs.push_back(r);
    return sg::Verdict::Run;
}

// ---- state ----
enum class Ph { Idle, Armed, Done };
Ph g_ph = Ph::Idle;
bool g_host = false;
uint64_t g_startMs = 0;
bool g_hooked = false, g_hookArmed = false, g_m1 = false, g_m2 = false, g_dirtified = false, g_m3m4 = false;
uint32_t g_draws = 0, g_opacRead = 0, g_opacAgrees = 0, g_fromDirty = 0, g_matched = 0, g_held = 0, g_syncs = 0, g_hostRow = 0;
uint32_t g_ownedHere = 0, g_forcedDraws = 0;
bool g_forcedRan = false;
uint64_t g_nextTryMs = 0;
int g_tries = 0;
constexpr int kMaxTries = 30;

bool WorldUp(coop::net::Session& s, bool host) {
    if (OI::Backlog() != 0 || !coop::players::Registry::Get().Local()) return false;
    if (host) {
        for (int slot = 1; slot < coop::net::kMaxPeers; ++slot)
            if (s.IsSlotWorldReady(slot)) return true;
        return false;
    }
    return coop::net_pump::HasAnnouncedWorldReady() && coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle;
}

struct Found {
    std::vector<void*> all;
};

std::vector<void*> Windows() {
    Found f;
    OI::DrainAll();
    if (void* c = R::FindClass(L"d_window_C"))
        OI::ForEachInstanceOfKind(c, [](void* ctx, void* o, int32_t) {
            if (o && R::IsLive(o) && !R::NameStartsWith(R::NameOf(o), L"Default__")) static_cast<Found*>(ctx)->all.push_back(o);
        }, &f);
    return f.all;
}

// The hook's resolves, made outside it: the draw's parameter offsets, the parameter array's layout, the name "opac".
bool ResolveHook() {
    g_winCls = R::FindClass(L"d_window_C");
    g_miCls = R::FindClass(L"MaterialInstance");
    const ue_wrap::facts::Resolved fn = ue_wrap::facts::Resolve(kRowDrawMaterial);
    if (!g_winCls || !g_miCls || !fn) return false;   // loading: the next try finds it, and says nothing
    g_drawFn = fn.Fn();
    g_pMat = R::FindParamOffset(g_drawFn, L"RenderMaterial");
    g_pPos = R::FindParamOffset(g_drawFn, L"ScreenPosition");
    g_pSize = R::FindParamOffset(g_drawFn, L"ScreenSize");
    g_pRot = R::FindParamOffset(g_drawFn, L"Rotation");
    g_arrOff = R::FindPropertyOffset(g_miCls, L"ScalarParameterValues");
    void* const inner = R::PropertyArrayInnerStruct(g_miCls, L"ScalarParameterValues");
    if (inner) {
        g_elemSize = R::StructSize(inner);
        for (const R::StructFieldInfo& f : R::EnumerateStructFields(inner)) {
            if (f.name == L"ParameterInfo") g_infoOff = f.offset;
            if (f.name == L"ParameterValue") g_valOff = f.offset;
        }
    }
    g_opacName = ue_wrap::fname_utils::StringToFName(L"opac");
    UE_LOGI("%s: hook resolves: RenderMaterial@%d ScreenPosition@%d ScreenSize@%d Rotation@%d; ScalarParameterValues@0x%X "
            "element %d B, ParameterInfo@%d ParameterValue@%d", kTag, g_pMat, g_pPos, g_pSize, g_pRot, g_arrOff, g_elemSize,
            g_infoOff, g_valOff);
    if (g_pMat < 0 || g_pPos < 0 || g_pSize < 0 || g_pRot < 0) return false;
    g_recs.reserve(kMaxRecs);
    return UH::InstallPreHook(fn, &OnDrawPre, /*armed=*/false);
}

void SayWindows() {
    const std::vector<void*> all = Windows();
    g_m1 = true;
    for (void* w : all) {
        UE_LOGI("%s: window %ls %p key=%ls identity=%ls", kTag, R::ToString(R::NameOf(w)).c_str(), w,
                coop::element::PortableWireKey(w).c_str(), coop::element::PortableIdentity(w).c_str());
    }
    UE_LOGI("%s: MEASURE 1 d_window_C count=%zu", kTag, all.size());
}

// ---- the draws, said from Tick ----
struct Sponge {
    void* actor;
    void* dynmat;
};

std::vector<Sponge> Sponges() {
    std::vector<Sponge> out;
    OI::DrainAll();
    void* const cls = R::FindClass(L"prop_sponge_C");
    if (!cls) return out;
    OI::ForEachInstanceOfKind(cls, [](void* ctx, void* o, int32_t) {
        if (!o || !R::IsLive(o) || R::NameStartsWith(R::NameOf(o), L"Default__")) return;
        static R::InstanceOffset dynOff{L"dynmat"};
        const int32_t off = dynOff.Of(o);
        void* m = nullptr;
        if (off >= 0) std::memcpy(&m, static_cast<const uint8_t*>(o) + off, sizeof(m));
        static_cast<std::vector<Sponge>*>(ctx)->push_back(Sponge{o, m});
    }, &out);
    return out;
}

void SayRecs() {
    if (g_recs.empty()) return;
    std::vector<Rec> recs;
    recs.swap(g_recs);
    g_recs.reserve(kMaxRecs);
    const std::vector<Sponge> sponges = Sponges();
    void* const local = coop::players::Registry::Get().Local();
    for (const Rec& r : recs) {
        ++g_draws;
        const std::wstring brush = r.mat ? R::ToString(r.matName) : L"(null)";
        const std::wstring fn = r.callerFn && R::IsLive(r.callerFn) ? R::ToString(R::NameOf(r.callerFn)) : L"(none)";
        if (fn == L"dirty") ++g_fromDirty;
        float pe = 0.f;
        const bool peOk = r.opacRead && r.mat && R::IsLive(r.mat) &&
                          E::GetScalarParameterValue(r.mat, g_opacName, pe);
        if (r.opacRead) ++g_opacRead;
        const bool agrees = peOk && pe == r.opac;
        if (agrees) ++g_opacAgrees;
        UE_LOGI("%s: draw t=%llu brush=%ls by=%ls at=(%.1f,%.1f) size=(%.1f,%.1f) rot=%.1f opac_read=%d opac=%.3f engine_opac=%s%.3f "
                "scalars=%d", kTag, static_cast<unsigned long long>(r.atMs - g_startMs), brush.c_str(), fn.c_str(), r.x, r.y, r.w,
                r.h, r.rot, r.opacRead ? 1 : 0, r.opacRead ? r.opac : 0.f, peOk ? "" : "n/a ", peOk ? pe : 0.f, r.scalars);
        for (const Sponge& s : sponges) {
            if (!s.dynmat || s.dynmat != r.mat) continue;
            ++g_matched;
            const bool held = local && E::IsMainPlayerGrabbing(local, s.actor);
            const bool syncs = !g_host && coop::prop_syncer::AuthorsActorHere(s.actor);
            const bool row = g_host && coop::prop_drive_host::IsDriven(s.actor);
            const bool owned = coop::remote_prop::IsOwnedHere(s.actor);
            const int slot = coop::remote_prop::DrivingSlotOf(s.actor);
            g_held += held;
            g_syncs += syncs;
            g_hostRow += row;
            g_ownedHere += owned;
            UE_LOGI("%s: m4 the brush is the dynmat of %ls %p: held_by_local=%d client_syncs=%d host_row=%d owned_here=%d "
                    "driving_slot=%d", kTag, R::ToString(R::NameOf(s.actor)).c_str(), s.actor, held, syncs, row, owned, slot);
        }
    }
}

void ForceDirtify(void* win) {
    void* const fn = win ? R::FindFunction(R::ClassOf(win), L"dirtify") : nullptr;
    g_forcedDraws = 0;
    g_forcedRan = true;
    const size_t before = g_recs.size();
    ue_wrap::ParamFrame f(fn);
    const bool ran = f.valid() && ue_wrap::Call(win, f);
    UE_LOGI("%s: the host called dirtify: ran=%d, draws seen by the hook during it=%zu", kTag, ran ? 1 : 0, g_recs.size() - before);
    g_forcedDraws = static_cast<uint32_t>(g_recs.size() - before);
}

void Finish() {
    SayRecs();
    if (g_hookArmed) {
        UH::SetArmed(g_drawFn, &OnDrawPre, false);
        g_hookArmed = false;
    }
    char forced[160];
    if (g_host)
        std::snprintf(forced, sizeof(forced), "dirtify_forced=%s", g_forcedRan ? (g_forcedDraws ? "a splotch was seen" : "ran, no draw seen") : "not run");
    else
        std::snprintf(forced, sizeof(forced), "dirtify_forced=n/a (client)");
    UE_LOGI("%s: MEASURE 3 draws=%u from_dirty=%u opac_read=%u/%u engine_agrees=%u %s lost=%u", kTag, g_draws, g_fromDirty,
            g_opacRead, g_draws, g_opacAgrees, forced, g_lost);
    if (g_draws == 0)
        UE_LOGI("%s: MEASURE 4 no draw on rt_w in %llu s (the probe cannot throw a sponge: the rig does)", kTag,
                static_cast<unsigned long long>(kWatchMs / 1000));
    else
        UE_LOGI("%s: MEASURE 4 draws=%u brush_is_a_sponge_dynmat=%u held_by_local=%u client_syncs=%u host_row=%u owned_here=%u", kTag,
                g_draws, g_matched, g_held, g_syncs, g_hostRow, g_ownedHere);
    g_m3m4 = true;
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (!Enabled() || g_ph == Ph::Done || !session || !session->running() || !session->connected()) return;
    if (g_ph == Ph::Idle) {
        const bool host = session->role() == coop::net::Role::Host;
        if (!WorldUp(*session, host)) return;
        if (!g_hooked) {
            if (Now() < g_nextTryMs) return;
            g_nextTryMs = Now() + 1000;
            g_hooked = ResolveHook();
            if (!g_hooked && ++g_tries >= kMaxTries) {
                g_ph = Ph::Done;
                UE_LOGE("%s: the draw hook did not install in %d tries -- MEASURE 3 and 4 cannot be taken", kTag, kMaxTries);
            }
            if (!g_hooked) return;
        }
        g_host = host;
        g_startMs = Now();
        g_ph = Ph::Armed;
        UE_LOGI("%s: armed on the %s", kTag, host ? "host" : "client");
        SayWindows();
        if (!host) UE_LOGI("%s: MEASURE 2 n/a (the host measures it)", kTag);
        g_m2 = !host;
        UH::SetArmed(g_drawFn, &OnDrawPre, true);
        g_hookArmed = true;
        return;
    }
    const uint64_t t = Now() - g_startMs;
    SayRecs();
    if (g_host && !g_m2 && t >= kOrderAtMs) {
        g_m2 = true;
        const std::vector<void*> ws = Windows();
        std::string result = "UNMEASURABLE (no d_window_C)";
        if (!ws.empty()) detail::MeasureDabOrder(ws.front(), result);
        UE_LOGI("%s: MEASURE 2 %s", kTag, result.c_str());
    }
    if (g_host && !g_dirtified && t >= kDirtifyAtMs) {
        g_dirtified = true;
        const std::vector<void*> ws = Windows();
        if (ws.empty()) UE_LOGI("%s: the host has no window to dirtify", kTag);
        else ForceDirtify(ws.front());
    }
    if (!g_m3m4 && t >= kWatchMs) Finish();
    if (g_m1 && g_m2 && g_m3m4) {
        g_ph = Ph::Done;
        UE_LOGI("%s: DONE", kTag);
    }
}

}  // namespace coop::dev::window_probe
