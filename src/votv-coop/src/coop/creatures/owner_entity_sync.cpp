// coop/creatures/owner_entity_sync.cpp -- see the header for the tier design.
// Shapes reused: host_spawn_watcher (the post hook on FinishSpawningActor),
// roach_sync (lazy resolve + keepalive), npc_mirror (the copy's mark,
// npc_mirror_brain, and its tick park), prop_echo_suppress::ScopedMirrorSpawn
// (the receiver's own spawn call must not be recorded by the owner's catch).

#include "coop/creatures/owner_entity_sync.h"

#include "coop/creatures/npc_mirror_brain.h"  // PrepareBirth / UnmarkMirror: a copy's graph decides nothing
#include "coop/dev/end_red.h"                 // [dev] end_drill's mute of the end handler
#include "coop/element/death_seam.h"          // an owned entity's and a copy's end of play
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"    // kMaxPeers
#include "coop/props/prop_echo_suppress.h"   // ScopedMirrorSpawn / InMirrorSpawnScope

#include "ue_wrap/core/call.h"
#include "coop/element/class_load_wait.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"          // SetComponentTickEnabled (a copy's radiation)
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/actors/puppet.h"                  // DisableCharacterTicks (the npc-mirror park)
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/core/ufunction_hook.h"             // the FinishSpawningActor hook, the owner's catch
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace coop::owner_entity_sync {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace GT = ue_wrap::game_thread;
namespace P  = ue_wrap::profile;

UE_FACT_FN(kRowBeginDeferredSpawn, "owner_entity_sync", L"GameplayStatics", L"BeginDeferredActorSpawnFromClass",
           Declared);
UE_FACT_FN(kRowFinishSpawningActor, "owner_entity_sync", L"GameplayStatics", L"FinishSpawningActor", Declared);

std::atomic<coop::net::Session*> g_session{nullptr};

// Whether this peer keeps records of its own entities: in a session with a peer, or as the host alone.
bool OwnerSide(const coop::net::Session* s) {
    return s && (s->connected() || (s->role() == coop::net::Role::Host && s->running()));
}

// ---- the member-class table (classId = index). Extend here for the next
// stalker-entity member; every row is per-peer-owned + cross-peer mirrored.
constexpr const wchar_t* kOwnerEntityClasses[] = {
    P::name::NpcClass_Eyer,   // classId 0: the night "Eyes" stalker (ticker_eyers)
};
constexpr size_t kOwnerEntityClassCount =
    sizeof(kOwnerEntityClasses) / sizeof(kOwnerEntityClasses[0]);

// Each row's class is judged by its name, which lives for the process, so the catch can be hooked before
// the class loads and no class pointer is held. Resolved by Install before it hooks the catch, read by
// the catch, both on the game thread. The receiver looks the class up where it spawns.
R::FName g_classNames[kOwnerEntityClassCount] = {};

int ClassIdOf(void* cls) {
    if (!cls) return -1;
    const R::FName& name = R::NameOf(cls);
    for (size_t i = 0; i < kOwnerEntityClassCount; ++i)
        if (name.ComparisonIndex == g_classNames[i].ComparisonIndex && name.Number == g_classNames[i].Number)
            return static_cast<int>(i);
    return -1;
}

// ---- The engine's functions and the catch's latches ----
ue_wrap::facts::Resolved g_beginDeferredFn;  // the copy's own begin
ue_wrap::facts::Resolved g_finishSpawnFn;    // the copy's own finish, and the function the owner's catch is hooked on
void* g_k2DestroyFn = nullptr;               // AActor::K2_DestroyActor (mirror teardown)
bool  g_installDone = false;                 // also the permanent give-up latch
bool  g_catchHooked = false;
bool  g_catchArmed  = false;

constexpr long long kTickPeriodMs      = 250;    // 4 Hz driver
constexpr long long kKeepaliveMs       = 10000;  // Spawn re-announce (late-join delivery)
constexpr float     kPoseSendDist      = 5.f;    // movement threshold
constexpr float     kPoseSendYawDeg    = 5.f;

long long NowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

// ---- OWNER side: entities this peer spawned natively ----
struct Owned {
    uint16_t seq;
    uint8_t  classId;
    void*    actor;
    int32_t  idx;
    float    x, y, z, yaw;   // last sent
    long long lastAnnounceMs;
    bool      ended;         // its actor ended and the peers have not been told yet: the send was refused
};
std::vector<Owned> g_owned;
uint16_t g_nextSeq = 1;
// A black fog bears an eye every 40 s for the 180 s it stands full, so four or five. A backstop.
constexpr size_t kMaxOwned = 16;

// ---- RECEIVER side: mirrors of other peers' entities ----
struct Mirror {
    void*   actor;
    int32_t idx;
    int32_t serial;  // the slot's serial when the copy was marked, for the mark's removal
};
std::unordered_map<uint32_t, Mirror> g_mirrors;  // key = (slot << 16) | seq

uint32_t Key(int slot, uint16_t seq) {
    return (static_cast<uint32_t>(slot) << 16) | seq;
}

// Inverse of Key's slot half -- used by the W5 receive-side per-sender mirror cap.
int SlotOfKey(uint32_t key) { return static_cast<int>(key >> 16); }

// The copy's end: destroyed while its mark stands, so its ReceiveDestroyed is refused, then unmarked. Game thread.
void DestroyMirrorActor(void* actor, int32_t idx, int32_t serial) {
    if (actor && g_k2DestroyFn && R::IsLiveByIndex(actor, idx)) R::CallFunction(actor, g_k2DestroyFn, nullptr);
    coop::npc_mirror_brain::UnmarkMirror(idx, serial);
}

// A copy's radiation is a component with a tick of its own, which the actor's park leaves running: near it, it
// irradiates this machine's player and lowers the saved max health. The eye is its owner's threat and is only seen
// here. False when the component does not read or its tick was not stopped.
R::InstanceOffset g_radiationOff{L"comp_radiation"};

// A class whose copy's radiation once could not be stopped: the owner's keepalive would bear and end a copy every 10 s.
bool g_uncopyable[kOwnerEntityClassCount] = {};

bool StopRadiation(void* actor) {
    const int32_t off = g_radiationOff.Of(actor);
    if (off < 0) return false;
    void* const comp = *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(actor) + off);
    return comp && R::IsLive(comp) && E::SetComponentTickEnabled(comp, false);
}

