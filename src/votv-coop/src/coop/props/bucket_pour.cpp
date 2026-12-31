// coop/props/bucket_pour.cpp -- see coop/props/bucket_pour.h.
//
// 0.9.0n. prop_bucket_C::ReceiveTick, while its staticmesh simulates: calcPoints, `height` cut to what the tipped rim holds,
// interpFlow and upd; when `height_interp` and `height` differ and it is not `empty`, a 0.1 s delay, then the wade sound and
// ftrunc(|height_interp - height| / 2) + 1 prop_sponge_bucketpour_C spawned at the `pour` component, each given the bucket's
// velocity / 2 + a random unit vector * 50 + the bucket's up * (a height term) through its staticmesh. The pour blob's
// collided overlaps a sphere at the hit: extinguishFire on every int_objects actor, shortCircuit on a screen, and
// cleanSponge(getStrength * speed / mass) on every int_objects actor (grime_C among them).

#include "coop/props/bucket_pour.h"

#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/props/bucket_own_water.h"
#include "coop/props/bucket_sync.h"
#include "coop/props/prop_damage_gate.h"
#include "coop/props/prop_drive_host.h"
#include "coop/props/remote_prop.h"
#include "ue_wrap/actors/bucket.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_physics.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/world_instances.h"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <vector>

