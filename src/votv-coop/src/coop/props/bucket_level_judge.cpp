// coop/props/bucket_level_judge.cpp -- see coop/props/bucket_level_judge.h.

#include "coop/props/bucket_level_judge.h"

#include "coop/element/registry.h"
#include "coop/net/intent_bucket.h"
#include "coop/net/protocol.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "bucket_internal.h"  // co-located private header (src tree, not include/)
#include "coop/props/bucket_own_water.h"
#include "coop/props/bucket_sync.h"
#include "coop/props/prop_drive_host.h"
#include "coop/props/remote_prop.h"
#include "ue_wrap/actors/bucket.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/world/world_instances.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

namespace coop::bucket_level_judge {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace B  = ue_wrap::bucket;
namespace OI = ue_wrap::object_index;
namespace EL = coop::element;
namespace E  = ue_wrap::engine;

uint64_t Now() { return ::GetTickCount64(); }

// A difference from the host's water this small asks for no change (cm).
constexpr float kEps = 0.5f;
constexpr float kFillReachCm = 300.f;
// The host's copy of a carried bucket is the copy in the sender's hand mirror, which stands where the puppet's hand is, not
// where the sender's own view holds it: the water it must stand in is widened by this much, and the surface raised by it.
constexpr float kWaterSlackCm = 40.f;
// A sender's asks: one is open per bucket and the next goes 100 ms after it at the soonest.
constexpr N::IntentBudget kBudget{12.f, 12.f};
constexpr uint64_t kSayEveryMs = 5000;

N::IntentBucket g_budget[N::kMaxPeers];

struct Counts {
    uint64_t rises = 0, falls = 0, refused = 0, overBudget = 0;
};
Counts g_counts;

// A line said at most once per kSayEveryMs, with how many it stands for.
struct Tally {
    uint64_t saidAt = 0;
    unsigned since = 0;
    bool Due(uint64_t now) {
        ++since;
        return !saidAt || now - saidAt >= kSayEveryMs;
    }
    unsigned Take(uint64_t now) {
        const unsigned n = since;
        saidAt = now;
        since = 0;
        return n;
    }
};
Tally g_refusedSaid, g_overSaid;

void* ObjField(void* obj, const wchar_t* name) {
    const int32_t off = obj ? R::FindPropertyOffset(R::ClassOf(obj), name) : -1;
    void* v = nullptr;
    if (off >= 0) std::memcpy(&v, static_cast<const char*>(obj) + off, sizeof(v));
    return v && R::IsLive(v) ? v : nullptr;
}

// Every loaded class that is waterVolume_C or descends from it, by name: the dirty, black and blood water, an aquarium's, a
// basement flood's and a spawned one are its subclasses, and the game's float list fills a bucket in any of them. Classes
// load lazily, so the names are taken again at most every 10 s.
const std::vector<std::wstring>& WaterClasses() {
    static std::vector<std::wstring> names;
    static uint64_t takenAt = 0;
    const uint64_t now = Now();
    if (takenAt && now < takenAt + 10000) return names;
    takenAt = now;
    names.clear();
    OI::ForEachClass([](void* ctx, void* cls, void*) {
        for (void* c = cls; c; c = R::SuperStructOf(c))
            if (R::NameEquals(R::NameOf(c), L"waterVolume_C")) {
                static_cast<std::vector<std::wstring>*>(ctx)->push_back(R::ToString(R::NameOf(cls)));
                return;
            }
    }, &names);
    return names;
}

// The surface of the water `bottom` stands in: a water volume (waterVolume_C or a subclass, not frozen) whose box holds it
// (widened by `slack`), and that water's own `depth_w`, the world height the game's float list fills a bucket to
// (prop_bucket_C's tick: the list's depth less its bottom point). False when no water volume holds it.
bool WaterSurfaceAt(const ue_wrap::FVector& bottom, float slack, float& surface) {
    static void* found[64];
    for (const std::wstring& cls : WaterClasses()) {
        const int n = ue_wrap::world_instances::Find(cls.c_str(), found, 64);
        for (int i = 0; i < n; ++i) {
            void* const vol = found[i];
            int32_t frozenOff = -1;
            uint8_t frozenMask = 0;
            if (R::FindBoolProperty(R::ClassOf(vol), L"frozen", frozenOff, frozenMask) &&
                (static_cast<const uint8_t*>(vol)[frozenOff] & frozenMask) != 0)
                continue;   // ice: the game's own fill (getFromWater) skips a frozen volume
            void* const box = ObjField(vol, L"Box");
            const int32_t extOff = box ? R::FindPropertyOffset(R::ClassOf(box), L"BoxExtent") : -1;
            const int32_t depthOff = vol ? R::FindPropertyOffset(R::ClassOf(vol), L"depth_w") : -1;
            ue_wrap::FVector at{}, scale{};
            ue_wrap::FRotator rot{};
            if (extOff < 0 || depthOff < 0 || !E::TryGetComponentLocation(box, at) ||
                !E::TryGetComponentWorldRotation(box, rot) || !E::TryGetComponentWorldScale(box, scale))
                continue;
            ue_wrap::FVector ext{};
            std::memcpy(&ext, static_cast<const char*>(box) + extOff, sizeof(ext));
            // The bottom point in the box's own axes (yaw only: a water volume is not tilted).
            const float yaw = rot.Yaw * 0.0174532925f;
            const float dx = bottom.X - at.X, dy = bottom.Y - at.Y, dz = bottom.Z - at.Z;
            const float lx = dx * std::cos(yaw) + dy * std::sin(yaw), ly = -dx * std::sin(yaw) + dy * std::cos(yaw);
            if (std::fabs(lx) > std::fabs(ext.X * scale.X) + slack ||
                std::fabs(ly) > std::fabs(ext.Y * scale.Y) + slack ||
                std::fabs(dz) > std::fabs(ext.Z * scale.Z) + slack)
                continue;
            std::memcpy(&surface, static_cast<const char*>(vol) + depthOff, sizeof(surface));
            if (std::isfinite(surface)) return true;
        }
    }
    return false;
}

// The most water the host's copy of `bucket` can hold where it stands, by the game's own fill rule: upright, in a water
// volume, up to that water's surface less its bottom point (calcPoints sets it from the copy's pose), and never past its
// own maxHeight. False, with `why`, when it is not upright in water.
bool FillCeiling(void* bucket, float maxHeight, float& ceiling, const char*& why) {
    ue_wrap::FRotator rot{};
    if (!E::TryGetActorRotation(bucket, rot)) { why = "its pose did not read"; return false; }
    const float upZ = std::cos(rot.Pitch * 0.0174532925f) * std::cos(rot.Roll * 0.0174532925f);
    if (!(upZ > 0.f)) { why = "it is not upright"; return false; }
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(bucket), L"calcPoints"));
    const int32_t botOff = R::FindPropertyOffset(R::ClassOf(bucket), L"bottomPoint");
    if (!f.valid() || botOff < 0 || !ue_wrap::Call(bucket, f)) { why = "its bottom point did not read"; return false; }
    ue_wrap::FVector bottom{};
    std::memcpy(&bottom, static_cast<const char*>(bucket) + botOff, sizeof(bottom));
    float surface = 0.f;
    if (!WaterSurfaceAt(bottom, kWaterSlackCm, surface)) { why = "it stands in no water here"; return false; }
    ceiling = (std::min)(surface + kWaterSlackCm - bottom.Z, maxHeight);
    if (!(ceiling > 0.f)) { why = "its bottom is above the water here"; return false; }
    return true;
}