// The owner's catch, after every native finish of a spawn: a member-class actor born on this machine, whatever
// code bore it (its ticker, an event, a dev spawn). Every spawn finishes through this native, so the tests run cheapest
// first, with no string, allocation or walk before the class. Our own copies finish inside the mirror scope. Game
// thread.
void OnSpawnFinished(void* /*context*/, void* /*source*/, void* spawned) {
    if (!spawned) return;  // a refused birth finishes with null
    auto* s = g_session.load(std::memory_order_acquire);
    if (!OwnerSide(s)) return;
    if (coop::prop_echo_suppress::InMirrorSpawnScope()) return;  // our own mirror spawn
    const int classId = ClassIdOf(R::ClassOf(spawned));           // two integer compares a row
    if (classId < 0 || !R::IsLive(spawned)) return;
    if (g_owned.size() >= kMaxOwned) {
        UE_LOGW("owner_entity: owned cap %zu hit -- NOT broadcasting this '%ls' spawn",
                kMaxOwned, kOwnerEntityClasses[classId]);
        return;
    }
    ue_wrap::FVector loc{};  // a finished actor stands at its place
    if (!E::TryGetActorLocation(spawned, loc)) {
        UE_LOGW("owner_entity: the place of a new '%ls' did not read -- NOT broadcasting it",
                kOwnerEntityClasses[classId]);
        return;
    }
    ue_wrap::FRotator rot{};  // unread: zero, until a later tick reads it
    E::TryGetActorRotation(spawned, rot);
    Owned o{};
    o.seq = g_nextSeq++;
    if (g_nextSeq == 0) g_nextSeq = 1;
    o.classId = static_cast<uint8_t>(classId);
    o.actor = spawned;
    o.idx = R::InternalIndexOf(spawned);
    o.x = loc.X; o.y = loc.Y; o.z = loc.Z;
    o.yaw = rot.Yaw;
    o.lastAnnounceMs = NowMs();
    g_owned.push_back(o);

    if (!s->connected()) {
        UE_LOGI("owner_entity: OWN '%ls' spawned with the host alone seq=%u at (%.0f,%.0f,%.0f) -- recorded",
                kOwnerEntityClasses[classId], o.seq, o.x, o.y, o.z);
        return;
    }
    coop::net::OwnerEntitySpawnPayload p{};
    p.seq = o.seq; p.classId = o.classId;
    p.x = o.x; p.y = o.y; p.z = o.z; p.yaw = o.yaw;
    if (s->SendReliable(coop::net::ReliableKind::OwnerEntitySpawn, &p, sizeof(p))) {
        UE_LOGI("owner_entity: OWN '%ls' spawned locally seq=%u at (%.0f,%.0f,%.0f) -- announced",
                kOwnerEntityClasses[classId], o.seq, o.x, o.y, o.z);
    } else {
        UE_LOGW("owner_entity: announce send FAILED for seq=%u (keepalive re-announces)", o.seq);
    }
}

