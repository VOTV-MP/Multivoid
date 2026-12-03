// coop/props/garbage_gun_sync.cpp -- see coop/props/garbage_gun_sync.h.

#include "coop/props/garbage_gun_sync.h"

#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/engine/engine_physics.h"
#include "ue_wrap/facts/function_row.h"

#include <cmath>
#include <unordered_set>
#include <windows.h>

namespace coop::garbage_gun_sync {
namespace {

namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowGarbageShot, "garbage_gun_sync", L"prop_garbageGun_C", L"playerHandUse_LMB", Declared);
constexpr int kTagGarbageShot = 0x47415231;   // 'GAR1'
constexpr const wchar_t* kClump = L"prop_garbageClump_C";
constexpr float kReach = 600.f;
constexpr uint64_t kGapMs = 150;

coop::net::Session* g_session = nullptr;
bool g_watched = false;
std::unordered_set<void*> g_before;
uint64_t g_shotAt[coop::net::kMaxPeers] = {};

bool ClientNow() { return g_session && g_session->connected() && g_session->role() == coop::net::Role::Client; }

// Only a clump of the leaf class: a leaves or concrete clump is no gun's.
void ListClumps(std::unordered_set<void*>& out) {
    out.clear();
    for (void* o : R::FindObjectsByClass(kClump))
        if (o && R::IsLive(o) && R::ClassOf(o) && R::NameEquals(R::NameOf(R::ClassOf(o)), kClump)) out.insert(o);
}

sg::Verdict OnShotPre(const sg::Call& c) {
    if (c.tag == kTagGarbageShot && ClientNow()) ListClumps(g_before);
    return sg::Verdict::Run;
}

// CLIENT: the clump its use made goes to the host, and this copy of it goes.
void OnShotPost(const sg::Call& c) {
    if (c.tag != kTagGarbageShot || !ClientNow()) return;
    std::unordered_set<void*> now;
    ListClumps(now);
    for (void* o : now) {
        if (g_before.count(o)) continue;
        ue_wrap::FVector at{};
        if (!E::TryGetActorLocation(o, at)) continue;
        const ue_wrap::FVector v = E::GetActorVelocity(o);
        coop::net::GarbageShotPayload p{};
        p.locX = at.X;
        p.locY = at.Y;
        p.locZ = at.Z;
        p.velX = v.X;
        p.velY = v.Y;
        p.velZ = v.Z;
        const bool sent = g_session->SendReliable(coop::net::ReliableKind::GarbageShot, &p, sizeof(p));
        E::DestroyActor(o);
        UE_LOGI("garbage_gun_sync: CLIENT its garbage gun's clump at (%.0f, %.0f, %.0f) -- %s", at.X, at.Y, at.Z,
                sent ? "asked of the host" : "the send failed");
        break;
    }
    g_before.clear();
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session = session;
    if (g_watched) return;
    g_watched = true;
    if (!sg::WatchName(kRowGarbageShot, kTagGarbageShot, &OnShotPre, &OnShotPost))
        UE_LOGE("garbage_gun_sync: the watch on a garbage gun's use was refused -- a client's clump stays its own");
}

void OnGarbageShot(int senderSlot, const coop::net::GarbageShotPayload& p) {
    if (!g_session || g_session->role() != coop::net::Role::Host || senderSlot < 1 ||
        senderSlot >= static_cast<int>(coop::net::kMaxPeers))
        return;
    const float f[] = {p.locX, p.locY, p.locZ, p.velX, p.velY, p.velZ};
    for (float x : f)
        if (!std::isfinite(x) || std::fabs(x) > coop::net::kMaxCoord) return;
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(senderSlot));
    ue_wrap::FVector body{};
    const bool inReach = rp && rp->valid() && E::TryGetActorLocation(rp->GetActor(), body) &&
                         (p.locX - body.X) * (p.locX - body.X) + (p.locY - body.Y) * (p.locY - body.Y) +
                                 (p.locZ - body.Z) * (p.locZ - body.Z) <= kReach * kReach;
    const uint64_t now = ::GetTickCount64();
    if (!inReach || (g_shotAt[senderSlot] && now < g_shotAt[senderSlot] + kGapMs)) {
        UE_LOGI("garbage_gun_sync: HOST refused slot %d's clump (%s)", senderSlot, inReach ? "too soon" : "not within reach");
        return;
    }
    g_shotAt[senderSlot] = now;
    void* const cls = R::FindClass(kClump);
    const ue_wrap::FVector at{p.locX, p.locY, p.locZ};
    void* const a = cls ? E::BeginDeferredSpawn(cls, at, ue_wrap::FRotator{}) : nullptr;
    if (!a) return;
    // The gun's own spawn marks its clump convertible before it finishes.
    int32_t off = -1;
    uint8_t mask = 0;
    if (R::FindBoolProperty(R::ClassOf(a), L"canConvert", off, mask) && off >= 0) *(static_cast<uint8_t*>(a) + off) |= mask;
    if (!E::FinishDeferredSpawn(a, at, ue_wrap::FRotator{})) return;
    void* const root = E::RootComponentOf(a);
    const bool thrown = root && E::SetComponentLinearVelocity(root, p.velX, p.velY, p.velZ);
    UE_LOGI("garbage_gun_sync: HOST made slot %d's clump at (%.0f, %.0f, %.0f) (thrown=%d)", senderSlot, p.locX, p.locY, p.locZ,
            thrown ? 1 : 0);
}

}  // namespace coop::garbage_gun_sync
