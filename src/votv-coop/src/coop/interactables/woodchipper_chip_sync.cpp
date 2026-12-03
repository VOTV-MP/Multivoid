// coop/interactables/woodchipper_chip_sync.cpp -- see coop/interactables/woodchipper_chip_sync.h.
//
// 0.9.0n. woodchipper_C::chippingSnd(active): on, woodchipper_chiploop activates and timeline_0 plays; off, the timeline
// reverses (its end deactivates the loop). timeline_0 writes power2, which chip (a self-repeating latent loop) multiplies
// by power for the blades' material animation. checkActive calls it too, with `chipping && active`, which is also what a
// joiner is told: a chipper that is chipping now.

#include "coop/interactables/woodchipper_chip_sync.h"

#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "ue_wrap/actors/woodchipper.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/facts/function_row.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace coop::woodchipper_chip_sync {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace W  = ue_wrap::woodchipper;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowChipping, "woodchipper_chip_sync", L"woodchipper_C", L"chippingSnd", Declared);
constexpr int kTag = 0x57434301;  // 'WCC'
constexpr float kNearCm = 150.f;  // the copy at the cue's place
constexpr size_t kMaxOwed = 8;    // cues waiting for a copy: a world holds a few chippers

N::Session* g_session = nullptr;
bool g_watched = false, g_settled = false, g_applying = false;
uint32_t g_sent = 0, g_shown = 0, g_joined = 0;

// CLIENT: a cue whose chipper has no copy here yet, which a joiner's cue is while the prop snapshot it rides behind is
// still being applied. The newest per place waits; a world change or the session's end drops them.
struct Owed {
    float at[3];
    bool on;
    uint32_t world;
};
std::vector<Owed> g_owed;

bool IsHost() { return g_session && g_session->running() && g_session->role() == N::Role::Host; }
bool IsClient() { return g_session && g_session->running() && g_session->role() == N::Role::Client; }

void SendCue(bool on, const ue_wrap::FVector& at, int slot) {
    N::EventCuePayload p{};
    p.cueId = on ? kCueChipOn : kCueChipOff;
    p.x = at.X;
    p.y = at.Y;
    p.z = at.Z;
    const bool ok = slot < 0 ? g_session->SendReliable(N::ReliableKind::EventCue, &p, sizeof(p))
                             : g_session->SendReliableToSlot(slot, N::ReliableKind::EventCue, &p, sizeof(p));
    if (ok) ++g_sent;
}

void OnChippingPost(const sg::Call& call) {
    if (g_applying || !IsHost() || !g_session->connected() || !call.object || !call.locals || !call.function) return;
    int32_t off = -1;
    uint8_t mask = 0;
    if (!R::FindBoolProperty(call.function, L"active", off, mask)) return;
    const bool on = (call.locals[off] & mask) != 0;
    ue_wrap::FVector at{};
    if (!E::TryGetActorLocation(call.object, at)) return;
    SendCue(on, at, -1);
}

struct Nearest {
    float x, y, z;
    float bestD;
    void* best;
};

// The copy nearest the cue's place, within kNearCm.
void* ChipperAt(float x, float y, float z) {
    Nearest n{x, y, z, kNearCm * kNearCm, nullptr};
    W::ForEachChipper([](void* ctx, void* o) {
        Nearest& q = *static_cast<Nearest*>(ctx);
        ue_wrap::FVector at{};
        if (!E::TryGetActorLocation(o, at)) return;
        const float d = (at.X - q.x) * (at.X - q.x) + (at.Y - q.y) * (at.Y - q.y) + (at.Z - q.z) * (at.Z - q.z);
        if (d < q.bestD) {
            q.bestD = d;
            q.best = o;
        }
    }, &n);
    return n.best;
}

