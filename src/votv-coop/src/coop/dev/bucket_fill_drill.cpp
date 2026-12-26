// coop/dev/bucket_fill_drill.cpp -- see coop/dev/bucket_fill_drill.h.

#include "coop/dev/bucket_fill_drill.h"

#include "coffee_drill_detail.h"  // co-located private header: SpawnProp

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster.h"
#include "coop/props/prop_snapshot.h"
#include "coop/save/join_window_baseline.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/actors/bucket.h"
#include "ue_wrap/actors/player_grab.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace coop::dev::bucket_fill_drill {
namespace {

namespace B  = ue_wrap::bucket;
namespace DM = coop::dev::drill_marker;
namespace E  = ue_wrap::engine;
namespace OI = ue_wrap::object_index;
namespace R  = ue_wrap::reflection;
namespace RV = coop::rig_verdict;

constexpr uint64_t kBoundMs = 60000;   // a wait that ends on no event says INVALID after this
constexpr uint64_t kStandMs = 1500;    // the client's body stands over the water this long before it grips, so its pose has crossed
constexpr uint64_t kDipMs = 4000;      // the bucket is held in the water
constexpr uint64_t kLiftMs = 3000;     // and then above it, where nothing fills it
constexpr float kKeptCm = 5.f;         // water a copy still holds
constexpr float kDipCm = 25.f;         // the bucket's origin this far under the surface
constexpr float kLiftCm = 60.f;        // and this far above it once lifted
constexpr float kBodyCm = 120.f;       // the client's body this far above the surface

enum class St { Start, Named, Stand, Dip, Lift, Done };
St g_st = St::Start;
uint64_t g_at = 0;
uint32_t g_markBase = 0;
bool g_enabled = false;
float g_most = 0.f;               // CLIENT: the most water its copy showed in the dip
uint32_t g_eid = 0;
ue_wrap::CachedObjRef g_bucket;   // HOST: the bucket it stood
ue_wrap::FVector g_water{};       // the point on the water's surface, over the middle of its box

uint64_t Now() { return ::GetTickCount64(); }

void Go(St s) {
    g_st = s;
    g_at = Now();
}

void Verdict(RV::Outcome o, const char* why) {
    RV::Say("bucket_fill", o, "%s", why);
    Go(St::Done);
}

bool Late(const char* why) {
    if (Now() - g_at <= kBoundMs) return false;
    Verdict(RV::Outcome::Invalid, why);
    return true;
}

bool On() {
    static const bool on = coop::config::ResolveFlag(::coop::config_registry::rows::bucket_fill_drill);
    return on;
}

struct Nearest {
    ue_wrap::FVector from;
    float best = 1e30f;
    ue_wrap::FVector at{};
};

void OnWater(void* ctx, void* vol, int32_t) {
    Nearest& n = *static_cast<Nearest*>(ctx);
    if (!vol || !R::IsLive(vol) || R::NameStartsWith(R::NameOf(vol), L"Default__")) return;
    void* const cls = R::ClassOf(vol);
    int32_t frozenOff = -1;
    uint8_t frozenMask = 0;
    const int32_t boxOff = R::FindPropertyOffset(cls, L"Box"), depthOff = R::FindPropertyOffset(cls, L"depth_w");
    if (boxOff < 0 || depthOff < 0 || !R::FindBoolProperty(cls, L"frozen", frozenOff, frozenMask)) return;
    const char* const p = static_cast<const char*>(vol);
    void* box = nullptr;
    float surface = 0.f;
    std::memcpy(&box, p + boxOff, sizeof(box));
    std::memcpy(&surface, p + depthOff, sizeof(surface));
    ue_wrap::FVector at{};
    if (!box || !E::TryGetComponentLocation(box, at)) return;
    const float d = std::hypot(at.X - n.from.X, at.Y - n.from.Y, surface - n.from.Z);
    const bool frozen = (p[frozenOff] & frozenMask) != 0;
    if (d < 3000.f)
        UE_LOGI("[BUCKET-FILL] water %ls at (%.0f,%.0f), surface %.0f, frozen %d, %.0f cm from the bucket", R::ClassNameOf(vol).c_str(),
                at.X, at.Y, surface, frozen ? 1 : 0, d);
    if (frozen || d >= n.best) return;
    n.best = d;
    n.at = {at.X, at.Y, surface};
}

// The unfrozen water nearest `from`, by its surface over the middle of its box. False when this world holds none.
bool NearestWater(const ue_wrap::FVector& from) {
    static Nearest n;
    n = Nearest{from};
    OI::ForEachClass([](void*, void* cls, void*) {
        for (void* c = cls; c; c = R::SuperStructOf(c))
            if (R::NameEquals(R::NameOf(c), L"waterVolume_C")) {
                OI::ForEachInstance(cls, &OnWater, &n);
                return;
            }
    }, nullptr);
    g_water = n.at;
    return n.best < 1e30f;
}

float Water(void* bucket) {
    B::Plain p;
    return bucket && B::ReadPlain(bucket, p) && std::isfinite(p.height) ? p.height : -1.f;
}

uint32_t Markers() { return DM::Count(DM::Tag::kBucketFill) - g_markBase; }
uint32_t Token() { return DM::Last(DM::Tag::kBucketFill); }

void HostTick(coop::net::Session& s) {
    void* const me = coop::players::Registry::Get().Local();
    switch (g_st) {
    case St::Start: {
        if (!s.IsSlotWorldReady(1) || !coop::prop_snapshot::IsBracketClosed(1) || coop::join_window_baseline::IsLateWindowOpen(1)) return;
        ue_wrap::FVector at{};
        if (!me || !E::TryGetActorLocation(me, at)) return;
        const ue_wrap::FVector f = E::GetActorForwardVector(me);
        g_bucket.Set(coop::dev::coffee_drill::detail::SpawnProp(L"prop_bucket_C", {at.X + f.X * 120.f, at.Y + f.Y * 120.f, at.Z}, nullptr));
        if (!g_bucket.Get()) return Verdict(RV::Outcome::Invalid, "the bucket did not spawn");
        Go(St::Named);
        return;
    }
    case St::Named: {
        if (g_eid) {
            void* const b = g_bucket.Get();
            if (!b) return Verdict(RV::Outcome::Invalid, "the host's bucket left its world");
            if (Markers() == 0) {
                Late("the client never said what its bucket holds");
                return;
            }
            const float client = static_cast<float>(Token() >> 8), here = Water(b);
            const bool filled = (Token() & 1u) != 0;
            UE_LOGI("[BUCKET-FILL] the client's copy filled %d and holds %.0f out of the water; the host's holds %.1f", filled ? 1 : 0,
                    client, here);
            if (!filled) return Verdict(RV::Outcome::Fail, "the client's bucket took no water where it was dipped");
            if (here < kKeptCm) return Verdict(RV::Outcome::Fail, "the host's bucket took no water");
            if (client < kKeptCm) return Verdict(RV::Outcome::Fail, "the client's bucket lost its water");
            return Verdict(RV::Outcome::Pass, "a client's carried bucket keeps the water it took, on both peers");
        }
        const coop::element::ElementId e = coop::element::Registry::Get().EidForActor(g_bucket.Get());
        if (e == coop::element::kInvalidId) {
            Late("the bucket took no element id");
            return;
        }
        g_eid = static_cast<uint32_t>(e);
        DM::Send(s, DM::Tag::kBucketFill, g_eid);
        UE_LOGI("[BUCKET-FILL] the host stood bucket eid %u, holding %.1f", g_eid, Water(g_bucket.Get()));
        g_at = Now();
        return;
    }
    default:
        return;
    }
}

void ClientTick(coop::net::Session& s) {
    void* const me = coop::players::Registry::Get().Local();
    if (!me || !R::IsLive(me)) return;
    void* const b = g_eid ? coop::element::LivePropActor(static_cast<coop::element::ElementId>(g_eid)) : nullptr;
    if (g_st == St::Dip || g_st == St::Lift) {
        if (!b) return Verdict(RV::Outcome::Invalid, "the client's bucket left its world");
        const float z = g_st == St::Dip ? g_water.Z - kDipCm : g_water.Z + kLiftCm;
        E::SetActorLocation(me, {g_water.X, g_water.Y, g_water.Z + kBodyCm});
        E::SetActorLocationAndRotation(b, {g_water.X, g_water.Y, z}, {});
    }
    switch (g_st) {
    case St::Start:
        if (!coop::net_pump::HasAnnouncedWorldReady() || coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle ||
            Markers() == 0)
            return;
        g_eid = Token();
        Go(St::Named);
        return;
    case St::Named: {
        ue_wrap::FVector at{};
        if (!b || !E::TryGetActorLocation(b, at)) {
            Late("no copy of the bucket on the client");
            return;
        }
        if (!NearestWater(at)) return Verdict(RV::Outcome::Invalid, "no unfrozen water in this world");
        UE_LOGI("[BUCKET-FILL] the client dips at (%.0f,%.0f,%.0f)", g_water.X, g_water.Y, g_water.Z);
        Go(St::Stand);
        return;
    }
    case St::Stand:
        E::SetActorLocation(me, {g_water.X, g_water.Y, g_water.Z + kBodyCm});
        if (Now() - g_at < kStandMs) return;
        if (!b || !ue_wrap::player_grab::PickUpIntoHand(me, b))
            return Verdict(RV::Outcome::Invalid, "the client could not grip its bucket");
        Go(St::Dip);
        return;
    case St::Dip:
        g_most = (std::max)(g_most, Water(b));
        if (Now() - g_at < kDipMs) return;
        UE_LOGI("[BUCKET-FILL] in the water the client's copy showed %.1f at most, %.1f now", g_most, Water(b));
        Go(St::Lift);
        return;
    case St::Lift: {
        if (Now() - g_at < kLiftMs) return;
        const float left = (std::max)(Water(b), 0.f);
        DM::Send(s, DM::Tag::kBucketFill, (static_cast<uint32_t>(left) << 8) | (g_most >= kKeptCm ? 1u : 0u));
        UE_LOGI("[BUCKET-FILL] out of the water the client's copy holds %.1f", left);
        Go(St::Done);
        return;
    }
    case St::Done:
        return;
    }
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (!session || !On()) return;
    if (!g_enabled) {
        g_enabled = true;
        DM::Enable();
        g_markBase = DM::Count(DM::Tag::kBucketFill);
        g_at = Now();
    }
    if (coop::roster::LocalIsHost()) HostTick(*session);
    else ClientTick(*session);
}

void OnDisconnect() {
    if (!On()) return;
    g_enabled = false;
    g_st = St::Start;
    g_eid = 0;
    g_most = 0.f;
    g_bucket.Set(nullptr);
}

}  // namespace coop::dev::bucket_fill_drill