void AnnounceOwned(coop::net::Session* s, Owned& o, long long now) {
    coop::net::OwnerEntitySpawnPayload p{};
    p.seq = o.seq; p.classId = o.classId;
    p.x = o.x; p.y = o.y; p.z = o.z; p.yaw = o.yaw;
    if (s->SendReliable(coop::net::ReliableKind::OwnerEntitySpawn, &p, sizeof(p)))
        o.lastAnnounceMs = now;
}

// Row `i` of an owned entity that has ended: its death is announced to the peers whose world is up, if there are any,
// and the row goes. A guest still loading holds no copy. False when none of them got the send: the row stays.
bool DropOwned(coop::net::Session* s, size_t i) {
    const bool told = s && s->connected() && s->AnyWorldReadyPeer();
    coop::net::OwnerEntityDestroyPayload d{};
    d.seq = g_owned[i].seq;
    if (told && !s->SendReliable(coop::net::ReliableKind::OwnerEntityDestroy, &d, sizeof(d))) return false;
    UE_LOGI("owner_entity: OWN seq=%u died locally -- %s", d.seq,
            told ? "destroy announced" : "forgotten, no peer holds it");
    g_owned.erase(g_owned.begin() + i);
    return true;
}

// A member-class actor's end of play, handed out by the death seam's drain: a copy loses its mark and its row, this
// peer's own entity is announced dead. A copy this lane destroys itself is out of the table by then.
void OnEntityEnd(const coop::element::death_seam::ActorEnd& end) {
    namespace ER = coop::dev::end_red;
    if (ER::Armed() && ER::Is(ER::Red::Eyer, end.actor)) return;   // [dev] end_drill's control
    for (auto it = g_mirrors.begin(); it != g_mirrors.end(); ++it) {
        // By actor and slot: the serial in the row was read before the copy's own start could draw one.
        if (it->second.actor != end.actor || it->second.idx != end.actorIndex) continue;
        coop::npc_mirror_brain::UnmarkMirror(it->second.idx, it->second.serial);
        g_mirrors.erase(it);
        return;
    }
    for (size_t i = 0; i < g_owned.size(); ++i) {
        Owned& o = g_owned[i];
        if (o.ended || o.actor != end.actor || o.idx != end.actorIndex) continue;
        // A lost death is a permanent ghost, so a refused one stays and the tick sends it again.
        if (!DropOwned(g_session.load(std::memory_order_acquire), i)) o.ended = true;
        return;
    }
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    // A session's end disarms the catch, and the next session's first call here arms it again.
    if (g_catchHooked && !g_catchArmed)
        g_catchArmed = ue_wrap::ufunction_hook::SetArmed(g_finishSpawnFn.Fn(), &OnSpawnFinished, true);
    // The member classes' ends of play, asked again until the seam and the name have answered.
    namespace DS = coop::element::death_seam;
    static bool s_endsHeard[kOwnerEntityClassCount] = {};
    for (size_t i = 0; i < kOwnerEntityClassCount; ++i)
        if (!s_endsHeard[i] && DS::Install()) s_endsHeard[i] = DS::SubscribeClass(kOwnerEntityClasses[i], &OnEntityEnd);
    if (g_installDone) return;

    // Native classes, in the index from boot: the catch is hooked on the first call.
    if (!g_beginDeferredFn || !g_finishSpawnFn) {
        void* gsCls = ue_wrap::object_index::ClassByName(P::name::GameplayStaticsClass);
        if (!gsCls) return;
        g_beginDeferredFn = ue_wrap::facts::ResolveOn(kRowBeginDeferredSpawn, gsCls);
        g_finishSpawnFn = ue_wrap::facts::ResolveOn(kRowFinishSpawningActor, gsCls);
        if (!g_beginDeferredFn || !g_finishSpawnFn) {
            UE_LOGW("owner_entity: BeginDeferred or FinishSpawningActor not found -- lane disabled for process "
                    "lifetime");
            g_installDone = true;  // give up
            return;
        }
    }
    if (!g_k2DestroyFn) {
        void* actorCls = ue_wrap::object_index::ClassByName(P::name::ActorClassName);
        if (!actorCls) return;
        g_k2DestroyFn = R::FindFunction(actorCls, L"K2_DestroyActor");
        if (!g_k2DestroyFn) {
            UE_LOGW("owner_entity: Actor has no K2_DestroyActor -- lane disabled");
            g_installDone = true;
            return;
        }
    }
    for (size_t i = 0; i < kOwnerEntityClassCount; ++i) {
        g_classNames[i] = ue_wrap::fname_utils::StringToFName(kOwnerEntityClasses[i]);
        if (g_classNames[i].ComparisonIndex == 0) {
            UE_LOGW("owner_entity: the name '%ls' did not convert -- lane disabled", kOwnerEntityClasses[i]);
            g_installDone = true;
            return;
        }
    }

    if (!ue_wrap::ufunction_hook::InstallPostHook(g_finishSpawnFn, &OnSpawnFinished)) {
        UE_LOGE("owner_entity: the hook on FinishSpawningActor was refused (table full?) -- lane disabled");
        g_installDone = true;
        return;
    }
    g_installDone = g_catchHooked = g_catchArmed = true;
    UE_LOGI("owner_entity: armed (%zu member class(es); eyer_C classId=0) -- per-peer owned, "
            "cross-peer mirrored", kOwnerEntityClassCount);
}