// CLIENT: the chipper's own chippingSnd, run on the copy at the place. False while there is no copy there.
bool Run(const float at[3], bool on) {
    void* const chipper = ChipperAt(at[0], at[1], at[2]);
    if (!chipper) return false;
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(chipper), L"chippingSnd"));
    g_applying = true;
    const bool ran = f.valid() && f.Set<bool>(L"active", on) && ue_wrap::Call(chipper, f);
    g_applying = false;
    if (ran) ++g_shown;
    if (g_shown <= 4 || !ran)
        UE_LOGI("woodchipper_chip_sync: CLIENT the host's chipper %s chipping (ran=%d)", on ? "starts" : "stops", ran ? 1 : 0);
    return true;
}

void Owe(const float at[3], bool on) {
    const uint32_t world = ue_wrap::world_identity::Generation();
    for (Owed& o : g_owed) {
        const float dx = o.at[0] - at[0], dy = o.at[1] - at[1], dz = o.at[2] - at[2];
        if (dx * dx + dy * dy + dz * dz <= kNearCm * kNearCm) {
            o = Owed{{at[0], at[1], at[2]}, on, world};
            return;
        }
    }
    if (g_owed.size() >= kMaxOwed) {
        UE_LOGW("woodchipper_chip_sync: CLIENT %zu chipping cues wait for a copy -- one at (%.0f,%.0f,%.0f) is dropped", kMaxOwed,
                at[0], at[1], at[2]);
        return;
    }
    g_owed.push_back(Owed{{at[0], at[1], at[2]}, on, world});
}

// A chipper that is chipping, as checkActive's own `chipping && active`.
bool IsChipping(void* chipper) {
    float fuel = 0.f;
    bool active = false;
    int32_t off = -1;
    uint8_t mask = 0;
    return W::Read(chipper, fuel, active) && active && R::FindBoolProperty(R::ClassOf(chipper), L"chipping", off, mask) &&
           off >= 0 && mask != 0 && (static_cast<const uint8_t*>(chipper)[off] & mask) != 0;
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
    if (!g_owed.empty() && IsClient()) {
        const uint32_t world = ue_wrap::world_identity::Generation();
        for (size_t i = 0; i < g_owed.size();) {
            const Owed o = g_owed[i];
            if (o.world != world || Run(o.at, o.on)) g_owed.erase(g_owed.begin() + static_cast<std::ptrdiff_t>(i));
            else ++i;
        }
    }
    if (!g_watched || g_settled) return;
    sg::ResolvePendingNames();
    if (!sg::NameWatchSettled(kRowChipping, kTag)) return;
    g_settled = true;
    if (sg::NameWatchLive(kRowChipping, kTag)) UE_LOGI("woodchipper_chip_sync: the watch on the chipper's chippingSnd is live");
    else UE_LOGE("woodchipper_chip_sync: the chippingSnd watch is not live -- a client sees and hears no chipping");
}

bool OnCue(const N::EventCuePayload& p) {
    if (p.cueId != kCueChipOn && p.cueId != kCueChipOff) return false;
    if (!IsClient()) return true;
    if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) return true;
    const float at[3] = {p.x, p.y, p.z};
    if (!Run(at, p.cueId == kCueChipOn)) Owe(at, p.cueId == kCueChipOn);
    return true;
}

void SendJoin(int slot) {
    if (!IsHost() || slot <= 0) return;
    struct Ctx {
        int slot;
        uint32_t sent;
    } ctx{slot, 0};
    W::ForEachChipper([](void* c, void* o) {
        Ctx& x = *static_cast<Ctx*>(c);
        ue_wrap::FVector at{};
        if (!IsChipping(o) || !E::TryGetActorLocation(o, at)) return;
        SendCue(true, at, x.slot);
        ++x.sent;
    }, &ctx);
    g_joined += ctx.sent;
    if (ctx.sent) UE_LOGI("woodchipper_chip_sync: HOST slot %d's world is ready -- %u chipper(s) chipping, sent to it", slot, ctx.sent);
}

void OnDisconnect() {
    if (g_sent || g_shown || g_joined)
        UE_LOGI("woodchipper_chip_sync: session end -- chipping cues sent %u (%u to joiners), shown %u", g_sent, g_joined, g_shown);
    g_sent = g_shown = g_joined = 0;
    g_owed.clear();
}

}  // namespace coop::woodchipper_chip_sync