namespace coop::bucket_pour {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace sg = ue_wrap::script_gate;
namespace EL = coop::element;
namespace CR = ue_wrap::class_resolve;

UE_FACT_FN(kRowBorn, "bucket_pour", L"prop_sponge_bucketPour_C", L"ReceiveBeginPlay", Declared);
constexpr int kTagBorn = 0x42505201;  // 'BPR'

constexpr const wchar_t* kBlobClass = L"prop_sponge_bucketPour_C";
constexpr const wchar_t* kBuckets[] = {L"prop_bucket_C", L"prop_bucket_mop_C"};
constexpr float kNearCm = 150.f;      // CLIENT: a blob this near a bucket this client moves is its pour
constexpr float kHostNearCm = 300.f;  // HOST: a blob this near the host's copy of the bucket (the rows lag the hand)
constexpr float kMaxSpeed = 5000.f;   // HOST: a blob faster than this is no pour's
constexpr uint64_t kOwnFallMs = 500;  // CLIENT: blobs follow the copy's own fall by 0.1 s and end with its easing
constexpr double kBlobsPerSec = 60.0; // HOST: a sender's budget, a full bucket's pour in about a second
constexpr double kBurst = 60.0;
constexpr uint64_t kSayEveryMs = 5000;  // HOST: a refusal line at most this often
constexpr int kCap = 32;

N::Session* g_session = nullptr;
bool g_watched = false;
Counts g_counts;
uint64_t g_refusedSaidAt = 0;
unsigned g_refusedSince = 0;

// CLIENT: the blobs born this frame, judged next frame (a host blob's copy is bound by then).
struct Born {
    ue_wrap::CachedObjRef blob;
    ue_wrap::CachedObjRef bucket;
};
std::vector<Born> g_born;

// HOST: per sender, a token bucket of blobs.
struct Budget {
    double tokens = kBurst;
    uint64_t at = 0;
};
Budget g_budget[N::kMaxPeers];

bool IsHost() { return g_session && g_session->running() && g_session->role() == N::Role::Host; }
bool IsClient() { return g_session && g_session->running() && g_session->role() == N::Role::Client; }
uint64_t NowMs() { return ::GetTickCount64(); }

bool IsBucket(void* obj) {
    if (!obj || !R::IsLive(obj)) return false;
    for (const wchar_t* c : kBuckets)
        if (R::NameEquals(R::NameOf(R::ClassOf(obj)), c)) return true;
    return false;
}

uint32_t EidOf(void* obj) {
    const EL::ElementId eid = EL::Registry::Get().EidForActor(obj);
    return eid == EL::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}

float Dist2(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    return (a.X - b.X) * (a.X - b.X) + (a.Y - b.Y) * (a.Y - b.Y) + (a.Z - b.Z) * (a.Z - b.Z);
}

// CLIENT: the bucket this client moves whose blob this is, or null.
void* PouringBucket(void* blob) {
    ue_wrap::FVector at{};
    if (!E::TryGetActorLocation(blob, at)) return nullptr;
    void* found[kCap];
    for (const wchar_t* c : kBuckets) {
        const int n = ue_wrap::world_instances::Find(c, found, kCap);
        for (int i = 0; i < n; ++i) {
            ue_wrap::FVector b{};
            if (IsBucket(found[i]) && E::TryGetActorLocation(found[i], b) && Dist2(at, b) <= kNearCm * kNearCm &&
                coop::props::prop_damage_gate::AuthoredHere(found[i]))
                return found[i];
        }
    }
    return nullptr;
}

// CLIENT: a pour blob was born; it is judged next frame.
void OnBornPost(const sg::Call& c) {
    if (!IsClient() || !c.object) return;
    void* const bucket = PouringBucket(c.object);
    if (!bucket || g_born.size() >= 64) return;
    g_born.emplace_back();
    g_born.back().blob.Set(c.object);
    g_born.back().bucket.Set(bucket);
}

// CLIENT: last frame's blobs of this client's pour, to the host; each removed here, since the host's spawn crosses back.
// A blob born with no water the copy lost on its own is removed and not sent.
void SendBorn() {
    if (g_born.empty()) return;
    N::BucketPourAskPayload p{};
    auto flush = [&]() {
        if (!p.count) return;
        if (g_session->SendReliable(N::ReliableKind::BucketPourAsk, &p, sizeof(p))) {
            g_counts.asked += p.count;
            coop::bucket_own_water::NoteBlobsSent(p.eid, p.count);
        }
        p.count = 0;
    };
    const uint64_t now = NowMs();
    for (const Born& b : g_born) {
        void* const blob = b.blob.Get();
        void* const bucket = b.bucket.Get();
        if (!blob || !bucket || EidOf(blob)) continue;  // a host blob's copy: bound to its element
        const uint32_t eid = EidOf(bucket);
        if (!eid) continue;
        const uint64_t fell = coop::bucket_own_water::FellAt(eid);
        if (!fell || now - fell > kOwnFallMs) {
            E::DestroyActor(blob);
            ++g_counts.strays;
            continue;
        }
        if (p.count && p.eid != eid) flush();
        p.eid = eid;
        ue_wrap::FVector at{}, lin{}, ang{};
        if (!E::TryGetActorLocation(blob, at)) continue;
        E::GetActorRootPhysicsVelocity(blob, lin, ang);
        N::BucketPourBlob& o = p.blobs[p.count++];
        o.px = at.X;
        o.py = at.Y;
        o.pz = at.Z;
        o.vx = lin.X;
        o.vy = lin.Y;
        o.vz = lin.Z;
        E::DestroyActor(blob);
        if (p.count == N::kBucketPourMaxBlobs) flush();
    }
    flush();
    g_born.clear();
}

bool Finite(const N::BucketPourBlob& b) {
    return std::isfinite(b.px) && std::isfinite(b.py) && std::isfinite(b.pz) && std::isfinite(b.vx) &&
           std::isfinite(b.vy) && std::isfinite(b.vz);
}

// HOST: `blobs` refused; the line is said at most once per kSayEveryMs, with how many it stands for.
void Refused(int slot, uint32_t eid, unsigned blobs, const char* why) {
    g_counts.refused += blobs;
    g_refusedSince += blobs;
    const uint64_t now = NowMs();
    if (g_refusedSaidAt && now - g_refusedSaidAt < kSayEveryMs) return;
    UE_LOGW("bucket_pour: HOST slot %d's pour from eid %u refused (%s) -- %u blobs refused since the last line", slot, eid,
            why, g_refusedSince);
    g_refusedSaidAt = now;
    g_refusedSince = 0;
}

}  // namespace

void Install(N::Session* session) {
    g_session = session;
    if (g_watched) return;
    g_watched = true;
    if (!sg::WatchName(kRowBorn, kTagBorn, nullptr, &OnBornPost))
        UE_LOGE("bucket_pour: the watch on a pour blob's birth was refused -- a client's pour stays on its machine");
}

void Tick() {
    if (IsClient()) SendBorn();
}