void Tick() {
    if (!GT::IsGameThread()) return;
    auto* s = g_session.load(std::memory_order_acquire);
    if (!OwnerSide(s)) return;
    const bool connected = s->connected();
    static long long sLastMs = 0;
    const long long now = NowMs();
    if (now - sLastMs < kTickPeriodMs) return;
    sLastMs = now;

    // OWNER: keepalive re-announce + pose stream, and the deaths no peer has taken yet. A host alone sends nothing.
    // MTA sends a joiner every element at join (CGame.cpp:1431); here the next keepalive announces these, up to 10 s
    // later.
    for (size_t i = 0; i < g_owned.size();) {
        Owned& o = g_owned[i];
        if (o.ended) {   // no pose and no keepalive: only its death is left to tell
            if (!DropOwned(s, i)) ++i;
            continue;
        }
        // Nothing is read off an actor that is not live; its end of play drops the row.
        if (!connected || !R::IsLiveByIndex(o.actor, o.idx)) { ++i; continue; }
        ue_wrap::FVector loc{};
        const bool locRead = E::TryGetActorLocation(o.actor, loc);
        ue_wrap::FRotator rot{};   // unread: the stored yaw, the last real one
        const float yaw = locRead && E::TryGetActorRotation(o.actor, rot) ? rot.Yaw : o.yaw;
        // Keepalive FIRST: a continuously-moving entity must not
        // starve the Spawn re-announce -- it IS the late-joiner delivery, and
        // it carries the pose anyway.
        // An unread tick announces the stored pose, the last real one.
        if (now - o.lastAnnounceMs >= kKeepaliveMs) {
            if (locRead) { o.x = loc.X; o.y = loc.Y; o.z = loc.Z; o.yaw = yaw; }
            AnnounceOwned(s, o, now);
            ++i;
            continue;
        }
        if (!locRead) { ++i; continue; }   // no pose update this tick
        const float dx = loc.X - o.x, dy = loc.Y - o.y, dz = loc.Z - o.z;
        float dyaw = yaw - o.yaw;
        while (dyaw > 180.f) dyaw -= 360.f;
        while (dyaw < -180.f) dyaw += 360.f;
        if (dx * dx + dy * dy + dz * dz > kPoseSendDist * kPoseSendDist ||
            std::fabs(dyaw) > kPoseSendYawDeg) {
            o.x = loc.X; o.y = loc.Y; o.z = loc.Z; o.yaw = yaw;
            coop::net::OwnerEntityPosePayload p{};
            p.seq = o.seq; p.x = o.x; p.y = o.y; p.z = o.z; p.yaw = o.yaw;
            s->SendReliable(coop::net::ReliableKind::OwnerEntityPose, &p, sizeof(p));
        }
        ++i;
    }
}

