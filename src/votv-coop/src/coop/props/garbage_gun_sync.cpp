// coop/props/garbage_gun_sync.cpp -- see coop/props/garbage_gun_sync.h.

#include "coop/props/garbage_gun_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"  // garbage_gun_own_birth, garbage_gun_hand_blind
#include "coop/element/intent_authority.h"
#include "coop/net/intent_queue.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/refusal_tally.h"
#include "coop/net/session.h"
#include "coop/player/hand_history.h"
#include "coop/player/players_registry.h"  // IsDown
#include "coop/player/level_visit.h"    // Visiting
#include "coop/player/roster_ledger.h"  // PerSlotState
#include "coop/world/spawn_authority.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/core/ufunction_hook.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_physics.h"
#include "ue_wrap/engine/engine_skel_physics.h"  // SetCollisionResponseToChannel
#include "ue_wrap/facts/function_row.h"

#include <cmath>

namespace coop::garbage_gun_sync {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace SG = ue_wrap::script_gate;
namespace UH = ue_wrap::ufunction_hook;

UE_FACT_FN(kRowShot, "garbage_gun_sync", L"prop_garbageGun_C", L"playerHandUse_LMB", Declared);
UE_FACT_FN(kRowBirth, "garbage_gun_sync", L"GameplayStatics", L"BeginDeferredActorSpawnFromClass", Declared);
constexpr int kTag = 0x47475631;   // 'GGV1'
constexpr const wchar_t* kGun = L"prop_garbageGun_C";
constexpr const wchar_t* kClump = L"prop_garbageClump_C";

// The gun's own speed for its clump, cm/s: the host's constant, never the sender's.
constexpr float kSpeed = 5000.f;
// The gun's own collision answers for its clump: two channels set to block.
constexpr uint8_t kChannelWorldDynamic = 1, kChannelPhysicsBody = 5, kBlock = 2;
// The gun stands in the sender's hand now or did this recently: build_place's window for its tools.
constexpr uint64_t kHandWindowMs = 10000;
// A shot is one click: a burst of 8, then four a second. Only a flooding client meets the bound.
constexpr N::IntentBudget kBudget{8.0f, 4.0f};
constexpr size_t kMaxPending = 8;

N::Session* g_session = nullptr;
bool g_watched = false;

// ---- CLIENT: the shot that is running ----

int32_t g_classOff = -1;        // ActorClass in the birth's parameters
int32_t g_xformOff = -1;        // SpawnTransform
void* g_birthFn = nullptr;      // the hooked function, armed only while a shot of this client runs
void* g_shotGun = nullptr;      // the gun whose use runs; null outside one
bool g_born = false;            // its clump's birth was met
ue_wrap::FVector g_bornAt{};    // where: the camera's place

// ---- HOST ----

struct Slot {
    N::IntentQueue<N::GarbageShotPayload> queue;
};
coop::roster_ledger::PerSlotState<Slot> g_slots;
N::RefusalTally g_refusals{"garbage_gun"};
Counts g_counts{};

// Inside BeginDeferredActorSpawnFromClass while this client's gun is used: the gun's own clump is refused (the graph
// passes the null on and still plays its sound).
SG::Verdict OnBirth(void* /*context*/, void* source, const uint8_t* parms) {
    if (!g_shotGun || source != g_shotGun) return SG::Verdict::Run;
    void* const cls = UH::ReadParam<void*>(parms, g_classOff, nullptr);
    if (!cls || !R::NameEquals(R::NameOf(cls), kClump)) return SG::Verdict::Run;
    const ue_wrap::FTransform at = UH::ReadParam<ue_wrap::FTransform>(parms, g_xformOff, {});
    g_born = true;
    g_bornAt = ue_wrap::FVector{at.TX, at.TY, at.TZ};
    // [dev] garbage_gun_own_birth, the drill's client red: the birth runs, so a clump of this client's own stays.
    static const bool ownBirth = coop::config::ResolveFlag(coop::config_registry::rows::garbage_gun_own_birth);
    return ownBirth ? SG::Verdict::Run : SG::Verdict::Cancel;
}

bool HookBirth() {
    if (g_birthFn) return true;
    const ue_wrap::facts::Resolved fn = ue_wrap::facts::Resolve(kRowBirth);
    g_classOff = fn ? R::FindParamOffset(fn.Fn(), L"ActorClass") : -1;
    g_xformOff = fn ? R::FindParamOffset(fn.Fn(), L"SpawnTransform") : -1;
    if (g_classOff < 0 || g_xformOff < 0 || !UH::InstallPreHook(fn, &OnBirth, /*armed=*/false)) return false;
    g_birthFn = fn.Fn();
    return true;
}

SG::Verdict OnShotPre(const SG::Call& c) {
    // A visited map lies in this same world and the host holds no such map: what is fired there is the visitor's.
    if (!c.object || !coop::spawn_authority::IsActiveClientSession() || coop::level_visit::Visiting())
        return SG::Verdict::Run;
    g_born = false;
    if (HookBirth() && UH::SetArmed(g_birthFn, &OnBirth, true)) {
        g_shotGun = c.object;
    } else {
        static bool said = false;
        if (!said) UE_LOGE("garbage_gun_sync: the clump's birth is not hooked -- this client's clumps stay its own");
        said = true;
    }
    return SG::Verdict::Run;
}

// The camera component's forward, as the gun reads it: the pawn that used it is the use's `player`.
bool CameraForward(const SG::Call& c, ue_wrap::FVector& out) {
    const int32_t off = c.locals ? R::FindParamOffset(c.function, L"player") : -1;
    if (off < 0) return false;
    void* const player = *reinterpret_cast<void* const*>(c.locals + off);
    if (!player || !R::IsLive(player)) return false;
    const int32_t camOff = R::FindPropertyOffset(R::ClassOf(player), L"Camera");
    if (camOff < 0) return false;
    void* const camera = *reinterpret_cast<void**>(static_cast<uint8_t*>(player) + camOff);
    ue_wrap::FRotator r{};
    if (!camera || !E::TryGetComponentWorldRotation(camera, r)) return false;
    constexpr float kRad = 3.14159265f / 180.f;
    const float cp = std::cos(r.Pitch * kRad);
    out = ue_wrap::FVector{cp * std::cos(r.Yaw * kRad), cp * std::sin(r.Yaw * kRad), std::sin(r.Pitch * kRad)};
    return true;
}

void OnShotPost(const SG::Call& c) {
    if (!g_shotGun || c.object != g_shotGun) return;
    g_shotGun = nullptr;
    UH::SetArmed(g_birthFn, &OnBirth, false);
    if (!g_born) return;
    g_born = false;
    ue_wrap::FVector fwd{};
    if (!CameraForward(c, fwd)) {
        UE_LOGW("garbage_gun_sync: the camera's forward did not read -- this shot is lost");
        return;
    }
    N::GarbageShotPayload p{};
    p.x = g_bornAt.X; p.y = g_bornAt.Y; p.z = g_bornAt.Z;
    p.fx = fwd.X; p.fy = fwd.Y; p.fz = fwd.Z;
    if (!g_session || !g_session->SendReliable(N::ReliableKind::GarbageShot, &p, sizeof(p))) {
        UE_LOGW("garbage_gun_sync: the shot was not sent -- it is lost");
        return;
    }
    ++g_counts.asked;
    UE_LOGI("garbage_gun_sync: this player's gun fired at (%.0f, %.0f, %.0f) -- the host makes the clump", p.x, p.y, p.z);
}

// The clump as the gun makes it: born at the camera with canConvert set before it finishes, thrown along the forward,
// with the gun's two collision answers.
bool MakeClump(const N::GarbageShotPayload& p) {
    const ue_wrap::FVector at{p.x, p.y, p.z};
    void* const cls = ue_wrap::object_index::ClassByName(kClump);
    void* const clump = cls ? E::BeginDeferredSpawn(cls, at, ue_wrap::FRotator{}, /*collision=*/0) : nullptr;
    if (!clump) return false;
    int32_t off = -1;
    uint8_t mask = 0;
    if (R::FindBoolProperty(R::ClassOf(clump), L"canConvert", off, mask) && off >= 0)
        *(static_cast<uint8_t*>(clump) + off) |= mask;
    if (!E::FinishDeferredSpawn(clump, at, ue_wrap::FRotator{})) {
        if (R::IsLive(clump)) E::DestroyActor(clump);
        return false;
    }
    const int32_t meshOff = R::FindPropertyOffset(R::ClassOf(clump), L"StaticMesh");
    void* const mesh = meshOff >= 0 ? *reinterpret_cast<void**>(static_cast<uint8_t*>(clump) + meshOff) : nullptr;
    const bool thrown = mesh && E::SetComponentLinearVelocity(mesh, p.fx * kSpeed, p.fy * kSpeed, p.fz * kSpeed);
    if (mesh) {
        E::SetCollisionResponseToChannel(mesh, kChannelWorldDynamic, kBlock);
        E::SetCollisionResponseToChannel(mesh, kChannelPhysicsBody, kBlock);
    }
    if (!thrown) UE_LOGW("garbage_gun_sync: the clump took no velocity");
    return true;
}

N::Served Judge(N::Session& s, const N::GarbageShotPayload& p, uint8_t slot) {
    const auto refuse = [&](const char* why) {
        ++g_counts.refused;
        g_refusals.Note(slot, why, N::RefusalTally::Clock::now());
        return N::Served::Done;
    };
    // [dev] garbage_gun_hand_blind, the drill's host red: the judge sees an empty hand.
    static const bool blind = coop::config::ResolveFlag(coop::config_registry::rows::garbage_gun_hand_blind);
    if (blind || !coop::hand_history::HeldWithin(slot, kGun, kHandWindowMs, N::NowMs()))
        return refuse("the sender's hand held no garbage gun");
    if (coop::players::Registry::Get().IsDown(slot)) return refuse("the sender is dead or fallen");
    // No reach of the lane's own: the authority's pose pad is the 6 m round the body a camera may stand in.
    const ue_wrap::FVector at{p.x, p.y, p.z};
    const coop::element::IntentSubject subject =
        coop::element::IntentTarget::ForClientIntent(s, slot, 0.f).AuthorizeSegment(at, at);
    if (subject.outcome == coop::element::IntentOutcome::NoBody) return N::Served::Wait;
    if (!subject) return refuse("the shot starts far from the sender's body");
    if (!MakeClump(p)) return refuse("the clump did not spawn");
    ++g_counts.made;
    UE_LOGI("garbage_gun_sync: slot %u's clump made at (%.0f, %.0f, %.0f)", static_cast<unsigned>(slot), p.x, p.y, p.z);
    return N::Served::Done;
}

}  // namespace