// The level a rise to `level` is granted at, or false with `why`. The sender carries the bucket, so its body is beside the
// host's copy of it.
bool JudgeRise(int slot, void* bucket, const B::Plain& now, float level, float& want, const char*& why) {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(slot));
    void* const body = rp && rp->valid() ? rp->GetActor() : nullptr;
    ue_wrap::FVector at{}, by{};
    if (!body || !R::IsLive(body) || !E::TryGetActorLocation(bucket, at) || !E::TryGetActorLocation(body, by)) {
        why = "its body or the bucket did not read";
        return false;
    }
    const float dx = at.X - by.X, dy = at.Y - by.Y, dz = at.Z - by.Z;
    if (dx * dx + dy * dy + dz * dz > kFillReachCm * kFillReachCm) {
        why = "its body is out of reach of the bucket";
        return false;
    }
    float ceiling = 0.f;
    if (!FillCeiling(bucket, now.maxHeight, ceiling, why)) return false;
    want = (std::min)(level, ceiling);
    if (!(want > now.height + kEps)) {
        why = "no rise past the host's own water";
        return false;
    }
    return true;
}

// The refusal line, with where the host's copy and the sender's body and hand stand, so it says which copy was judged.
void SayRefused(int slot, uint32_t eid, void* bucket, float level, float hostLevel, const char* why) {
    ++g_counts.refused;
    const uint64_t t = Now();
    if (!g_refusedSaid.Due(t)) return;
    ue_wrap::FVector at{}, by{}, h{};
    E::TryGetActorLocation(bucket, at);
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(slot));
    void* const body = rp && rp->valid() ? rp->GetActor() : nullptr;
    if (body && R::IsLive(body)) E::TryGetActorLocation(body, by);
    void* const hand = coop::hand_item::MirrorActorForSlot(static_cast<uint8_t>(slot));
    const bool haveHand = hand && R::IsLive(hand) && E::TryGetActorLocation(hand, h);
    UE_LOGW("bucket_level: slot %d's level %.1f for eid %u refused (%s) -- the host's %.1f sent back; its copy %ls at "
            "(%.0f,%.0f,%.0f), the body at (%.0f,%.0f,%.0f), the hand mirror %ls at (%.0f,%.0f,%.0f); %u refused since "
            "the last line", slot, level, eid, why, hostLevel, R::ClassNameOf(bucket).c_str(), at.X, at.Y, at.Z, by.X,
            by.Y, by.Z, haveHand ? R::ClassNameOf(hand).c_str() : L"(none)", h.X, h.Y, h.Z, g_refusedSaid.Take(t));
}