bool FiniteVec(float x, float y, float z, float yaw) {
    return std::isfinite(x) && std::isfinite(y) && std::isfinite(z) && std::isfinite(yaw);
}

void OnSpawnMsg(const coop::net::OwnerEntitySpawnPayload& p, int senderPeerSlot) {
    if (!GT::IsGameThread()) { UE_LOGW("owner_entity: OnSpawnMsg off-GT -- dropping"); return; }
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->connected()) return;
    if (senderPeerSlot < 0 || senderPeerSlot >= static_cast<int>(coop::players::kMaxPeers)) return;
    if (!FiniteVec(p.x, p.y, p.z, p.yaw)) return;  // wire NaN/Inf guard
    if (p.classId >= kOwnerEntityClassCount) {
        UE_LOGW("owner_entity: OnSpawnMsg unknown classId=%u -- dropping", p.classId);
        return;
    }
    const uint32_t key = Key(senderPeerSlot, p.seq);
    auto it = g_mirrors.find(key);
    if (it != g_mirrors.end()) {
        // Keepalive re-announce of a known entity: refresh the pose.
        if (R::IsLiveByIndex(it->second.actor, it->second.idx)) {
            E::SetActorLocationAndRotation(it->second.actor, {p.x, p.y, p.z}, {0.f, p.yaw, 0.f});
            return;
        }
        coop::npc_mirror_brain::UnmarkMirror(it->second.idx, it->second.serial);
        g_mirrors.erase(it);   // dead mirror (engine reclaim) -- respawn below
    }
    // SECURITY: kMaxOwned bounds the SEND side (g_owned above) --
    // it constrains OUR sender, not a hostile peer's. The receive path spawned a REAL actor for
    // every unseen (slot, seq), so one peer could walk seq and force 65 536 spawns; and this kind is
    // on the relay whitelist, so it froze every client too. Enforce the same intent where the actor
    // is actually created. Counted from the map rather than a side counter: g_mirrors is erased on
    // several paths, and a parallel counter would drift out of step with it.
    {
        size_t fromSender = 0;
        for (const auto& kv : g_mirrors)
            if (SlotOfKey(kv.first) == senderPeerSlot) ++fromSender;
        if (fromSender >= kMaxOwned) {
            UE_LOGW("owner_entity: slot %d already has %zu mirrors (cap %zu) -- refusing spawn "
                    "seq=%u", senderPeerSlot, fromSender, kMaxOwned, p.seq);
            return;
        }
    }
    // The class comes from this peer's own id table, not from a wire name: the table is the bound. A class this
    // peer has not loaded loads inside the per-tick budget; past it the spawn is parked and runs next tick.
    if (g_uncopyable[p.classId]) return;
    const auto resolved = ue_wrap::class_resolve::ResolveClass(kOwnerEntityClasses[p.classId],
                                                              ue_wrap::class_resolve::AnyFamily(),
                                                              ue_wrap::class_resolve::Load::Budgeted);
    if (resolved.state == ue_wrap::class_resolve::ClassState::Pending) {
        // No element id here, so no bind_wait mark: the wait is cancelled by the (slot, seq) the destroy carries.
        coop::element::class_load_wait::Park("OwnerEntitySpawn", kOwnerEntityClasses[p.classId], key,
                                             [p, senderPeerSlot] { OnSpawnMsg(p, senderPeerSlot); });
        return;
    }
    void* cls = resolved.cls;
    if (!cls) return;  // absent here: said once by the resolver, and the sender's keepalive re-delivery is refused alike
    // Resolve-once static (GT-only path): the GameplayStatics CDO.
    static void* s_gsCdo = R::FindClassDefaultObject(P::name::GameplayStaticsClass);
    void* gsCdo = s_gsCdo;
    void* worldCtx = E::GetWorldContext();
    if (!gsCdo || !worldCtx || !g_beginDeferredFn || !g_finishSpawnFn) return;

    ue_wrap::FTransform xform{};
    E::RotatorToQuat(0.f, p.yaw, 0.f, xform.RotX, xform.RotY, xform.RotZ, xform.RotW);
    xform.TX = p.x; xform.TY = p.y; xform.TZ = p.z;
    xform.SX = xform.SY = xform.SZ = 1.f;
    constexpr uint8_t kAlwaysSpawn = 1;
    void* spawned = nullptr;
    int32_t idx = -1;
    int32_t serial = 0;
    {
        // The scope keeps this spawn out of every spawn catch that asks, ours among
        // them: the receiver's own spawn is never recorded or announced.
        coop::prop_echo_suppress::ScopedMirrorSpawn scope;
        ue_wrap::ParamFrame begin(g_beginDeferredFn.Fn());
        if (!begin.valid()) return;
        begin.Set<void*>(L"WorldContextObject", worldCtx);
        begin.Set<void*>(L"ActorClass", cls);
        begin.SetRaw(L"SpawnTransform", &xform, sizeof(xform));
        begin.Set<uint8_t>(L"CollisionHandlingOverride", kAlwaysSpawn);
        begin.Set<void*>(L"Owner", nullptr);
        if (!ue_wrap::Call(gsCdo, begin)) return;
        spawned = begin.Get<void*>(L"ReturnValue");
        if (!spawned) {
            UE_LOGW("owner_entity: mirror BeginDeferred null for slot=%d seq=%u", senderPeerSlot, p.seq);
            return;
        }
        // Collision OFF in the DEFERRED window: BeginPlay and the
        // initial overlap update run INSIDE FinishSpawningActor -- a viewer
        // standing at the wire transform must not be overlap-killed by the
        // killsphere during that one frame.
        E::SetActorEnableCollision(spawned, false);
        // Marked before the Finish too: BeginPlay runs inside it, and the graph watches refuse by the mark.
        coop::npc_mirror_brain::PrepareBirth(spawned);
        idx = R::InternalIndexOf(spawned);
        serial = R::SlotSerial(idx);
        ue_wrap::ParamFrame finish(g_finishSpawnFn.Fn());
        if (!finish.valid()) {
            DestroyMirrorActor(spawned, idx, serial);
            return;
        }
        finish.Set<void*>(L"Actor", spawned);
        finish.SetRaw(L"SpawnTransform", &xform, sizeof(xform));
        if (!ue_wrap::Call(gsCdo, finish)) {
            DestroyMirrorActor(spawned, idx, serial);
            return;
        }
    }
    // PARK the copy: the actor's and its movement's ticks off (collision went off before the Finish). Its timers are
    // not ticks; the mark above is what keeps the bodies they enter from deciding anything.
    ue_wrap::puppet::DisableCharacterTicks(spawned);
    if (!StopRadiation(spawned)) {
        g_uncopyable[p.classId] = true;
        UE_LOGE("owner_entity: the radiation of a '%ls' copy could not be stopped -- it is destroyed, and no other copy "
                "of the class is made", kOwnerEntityClasses[p.classId]);
        DestroyMirrorActor(spawned, idx, serial);
        return;
    }
    g_mirrors[key] = Mirror{spawned, idx, serial};
    UE_LOGI("owner_entity: mirror '%ls' materialized for slot=%d seq=%u at (%.0f,%.0f,%.0f) "
            "(brain-parked, collision-off)",
            kOwnerEntityClasses[p.classId], senderPeerSlot, p.seq, p.x, p.y, p.z);
}