void Install(N::Session* session) {
    g_session = session;
    if (g_watched) return;
    g_watched = true;
    if (!SG::WatchName(kRowShot, kTag, &OnShotPre, &OnShotPost))
        UE_LOGE("garbage_gun_sync: the watch on the gun's use was refused -- a client's clump stays its own");
}

void OnAsk(const N::GarbageShotPayload& p, uint8_t senderSlot) {
    if (senderSlot < 1 || senderSlot >= N::kMaxPeers) return;
    N::GarbageShotPayload copy = p;
    if (!g_slots[senderSlot].queue.Push(std::move(copy), kMaxPending)) {
        ++g_counts.refused;
        g_refusals.Note(senderSlot, "the sender's queue is full", N::RefusalTally::Clock::now());
    }
}

void Tick(N::Session& session) {
    if (session.role() != N::Role::Host) return;
    g_refusals.Flush(N::RefusalTally::Clock::now());
    for (uint8_t slot = 1; slot < N::kMaxPeers; ++slot)
        g_slots[slot].queue.Serve(kBudget, N::NowMs,
                                  [&](const N::GarbageShotPayload& p) { return Judge(session, p, slot); });
}

Counts GetCounts() { return g_counts; }

void OnDisconnect() {
    g_refusals.Clear();
    g_counts = Counts{};
    if (g_birthFn) UH::SetArmed(g_birthFn, &OnBirth, false);
    g_shotGun = nullptr;
    g_born = false;
}

}  // namespace coop::garbage_gun_sync
