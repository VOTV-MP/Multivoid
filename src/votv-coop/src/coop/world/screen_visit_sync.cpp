// coop/world/screen_visit_sync.cpp -- see coop/world/screen_visit_sync.h.
//
// 0.9.0n. tardis_C: begin play sets the event and, after `delay`, runs appear(true); appear writes `appeared` from its
// `condition`, plays the spawn sound and timeline or the despawn sound and the timeline back; the spawn sound's end turns the
// sphere on, the despawn sound's end destroys the actor. A client's copy gets a `delay` too long to end and its appear(true)
// is called here, so it stands the moment the cue is handled. shitDuende_C: its tick traces from its `eyes` to camera 0 and, once
// clear, sets `afdsfdgdgd` and fades, which destroys it.

#include "coop/world/screen_visit_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/keyed_objects.h"

#include <cmath>
#include <cstdint>
#include <cstring>

namespace coop::screen_visit_sync {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace CR = ue_wrap::class_resolve;
namespace sg = ue_wrap::script_gate;

constexpr const wchar_t* kTardis = L"tardis_C";
constexpr const wchar_t* kDuende = L"shitDuende_C";
constexpr const wchar_t* kToilet = L"basebathroomtoilet1";
constexpr float kTardisYaw = 35.01f;  // as the desk mints it
constexpr float kNoOwnWaitS = 1.0e9f;  // a client copy's `delay`: its own appear(true) never comes due

UE_FACT_FN(kRowAppear, "screen_visit_sync", L"tardis_C", L"appear", Declared);
UE_FACT_FN(kRowDuendeBegin, "screen_visit_sync", L"shitDuende_C", L"ReceiveBeginPlay", Declared);
constexpr int kTagAppear = 0x53564150;  // 'SVAP'
constexpr int kTagDuende = 0x53564442;  // 'SVDB'

N::Session* g_session = nullptr;
bool g_installed = false;
uint32_t g_leaveCues = 0;  // CLIENT: the host's leaving cues handled

bool Active() {
    static const bool off = coop::config::ResolveFlag(::coop::config_registry::rows::screen_visit_off);
    return !off;
}

bool Is(N::Role role) { return Active() && g_session && g_session->running() && g_session->role() == role; }

bool ReadBool(void* obj, const wchar_t* name) {
    int32_t off = -1;
    uint8_t mask = 0;
    return R::FindBoolProperty(R::ClassOf(obj), name, off, mask) && off >= 0 &&
           (static_cast<const uint8_t*>(obj)[off] & mask) != 0;
}

// The visitor of `cls` that stands here, or null: a TARDIS that has appeared and not begun to leave, a Duende that has not
// begun to fade. Walks the class's instances: at a cue or a join only.
void* Standing(const wchar_t* cls) {
    const bool tardis = cls == kTardis;
    for (void* o : R::FindObjectsByClass(cls)) {
        if (!o || !R::IsLive(o) || R::NameStartsWith(R::NameOf(o), L"Default__")) continue;
        if (ReadBool(o, tardis ? L"appeared" : L"afdsfdgdgd") == tardis) return o;
    }
    return nullptr;
}

bool Cue(void* visitor, uint32_t cue, N::EventCuePayload& p) {
    ue_wrap::FVector at{};
    if (!E::TryGetActorLocation(visitor, at)) return false;
    p = N::EventCuePayload{};
    p.cueId = cue;
    p.x = at.X;
    p.y = at.Y;
    p.z = at.Z;
    return true;
}

void Broadcast(void* visitor, uint32_t cue, const char* what) {
    N::EventCuePayload p{};
    if (!g_session->connected() || !Cue(visitor, cue, p)) return;
    g_session->SendReliable(N::ReliableKind::EventCue, &p, sizeof(p));
    UE_LOGI("screen_visit: the host's %s at (%.0f, %.0f, %.0f) -- sent", what, p.x, p.y, p.z);
}

// HOST: the TARDIS is about to appear or to leave.
sg::Verdict OnAppearPre(const sg::Call& c) {
    static R::ParamOffset s_condition{L"condition"};
    const int32_t off = c.object && c.locals && Is(N::Role::Host) ? s_condition.Of(c.function) : -1;
    if (off < 0) return sg::Verdict::Run;
    const bool shows = c.locals[off] != 0;
    Broadcast(c.object, shows ? kCueTardisShow : kCueTardisLeave, shows ? "TARDIS appears" : "TARDIS leaves");
    return sg::Verdict::Run;
}

// HOST: a Duende sits on the toilet.
void OnDuendePost(const sg::Call& c) {
    if (c.object && Is(N::Role::Host)) Broadcast(c.object, kCueDuende, "Duende sits on the toilet");
}

// The TARDIS's own appear(condition): true shows it, false sends it off.
bool Appear(void* tardis, bool shows) {
    ue_wrap::ParamFrame f(tardis ? R::FindDispatchFunctionCached(R::ClassOf(tardis), L"appear") : nullptr);
    return f.valid() && f.Set<bool>(L"condition", shows) && ue_wrap::Call(tardis, f);
}

// A TARDIS appears before this returns. Its begin play hands `delay` to Delay and only then appears, so a Leave handled in
// the same drain would find nothing standing and the copy would appear afterwards and stay: the wait is made too long to
// end, and appear(true) is called here.
bool Mint(const wchar_t* cls, const ue_wrap::FVector& at, const ue_wrap::FRotator& rot) {
    const bool tardis = cls == kTardis;
    const CR::Resolved r = CR::ResolveClass(cls, CR::AnyFamily(), CR::Load::Immediate);
    if (r.state != CR::ClassState::Found || !r.cls) return false;
    const int32_t delay = tardis ? R::FindPropertyOffset(r.cls, L"delay") : -1;
    if (tardis && delay < 0) return false;
    void* const a = E::BeginDeferredSpawn(r.cls, at, rot);
    if (!a) return false;
    if (tardis) std::memcpy(static_cast<uint8_t*>(a) + delay, &kNoOwnWaitS, sizeof(kNoOwnWaitS));
    return E::FinishDeferredSpawn(a, at, rot) && (!tardis || Appear(a, true));
}

bool SeatDuende() {
    void* const toilet = ue_wrap::keyed_objects::Resolve(kToilet);
    ue_wrap::FVector at{};
    ue_wrap::FRotator rot{};
    return toilet && E::TryGetActorLocation(toilet, at) && E::TryGetActorRotation(toilet, rot) && Mint(kDuende, at, rot);
}

}  // namespace