// Writes `want` on the host's copy, repaints it and marks its row.
void WriteLevel(void* bucket, uint32_t eid, const B::Plain& now, float want) {
    B::WritePlain(bucket, want, now.soap, now.alcoholP, now.alcohol, now.alcReady);
    coop::bucket_sync::detail::LowerDrawn(bucket, want, now.height);   // the host's copy may tick again, once set down
    B::CallUpd(bucket);   // a copy in a client's hand has no tick here to repaint the water written
    // upd turns the bucket's Sphere collision on once it holds water, and the sphere's first overlap -- its own mesh -- runs
    // the game's splash, 1 to 2 cm off a bucket over 10 cm. In the game the bucket's tick fills it back to the surface the
    // next frame, as it stands in water; this copy has no tick, so the level written is put back once.
    B::Plain after;
    if (B::ReadPlain(bucket, after) && after.height < want - kEps) {
        B::WritePlain(bucket, want, after.soap, after.alcoholP, after.alcohol, after.alcReady);
        UE_LOGI("bucket_level: bucket eid %u splashed %.1f -> %.1f as its water was written -- %.1f put back, as its own "
                "tick would", eid, want, after.height, want);
    }
    coop::bucket_sync::MarkDirty(bucket);
}

}  // namespace

void OnAsk(int senderSlot, uint32_t eid, float level) {
    if (senderSlot <= 0 || senderSlot >= static_cast<int>(N::kMaxPeers) || !eid) return;
    // The sender's budget first, before anything is read: past it an ask costs no work and gets no answer.
    const uint64_t t = Now();
    if (!g_budget[senderSlot].Take(kBudget, t)) {
        ++g_counts.overBudget;
        if (g_overSaid.Due(t))
            UE_LOGW("bucket_level: slot %d's level asks are over its budget -- %u dropped since the last line", senderSlot,
                    g_overSaid.Take(t));
        return;
    }
    void* const bucket = EL::LiveActorOfType(static_cast<EL::ElementId>(eid), EL::ElementType::Prop);
    B::Plain now;
    if (!bucket || B::KindOf(bucket) != B::Kind::Plain || !B::ReadPlain(bucket, now)) {
        ++g_counts.refused;
        if (g_refusedSaid.Due(t))
            UE_LOGW("bucket_level: slot %d's level for eid %u refused (no water bucket stands there); %u refused since the "
                    "last line", senderSlot, eid, g_refusedSaid.Take(t));
        if (bucket) coop::bucket_sync::SendRowTo(senderSlot, bucket, N::kBucketAnswer);
        return;
    }
    const char* why = "";
    float want = now.height;
    if (level < now.height - kEps) {
        // Water leaves a bucket by the hand that moves it: its grab's drive, or its syncer row (a push).
        if (coop::remote_prop::IsDrivenBy(bucket, senderSlot) || coop::prop_drive_host::ClientSyncerOf(eid) == senderSlot) {
            want = (std::max)(level, 0.f);
            // What the fall pours: `height_interp` eases to `height` at 10 a second, and every 0.1 s that they differ by
            // more than 1 the game spawns trunc((drawn - height) / 2) + 1 blobs (prop_bucket_C's tick). A steady pour comes
            // to at most about one blob a centimetre and a sudden drop to fewer, so a fall owes its centimetres, and four
            // more for the first bursts of a pour still running. The four are per fall told: what bounds them is the host's
            // water, of which each told fall takes half a centimetre or more, and sixty blobs a second.
            coop::bucket_own_water::AddBlobCredit(senderSlot, eid, static_cast<int>(now.height - want) + 4);
            WriteLevel(bucket, eid, now, want);
            ++g_counts.falls;
            UE_LOGI("bucket_level: slot %d poured bucket eid %u down to %.1f from %.1f -- written on the host", senderSlot,
                    eid, want, now.height);
        } else {
            SayRefused(senderSlot, eid, bucket, level, now.height, "the bucket is not in the sender's grab");
        }
    } else if (level > now.height + kEps) {
        if (JudgeRise(senderSlot, bucket, now, level, want, why)) {
            WriteLevel(bucket, eid, now, want);
            ++g_counts.rises;
            UE_LOGI("bucket_level: slot %d's bucket eid %u took water to %.1f (asked %.1f) -- written on the host",
                    senderSlot, eid, want, level);
        } else {
            SayRefused(senderSlot, eid, bucket, level, now.height, why);
        }
    }
    coop::bucket_sync::SendRowTo(senderSlot, bucket, N::kBucketAnswer);
}

void OnDisconnect() {
    if (g_counts.rises || g_counts.falls || g_counts.refused || g_counts.overBudget)
        UE_LOGI("bucket_level: session end -- rises %llu, falls %llu, refused %llu, over budget %llu",
                static_cast<unsigned long long>(g_counts.rises), static_cast<unsigned long long>(g_counts.falls),
                static_cast<unsigned long long>(g_counts.refused), static_cast<unsigned long long>(g_counts.overBudget));
    g_counts = Counts{};
    g_refusedSaid = Tally{};
    g_overSaid = Tally{};
    for (N::IntentBucket& b : g_budget) b.Reset();
}

}  // namespace coop::bucket_level_judge