void OnPoseMsg(const coop::net::OwnerEntityPosePayload& p, int senderPeerSlot) {
    if (!GT::IsGameThread()) return;
    if (!FiniteVec(p.x, p.y, p.z, p.yaw)) return;  // wire NaN/Inf guard
    auto it = g_mirrors.find(Key(senderPeerSlot, p.seq));
    if (it == g_mirrors.end()) return;  // unknown: the keepalive Spawn re-delivers
    if (!R::IsLiveByIndex(it->second.actor, it->second.idx)) {
        coop::npc_mirror_brain::UnmarkMirror(it->second.idx, it->second.serial);
        g_mirrors.erase(it);
        return;
    }
    E::SetActorLocationAndRotation(it->second.actor, {p.x, p.y, p.z}, {0.f, p.yaw, 0.f});
}

void OnDestroyMsg(const coop::net::OwnerEntityDestroyPayload& p, int senderPeerSlot) {
    if (!GT::IsGameThread()) return;
    // HOST-fanned leaver teardown: a client has no transport edge
    // for ANOTHER client's slot, so the host re-keys the teardown via
    // originSlot. Only the HOST (transport slot 0) may speak for another slot.
    int slot = senderPeerSlot;
    if (p.originSlot != 0 && senderPeerSlot == 0) slot = p.originSlot;
    if (p.seq == 0) {  // wildcard: every entity of that slot (the leaver teardown)
        OnPeerLeftSlot(slot);
        return;
    }
    // A spawn still waiting on its class's load under this (slot, seq) ends here: it is never spawned. This lane
    // has no element id, so no BIND-WAIT mark: a pose for the entity finds no mirror and drops, as before.
    if (coop::element::class_load_wait::Cancel("OwnerEntitySpawn", Key(slot, p.seq))) {
        UE_LOGI("owner_entity: slot=%d seq=%u -- its spawn was waiting on a class load and is cancelled; it will "
                "never spawn", slot, p.seq);
        return;
    }
    auto it = g_mirrors.find(Key(slot, p.seq));
    if (it == g_mirrors.end()) return;
    DestroyMirrorActor(it->second.actor, it->second.idx, it->second.serial);
    g_mirrors.erase(it);
    UE_LOGI("owner_entity: mirror slot=%d seq=%u destroyed (owner announced death)",
            slot, p.seq);
}