void Install(N::Session* session) {
    g_session = session;
    if (g_installed || !Active()) return;
    g_installed = true;
    const bool appear = sg::WatchName(kRowAppear, kTagAppear, &OnAppearPre, nullptr);
    const bool duende = sg::WatchName(kRowDuendeBegin, kTagDuende, nullptr, &OnDuendePost);
    if (!appear || !duende)
        UE_LOGE("screen_visit: a watch did not register (tardis=%d duende=%d) -- the clients miss that visitor", appear ? 1 : 0,
                duende ? 1 : 0);
}

bool OnCue(const N::EventCuePayload& p) {
    if (p.cueId != kCueTardisShow && p.cueId != kCueTardisLeave && p.cueId != kCueDuende) return false;
    if (!Is(N::Role::Client)) return true;
    if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
        UE_LOGW("screen_visit: a malformed cue %u dropped", p.cueId);
        return true;
    }
    if (p.cueId == kCueTardisLeave) {
        ++g_leaveCues;
        void* const t = Standing(kTardis);
        UE_LOGI("screen_visit: the host's TARDIS leaves -- the one here leaves (stood=%d ran=%d)", t ? 1 : 0,
                Appear(t, false) ? 1 : 0);
    } else if (p.cueId == kCueTardisShow) {
        const bool ok = Standing(kTardis) ||
                        Mint(kTardis, ue_wrap::FVector{p.x, p.y, p.z}, ue_wrap::FRotator{0.f, kTardisYaw, 0.f});
        UE_LOGI("screen_visit: the host's TARDIS appears -- one stands here (ok=%d)", ok ? 1 : 0);
    } else {
        const bool ok = Standing(kDuende) || SeatDuende();
        UE_LOGI("screen_visit: the host's Duende sits on the toilet -- one sits here (ok=%d)", ok ? 1 : 0);
    }
    return true;
}

uint32_t LeaveCues() { return g_leaveCues; }

void SendJoin(int slot) {
    if (!Is(N::Role::Host)) return;
    const struct {
        const wchar_t* cls;
        uint32_t cue;
    } kVisitors[] = {{kTardis, kCueTardisShow}, {kDuende, kCueDuende}};
    for (const auto& v : kVisitors) {
        void* const o = Standing(v.cls);
        N::EventCuePayload p{};
        if (!o || !Cue(o, v.cue, p)) continue;
        g_session->SendReliableToSlot(slot, N::ReliableKind::EventCue, &p, sizeof(p));
        UE_LOGI("screen_visit: slot %d's world is ready -- the standing %ls sent to it", slot, v.cls);
    }
}

}  // namespace coop::screen_visit_sync
