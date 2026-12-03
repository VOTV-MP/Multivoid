// coop/interactables/woodchipper_chip_sync.cpp -- see coop/interactables/woodchipper_chip_sync.h.
//
// 0.9.0n. woodchipper_C::chippingSnd(active): on, woodchipper_chiploop activates and timeline_0 plays; off, the timeline
// reverses (its end deactivates the loop). timeline_0 writes power2, which chip (a self-repeating latent loop) multiplies
// by power for the blades' material animation.

#include "coop/interactables/woodchipper_chip_sync.h"

#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <cmath>
#include <cstdint>

namespace coop::woodchipper_chip_sync {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowChipping, "woodchipper_chip_sync", L"woodchipper_C", L"chippingSnd", Declared);
constexpr int kTag = 0x57434301;  // 'WCC'
constexpr float kNearCm = 150.f;  // the copy at the cue's place

N::Session* g_session = nullptr;
bool g_watched = false, g_settled = false, g_applying = false;
uint32_t g_sent = 0, g_shown = 0;

bool IsHost() { return g_session && g_session->running() && g_session->role() == N::Role::Host; }

void OnChippingPost(const sg::Call& call) {
    if (g_applying || !IsHost() || !g_session->connected() || !call.object || !call.locals || !call.function) return;
    int32_t off = -1;
    uint8_t mask = 0;
    if (!R::FindBoolProperty(call.function, L"active", off, mask)) return;
    const bool on = (call.locals[off] & mask) != 0;
    ue_wrap::FVector at{};
    if (!E::TryGetActorLocation(call.object, at)) return;
    N::EventCuePayload p{};
    p.cueId = on ? kCueChipOn : kCueChipOff;
    p.x = at.X;
    p.y = at.Y;
    p.z = at.Z;
    if (g_session->SendReliable(N::ReliableKind::EventCue, &p, sizeof(p))) ++g_sent;
}

void* ChipperAt(float x, float y, float z) {
    void* best = nullptr;
    float bestD = kNearCm * kNearCm;
    for (void* o : R::FindObjectsByClass(L"woodchipper_C")) {
        ue_wrap::FVector at{};
        if (!o || !R::IsLive(o) || R::NameStartsWith(R::NameOf(o), L"Default__") || !E::TryGetActorLocation(o, at)) continue;
        const float d = (at.X - x) * (at.X - x) + (at.Y - y) * (at.Y - y) + (at.Z - z) * (at.Z - z);
        if (d < bestD) {
            bestD = d;
            best = o;
        }
    }
    return best;
}

}  // namespace

void Install(N::Session* session) {
    g_session = session;
    if (g_watched) return;
    g_watched = true;
    if (!sg::WatchName(kRowChipping, kTag, nullptr, &OnChippingPost))
        UE_LOGE("woodchipper_chip_sync: the watch on the woodchipper's chippingSnd was refused");
}

void Tick() {
    if (!g_watched || g_settled) return;
    sg::ResolvePendingNames();
    if (!sg::NameWatchSettled(kRowChipping, kTag)) return;
    g_settled = true;
    if (sg::NameWatchLive(kRowChipping, kTag)) UE_LOGI("woodchipper_chip_sync: the watch on the chipper's chippingSnd is live");
    else UE_LOGE("woodchipper_chip_sync: the chippingSnd watch is not live -- a client sees and hears no chipping");
}

bool OnCue(const N::EventCuePayload& p) {
    if (p.cueId != kCueChipOn && p.cueId != kCueChipOff) return false;
    if (!g_session || g_session->role() != N::Role::Client) return true;
    if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) return true;
    void* const chipper = ChipperAt(p.x, p.y, p.z);
    if (!chipper) {
        UE_LOGW("woodchipper_chip_sync: CLIENT no woodchipper at (%.0f,%.0f,%.0f) to chip", p.x, p.y, p.z);
        return true;
    }
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(chipper), L"chippingSnd"));
    g_applying = true;
    const bool ran = f.valid() && f.Set<bool>(L"active", p.cueId == kCueChipOn) && ue_wrap::Call(chipper, f);
    g_applying = false;
    if (ran) ++g_shown;
    if (g_shown <= 4 || !ran)
        UE_LOGI("woodchipper_chip_sync: CLIENT the host's chipper %s chipping (ran=%d)", p.cueId == kCueChipOn ? "starts" : "stops",
                ran ? 1 : 0);
    return true;
}

void OnDisconnect() {
    if (g_sent || g_shown) UE_LOGI("woodchipper_chip_sync: session end -- chipping cues sent %u, shown %u", g_sent, g_shown);
    g_sent = g_shown = 0;
}

}  // namespace coop::woodchipper_chip_sync