void OnPeerLeftSlot(int slot) {
    if (!GT::IsGameThread()) return;
    if (slot <= 0 || slot >= static_cast<int>(coop::players::kMaxPeers)) return;
    int destroyed = 0;
    for (auto it = g_mirrors.begin(); it != g_mirrors.end();) {
        if (static_cast<int>(it->first >> 16) == slot) {
            DestroyMirrorActor(it->second.actor, it->second.idx, it->second.serial);
            it = g_mirrors.erase(it);
            ++destroyed;
        } else {
            ++it;
        }
    }
    if (destroyed > 0)
        UE_LOGI("owner_entity: destroyed %d mirror(s) of departed slot %d", destroyed, slot);
    // The departed slot's spawns still waiting on a class load are never spawned.
    const size_t cancelled = coop::element::class_load_wait::CancelIf(
        "OwnerEntitySpawn", [slot](uint32_t k) { return SlotOfKey(k) == slot; });
    if (cancelled > 0)
        UE_LOGI("owner_entity: %zu spawn(s) of departed slot %d were waiting on a class load and are cancelled",
                cancelled, slot);
    // HOST: the other clients have no transport edge for this slot -- fan the
    // teardown out on the leaver's behalf (wildcard seq=0 + originSlot).
    auto* s = g_session.load(std::memory_order_acquire);
    if (s && s->connected() && s->role() == coop::net::Role::Host) {
        coop::net::OwnerEntityDestroyPayload d{};
        d.seq = 0;
        d.originSlot = static_cast<uint8_t>(slot);
        s->SendReliable(coop::net::ReliableKind::OwnerEntityDestroy, &d, sizeof(d));
    }
}