void OnAsk(int senderSlot, const N::BucketPourAskPayload& p) {
    if (!IsHost() || senderSlot <= 0 || senderSlot >= static_cast<int>(N::kMaxPeers)) return;
    void* const bucket = EL::LiveActorOfType(static_cast<EL::ElementId>(p.eid), EL::ElementType::Prop);
    // The sender moves it: its grab's drive, or its syncer row (a push).
    const bool moves = IsBucket(bucket) && (coop::remote_prop::IsDrivenBy(bucket, senderSlot) ||
                                            coop::prop_drive_host::ClientSyncerOf(p.eid) == senderSlot);
    ue_wrap::FVector at{};
    ue_wrap::bucket::Plain water;
    if (!IsBucket(bucket) || !moves || !E::TryGetActorLocation(bucket, at) || !ue_wrap::bucket::ReadPlain(bucket, water)) {
        Refused(senderSlot, p.eid, p.count,
                !IsBucket(bucket) ? "no bucket" : !moves ? "the bucket is not in the sender's grab" : "unread");
        return;
    }
    // A running pour's blobs come before the fall that owes them (the next level ask waits for the last answer), so a
    // sender may take as many ahead as the water standing in the host's bucket pours.
    const bool noDebt = coop::bucket_sync::dev::RedOf() == coop::bucket_sync::dev::Red::Debt;
    const int mayOwe = noDebt ? 0 : static_cast<int>(water.height / 2.f) + 1;
    Budget& bg = g_budget[senderSlot];
    const uint64_t now = NowMs();
    bg.tokens = std::fmin(kBurst, bg.tokens + static_cast<double>(now - bg.at) / 1000.0 * kBlobsPerSec);
    bg.at = now;
    const CR::Resolved rc = CR::ResolveClass(kBlobClass, CR::AnyFamily(), CR::Load::Immediate);
    int spawned = 0;
    unsigned refused = 0;
    for (uint8_t i = 0; i < p.count; ++i) {
        const N::BucketPourBlob& b = p.blobs[i];
        const ue_wrap::FVector pos{b.px, b.py, b.pz};
        const float speed2 = b.vx * b.vx + b.vy * b.vy + b.vz * b.vz;
        // Owed by a fall the host grants (coop/props/bucket_level_judge); the water itself is not touched here.
        if (!rc.cls || !Finite(b) || Dist2(pos, at) > kHostNearCm * kHostNearCm || speed2 > kMaxSpeed * kMaxSpeed ||
            bg.tokens < 1.0 || !coop::bucket_own_water::SpendBlobCredit(senderSlot, p.eid, mayOwe)) {
            ++refused;
            continue;
        }
        void* const a = E::BeginDeferredSpawn(rc.cls, pos, {});
        if (!a || !E::FinishDeferredSpawn(a, pos, {})) {
            ++refused;
            continue;
        }
        E::SetComponentLinearVelocity(E::RootComponentOf(a), b.vx, b.vy, b.vz);
        bg.tokens -= 1.0;
        ++spawned;
    }
    g_counts.spawned += static_cast<unsigned>(spawned);
    if (refused) Refused(senderSlot, p.eid, refused, "a blob out of bounds, past the budget or past the water it could pour");
    if (spawned)
        UE_LOGI("bucket_pour: HOST slot %d poured %d blobs from bucket eid %u, the first at (%.0f,%.0f,%.0f) going "
                "(%.0f,%.0f,%.0f)", senderSlot, spawned, p.eid, p.blobs[0].px, p.blobs[0].py, p.blobs[0].pz, p.blobs[0].vx,
                p.blobs[0].vy, p.blobs[0].vz);
}

unsigned StrayBlobs() { return g_counts.strays; }
unsigned SpawnedBlobs() { return g_counts.spawned; }
unsigned RefusedBlobs() { return g_counts.refused; }

void OnDisconnect() {
    if (g_counts.asked || g_counts.spawned || g_counts.refused || g_counts.strays)
        UE_LOGI("bucket_pour: session end -- client blobs asked %u, strays removed %u; host blobs spawned %u, refused %u",
                g_counts.asked, g_counts.strays, g_counts.spawned, g_counts.refused);
    g_counts = Counts{};
    g_born.clear();
    g_refusedSaidAt = 0;
    g_refusedSince = 0;
    for (Budget& b : g_budget) b = Budget{};
}

}  // namespace coop::bucket_pour