void OnDisconnect(coop::subsystems::DisconnectEdge edge) {
    // Mirrors are OUR spawned actors -- they must not linger into SP. The
    // fanout runs on the game thread (net_pump teardown).
    if (GT::IsGameThread()) {
        for (auto& kv : g_mirrors) DestroyMirrorActor(kv.second.actor, kv.second.idx, kv.second.serial);
    }
    g_mirrors.clear();
    if (edge == coop::subsystems::DisconnectEdge::LastPeerLeft) return;  // the host's own entities stay recorded
    g_owned.clear();
    g_session.store(nullptr, std::memory_order_release);
    if (g_catchArmed) {
        ue_wrap::ufunction_hook::SetArmed(g_finishSpawnFn.Fn(), &OnSpawnFinished, false);
        g_catchArmed = false;
    }
}

namespace dev {
uint16_t OwnedSeq(const void* actor) {
    for (const Owned& o : g_owned)
        if (actor && o.actor == actor) return o.seq;
    return 0;
}
void* MirrorActor(int ownerSlot, uint16_t seq) {
    const auto it = g_mirrors.find(Key(ownerSlot, seq));
    return it != g_mirrors.end() && R::IsLiveByIndex(it->second.actor, it->second.idx) ? it->second.actor : nullptr;
}
int MirrorCount() {
    int n = 0;
    for (const auto& kv : g_mirrors)
        if (R::IsLiveByIndex(kv.second.actor, kv.second.idx)) ++n;
    return n;
}
bool OwnedHeld(uint16_t seq) {
    for (const Owned& o : g_owned)
        if (o.seq == seq) return true;
    return false;
}
bool OwnedPending(uint16_t seq) {
    for (const Owned& o : g_owned)
        if (o.seq == seq) return o.ended;
    return false;
}
bool MirrorHeld(int ownerSlot, uint16_t seq) { return g_mirrors.count(Key(ownerSlot, seq)) != 0; }
void DropOwnedRow(uint16_t seq) {
    for (size_t i = 0; i < g_owned.size(); ++i) {
        if (g_owned[i].seq != seq) continue;
        if (!DropOwned(g_session.load(std::memory_order_acquire), i)) g_owned[i].ended = true;
        return;
    }
}
}  // namespace dev

}  // namespace coop::owner_entity_sync
