// coop/world/world_actor_sync.cpp -- see coop/world/world_actor_sync.h. The host-authoritative
// mirror of the non-character event actors (the saucers, the mothership, the jellyfish): the
// class list, the host enrolment, the destroy observer, the pose stream and the lifecycle in one
// TU, with the client receiver in world_actor_mirror.cpp; the host and client paths share the
// module-resolved UFunction pointers. Identity is the class name, compared with the list as
// FNames, not a resolved UClass set: event classes load lazily when their event approaches,
// while a class's FName is readable the instant it exists. Leaf names, exactly; a subclass
// that surfaces is curated into the allowlist.

#include "coop/world/world_actor_sync.h"
#include "coop/creatures/wasp_hunt.h"  // whom a swarm flies at, and how long it lives
#include "coop/world/ufo_sync.h"

#include "world_actor_detail.h"  // co-located private header (src tree, not include/)

#include "coop/creatures/firetank_sync.h"  // the Firetank's and its box's birth values
#include "coop/creatures/piramid_sync.h"  // the piramid heading

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/hexpillar_red.h"  // [dev] red `walk`
#include "coop/dev/hole_red.h"  // [dev] red `parts`
#include "coop/items/coingun_sync.h"   // the coin birth value
#include "coop/session/host_world_settle.h"
#include "coop/world/world_actor_fire.h"   // the ground fire's birth vars
#include "coop/world/world_actor_hexpillar.h"  // a basalt pillar's growth
#include "coop/element/element_deleter.h"
#include "coop/element/mirror_manager.h"
#include "coop/element/mirror_managers.h"  // PropMirrors/NpcMirrors/WaMirrors
#include "coop/element/registry.h"
#include "coop/element/world_actor.h"
#include "coop/element/identity_destroy.h"  // RetireMirror (the single destroy funnel, Inc B)
#include "coop/net/protocol.h"
#include "coop/net/session.h"

#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/world/greenfire.h"
#include "ue_wrap/world/hexpillar.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/world_instances.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>   // memcpy
#include <cwchar>    // wcscmp
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace coop::world_actor_sync {
namespace {

// The lane's per-actor lines (a spawn, a bind, a destroy) are said for the first sixty of a session: a hosted shot enrols one a
// press, so they would otherwise pass 1 Hz.
bool WaLineSaid() {
    static uint32_t n = 0;
    return ++n <= 60;
}


namespace P  = ue_wrap::profile;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace GT = ue_wrap::game_thread;

UE_FACT_FN(kRowBeginDeferredSpawn, "world_actor_sync", L"GameplayStatics", L"BeginDeferredActorSpawnFromClass",
           Declared);
UE_FACT_FN(kRowK2DestroyActor, "world_actor_sync", L"Actor", L"K2_DestroyActor", Declared);

std::atomic<coop::net::Session*> g_session{nullptr};
inline coop::net::Session* LoadSession() { return g_session.load(std::memory_order_acquire); }

std::atomic<bool> g_installed{false};
// True if Install permanently disabled the lifecycle (no K2_DestroyActor, or the observer
// table full); the host broadcast gates on it, so a partial install never leaks Elements.
std::atomic<bool> g_disabledThisProcess{false};

// The spawn path, resolved once at Install, for the client materialise.
void*   g_spawnFn = nullptr;
int32_t g_spawnReturnParamOff = -1;
void*   g_finishSpawnFn = nullptr;
void*   g_gsCdo = nullptr;
void*   g_k2DestroyFn = nullptr;

// The canonical owner of every WorldActor element; a process holds host elements or client
// mirrors, never both, as with NPCs.
using coop::element::WaMirrors;   // canonical accessor (coop/element/mirror_managers.h)

// The host-side reverse lookup, live actor to eid, the destroy gate. Guarded by a leaf lock, never
// nested under the registry mutex (the destroy path releases it before the take).
std::mutex g_actorToWaIdMutex;
std::unordered_map<void*, coop::element::ElementId> g_actorToWaId;
const wchar_t* g_devHeld = nullptr;  // [dev] the class a drill holds back from enrolment; game thread

// Developer red arms: fireball_C (config_registry_rows_dev_shots.inc), fallingBody_C (config_registry_rows_dev_fallbody.inc),
// holeBottom_C (hole_red=parts) or greenfire_C (own_roll_red=fire_birth) is off the allowlist, so the host's is never enrolled
// and no mirror of it reaches a peer. Each flag is read once and the test runs only after a class-name match.
bool AllowlistEntryOff(const wchar_t* entry) {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::shots_fireball_enrol_off);
    static const bool body = coop::config::ResolveFlag(::coop::config_registry::rows::falling_body_off);
    static const bool fire = coop::config::ResolveEnum(::coop::config_registry::rows::own_roll_red) == "fire_birth";
    return (s && std::wcscmp(entry, L"fireball_C") == 0) || (body && std::wcscmp(entry, L"fallingBody_C") == 0) ||
           (fire && std::wcscmp(entry, ue_wrap::greenfire::kClass) == 0) ||
           (std::wcscmp(entry, L"holeBottom_C") == 0 && coop::dev::hole_red::Is("parts"));
}

// The allowlist's names as engine FNames, made on the first call: a compare is two integers, and every birth on a host and
// on a guest asks.
const std::array<R::FName, P::name::kWorldActorAllowlistSize>& ListedNames() {
    static const auto s_names = [] {
        std::array<R::FName, P::name::kWorldActorAllowlistSize> names{};
        for (size_t i = 0; i < names.size(); ++i)
            names[i] = ue_wrap::fname_utils::StringToFName(P::name::kWorldActorAllowlist[i]);
        return names;
    }();
    return s_names;
}

// The wire class-name trust gate for the client receiver.
bool IsAllowlistedClassNameW(const std::wstring& nm) {
    for (size_t i = 0; i < P::name::kWorldActorAllowlistSize; ++i)
        if (nm == P::name::kWorldActorAllowlist[i] && !AllowlistEntryOff(P::name::kWorldActorAllowlist[i])) return true;
    return false;
}

// The birth blob, one helper for both producers. The blob is opaque to this lane (the
// receiving class decodes its own bytes), and a class with nothing to carry ships a zero
// length, which the receiver reads as leave the CDO alone; a class that cannot be read logs
// instead, so zero can never mean both nothing-to-carry and read-failed. The coin's points
// are the only birth value this lane carries; piramid2_C's spawner reference and
// soltomiaCleaning_C's door-jam names are set in the deferred window and not carried, with
// unmeasured consequences for those mirrors. Takes the UClass rather than a rendered name:
// both call sites hold the class, and rendering it cost an engine string per element on the
// connect snapshot, which the repair path re-fires per slot.
void FillBirthBlob(coop::net::WorldActorSpawnPayload& p, void* cls, void* actor) {
    p.birthLen = 0;
    static_assert(coop::firetank_sync::kBirthMax <= sizeof(p.birth), "the Firetank's birth must fit the blob");
    if (const uint8_t n = coop::firetank_sync::ReadBirth(actor, p.birth)) {  // a Firetank's flame, or its box's fall
        p.birthLen = n;
        return;
    }
    if (actor && coop::world_actor_fire::IsFireClass(cls)) {   // a ground fire: its box, its size and its rate
        static_assert(coop::world_actor_fire::kBirthBytes <= sizeof(p.birth), "the fire's birth vars must fit the blob");
        // The fire drill's red arm: the fire is sent with no birth content, so its mirror is made with the class defaults.
        static const bool sBirthOff = coop::config::ResolveFlag(coop::config_registry::rows::fire_birth_off);
        if (sBirthOff) return;
        if (coop::world_actor_fire::ReadBirth(actor, p.birth))
            p.birthLen = static_cast<uint8_t>(coop::world_actor_fire::kBirthBytes);
        else
            UE_LOGW("world-actor: fire_C eid=%u -- its spawn vars are UNREADABLE, sending no birth content. The mirror will be born "
                    "at the class defaults; this is a reflection failure, not an absent value.", p.elementId);
        return;
    }
    if (actor && ue_wrap::hexpillar::IsClass(cls)) {   // a basalt pillar: its growth
        static_assert(coop::world_actor_hexpillar::kBirthBytes <= sizeof(p.birth), "the pillar's growth must fit the blob");
        if (coop::world_actor_hexpillar::ReadBirth(actor, p.birth))
            p.birthLen = static_cast<uint8_t>(coop::world_actor_hexpillar::kBirthBytes);
        else
            UE_LOGW("world-actor: hexpillar_C eid=%u is sent without its growth", p.elementId);
        return;
    }
    if (actor && ue_wrap::greenfire::IsClass(cls)) {   // the green fire: the touches it has left
        int32_t left = 0;
        static_assert(sizeof(left) <= sizeof(p.birth), "the green fire's count must fit the blob");
        if (ue_wrap::greenfire::ReadTouches(actor, left)) {
            std::memcpy(p.birth, &left, sizeof(left));
            p.birthLen = static_cast<uint8_t>(sizeof(left));
        } else {
            UE_LOGW("world-actor: greenfire_C eid=%u is sent without its count", p.elementId);
        }
        return;
    }
    if (actor && R::NameEquals(R::NameOf(cls), coop::wasp_hunt::kSwarmClass)) {   // a wasp swarm: the seconds it lives
        static_assert(coop::wasp_hunt::kBirthBytes <= sizeof(p.birth), "a swarm's life must fit the blob");
        if (coop::wasp_hunt::ReadBirth(actor, p.birth))
            p.birthLen = coop::wasp_hunt::kBirthBytes;
        else
            UE_LOGW("world-actor: waspSwarm_C eid=%u is sent without its life", p.elementId);
        return;
    }
    if (!actor || !coop::coingun_sync::IsCoinClass(cls)) return;
    const int32_t pts = coop::coingun_sync::ReadCoinPoints(actor);
    if (pts < 0) {
        UE_LOGW("world-actor: baocoin_C eid=%u -- points UNREADABLE, sending no birth content. The "
                "mirror will be born at the CDO default and paint the wrong colour; this is a "
                "reflection failure, not an absent value.", p.elementId);
        return;
    }
    static_assert(sizeof(pts) <= sizeof(p.birth), "the coin's birth value must fit the blob");
    std::memcpy(p.birth, &pts, sizeof(pts));
    p.birthLen = static_cast<uint8_t>(sizeof(pts));
}

// Releases the tracked actor's Element and broadcasts the destroy, by an O(1) hash gate on the reverse map; `why` names the
// caller in the log. False when the actor is not tracked.
bool ReleaseActor(void* self, const char* why) {
    if (!self) return false;
    coop::element::ElementId eid = coop::element::kInvalidId;
    {
        std::lock_guard<std::mutex> lk(g_actorToWaIdMutex);
        auto it = g_actorToWaId.find(self);
        if (it == g_actorToWaId.end()) return false;  // not a WA we track
        eid = it->second;
        g_actorToWaId.erase(it);
    }
    coop::element::RetireMirror(eid);
    if (WaLineSaid()) UE_LOGI("world-actor[host %s]: actor=%p WorldActor eid=%u released (deferred)", why, self, eid);
    auto* s = LoadSession();
    if (!s || !s->connected() || s->role() != coop::net::Role::Host) return true;
    coop::net::EntityDestroyPayload p{};
    p.elementId = static_cast<uint32_t>(eid);
    if (!s->SendReliable(coop::net::ReliableKind::WorldActorDestroy, &p, sizeof(p)))
        UE_LOGW("world-actor[host %s]: SendReliable(WorldActorDestroy) failed for eid=%u", why, eid);
    return true;
}

// The K2_DestroyActor PRE observer.
void WorldActorDestroy_PRE(void* self, void* /*function*/, void* /*params*/) { ReleaseActor(self, "destroy PRE"); }

// What stood in the host's world before its session (the save's, or born before hosting) was never seen by the birth
// catch: the Erie family's drags, chop and rise (the living Erie is a creature, coop/creatures/npc_world_enum), the basalt
// pillars, the Hole's bottom and its Igetis, the snowmen and the green fire. The join snapshot carries what is enrolled here.
// The game saves all of the Erie's but the chop, and a guest's own save load of the others is refused (coop/world/shared_births).
constexpr const wchar_t* kSnowman = L"snowman_C";
constexpr const wchar_t* kStandingClasses[] = {
    L"erieDrag_C", L"erieDrag_evil_C", L"erieDrag_good_C", L"erieChop_C", L"erieRise_C",
    ue_wrap::hexpillar::kClass, L"holeBottom_C", L"igetis_C", kSnowman, ue_wrap::greenfire::kClass};

bool g_standingWalked = false;   // HOST: this session's walk over what stood has run. Game thread.

// It waits for the host's world to settle: a world still coming up has not borne all a save load makes, and the walk does
// not run again by itself, so what it missed would be on no guest. A guest's join capture waits for the same settle.
void EnrollStanding() {
    if (g_standingWalked || !IsInstalled() || !coop::host_world_settle::Settled()) return;
    g_standingWalked = true;
    // The drills' red arms: one lane's standing actors are left out.
    static const bool snowmenOff = coop::config::ResolveFlag(::coop::config_registry::rows::snowman_standing_off);
    const bool pillarsOff = coop::dev::hexpillar_red::Is("walk");
    for (const wchar_t* cls : kStandingClasses) {
        if (snowmenOff && std::wcscmp(cls, kSnowman) == 0) continue;
        if (pillarsOff && std::wcscmp(cls, ue_wrap::hexpillar::kClass) == 0) continue;
        std::vector<void*> standing;
        ue_wrap::world_instances::ForEach(
            cls, [](void* ctx, void* actor) { static_cast<std::vector<void*>*>(ctx)->push_back(actor); }, &standing);
        int enrolled = 0;
        for (void* actor : standing)
            if (coop::element::Registry::Get().EidForActor(actor) == coop::element::kInvalidId && HostEnroll(actor))
                ++enrolled;
        if (enrolled) UE_LOGI("world-actor: HOST %d standing %ls enrolled", enrolled, cls);
    }
}

}  // namespace

bool IsListed(void* cls) {
    if (!cls) return false;
    const R::FName& nm = R::NameOf(cls);
    const auto& names = ListedNames();
    for (size_t i = 0; i < names.size(); ++i)
        if (names[i].ComparisonIndex == nm.ComparisonIndex && names[i].Number == nm.Number)
            return !AllowlistEntryOff(P::name::kWorldActorAllowlist[i]);
    return false;
}

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    detail::ListenForWorldChange();  // a latched one-time registration
    if (g_installed.load(std::memory_order_acquire)) return;
    // The unresolved-window retries are throttled. Unlike npc_sync this waits only for the
    // engine-core spawn path, not the actor classes, so it resolves promptly.
    static int s_retry = 0;
    if (s_retry > 0) { --s_retry; return; }

    void* gsCls = R::FindClass(P::name::GameplayStaticsClass);
    if (!gsCls) { s_retry = 60; return; }
    const ue_wrap::facts::Resolved spawn = ue_wrap::facts::Resolve(kRowBeginDeferredSpawn);
    void* fn = spawn.Fn();
    if (!fn) {
        UE_LOGW("world-actor: %ls.%ls UFunction not found -- disabled permanently",
                P::name::GameplayStaticsClass, P::name::BeginDeferredSpawnFn);
        g_installed.store(true, std::memory_order_release);
        return;
    }
    const int32_t retOff = R::FindParamOffset(fn, L"ReturnValue");
    if (retOff < 0) {
        UE_LOGW("world-actor: BeginDeferred has no ReturnValue param -- disabled");
        g_installed.store(true, std::memory_order_release);
        return;
    }
    void* finishFn = R::FindFunction(gsCls, P::name::FinishSpawningActorFn);
    void* gsCdo    = R::FindClassDefaultObject(P::name::GameplayStaticsClass);
    const ue_wrap::facts::Resolved destroy = ue_wrap::facts::Resolve(kRowK2DestroyActor);
    void* destroyFn = destroy.Fn();
    if (!finishFn || !gsCdo || !destroyFn) {
        // The lifecycle cannot close without K2_DestroyActor, and the client materialise needs
        // finish and the CDO; without a guaranteed destroy observer Elements would leak, so the
        // process is disabled (the WA still spawns locally on the host; it just does not sync).
        g_disabledThisProcess.store(true, std::memory_order_release);
        g_installed.store(true, std::memory_order_release);
        UE_LOGE("world-actor: cannot resolve finish/CDO/K2_DestroyActor (finish=%p cdo=%p destroy=%p) "
                "-- WorldActor sync DISABLED for process lifetime", finishFn, gsCdo, destroyFn);
        return;
    }
    g_spawnFn = fn;
    g_spawnReturnParamOff = retOff;
    g_finishSpawnFn = finishFn;
    g_gsCdo = gsCdo;
    g_k2DestroyFn = destroyFn;

    if (!GT::RegisterPreObserver(destroy, &WorldActorDestroy_PRE)) {
        g_disabledThisProcess.store(true, std::memory_order_release);
        UE_LOGE("world-actor: RegisterPreObserver FAILED for K2_DestroyActor -- WA sync DISABLED");
    } else {
        UE_LOGI("world-actor: registered the K2_DestroyActor PRE observer (lifecycle close); %zu listed names; "
                "NAME-matched, lazy-load-safe", P::name::kWorldActorAllowlistSize);
    }
    g_installed.store(true, std::memory_order_release);
}

bool IsInstalled() { return g_installed.load(std::memory_order_acquire); }

void TickPoseStream() {
    // Host only: read each live WA's transform each tick and publish one pose batch for the net
    // thread to fan out, so the client mirrors move; an empty batch clears it. Game thread. The
    // lifecycle runs while hosting, alone included, and only the publish is peer-dependent: a WA
    // tracked while alone that self-destroys while alone must dead-retire then, or the join
    // snapshot would iterate a corpse.
    auto* s = LoadSession();
    if (!s || s->role() != coop::net::Role::Host) return;
    if (s->running()) EnrollStanding();
    const bool connected = s->connected();

    static std::vector<coop::element::WorldActor*> elems;
    WaMirrors().Snapshot(elems);
    static std::vector<coop::net::WorldActorPoseSnapshot> batch;
    batch.clear();

    // The pose-walk dead-retire: a WA's event-end destroy is often a self K2_DestroyActor the PRE
    // observer never sees (a native self-call; piramid2_C's end branch is one). An actor that
    // reads dead here is terminal, so the lifecycle closes exactly as the PRE would: the
    // reverse-map erase, the retire, the destroy broadcast.
    struct DeadWa { void* actor; coop::element::ElementId eid; };
    std::vector<DeadWa> dead;

    int truncated = 0;
    for (coop::element::WorldActor* el : elems) {
        if (!el) continue;
        void* actor = el->GetActor();
        if (!actor) continue;
        if (!el->HoldsLive(actor)) {    // gone: it destroyed itself
            dead.push_back({actor, el->GetId()});
            continue;
        }
        if (!connected) continue;  // no peers: lifecycle-only pass, no batch to build
        // None of them moves: a field of pillars would read two dispatches each.
        if (el->GetTypeName() == "hexpillar_C" || el->GetTypeName() == "greenfire_C" || el->GetTypeName() == "saltpile_C" ||
            el->GetTypeName() == "halloweenPumpkin_C")
            continue;
        // The cap check comes first: the location and rotation reads are each a full ProcessEvent
        // dispatch with a heap allocation, so hoisting them above the check makes the walk cost two
        // dispatches per live WA per tick, unbounded in exactly the population this feature
        // creates, since coins never despawn.
        if (static_cast<int>(batch.size()) >= coop::net::kMaxWorldActorBatchEntries) { ++truncated; continue; }
        ue_wrap::FVector loc{};
        ue_wrap::FRotator rot{};
        if (!E::TryGetActorLocation(actor, loc) || !E::TryGetActorRotation(actor, rot)) continue;   // no pose this tick
        // The delta gate saves wire bytes, not slots: a resting actor is not re-sent. It runs after
        // the cap, so the sent pose is only recorded for a pose about to be batched; recorded
        // before truncation, an actor whose final resting tick was the truncated one would latch
        // that pose as sent and freeze its mirror mid-flight.
        if (!el->PoseChangedSinceLastSend(loc, rot)) continue;
        coop::net::WorldActorPoseSnapshot snap{};
        snap.elementId = static_cast<uint32_t>(el->GetId());
        snap.x = loc.X; snap.y = loc.Y; snap.z = loc.Z;
        snap.pitch = ue_wrap::NormalizeAxis(rot.Pitch);
        snap.yaw   = ue_wrap::NormalizeAxis(rot.Yaw);
        snap.roll  = ue_wrap::NormalizeAxis(rot.Roll);
        // The auxiliary yaw, the class-specific visible heading: piramid2_C keeps its root at yaw 0
        // and turns its movement arrow instead (the anim blueprint orients the body off it), so
        // that is streamed, including the post-stop easing no position delta can see. Other
        // classes: facing is the actor yaw.
        snap.auxYaw = snap.yaw;
        if (el->GetTypeName() == "piramid2_C") {
            float hy = 0.f;
            if (coop::piramid_sync::ReadHostHeadingYaw(actor, hy))
                snap.auxYaw = ue_wrap::NormalizeAxis(hy);
            // The head axis, the idle look target; zeros when unresolved, which the client apply
            // treats as no value.
            coop::piramid_sync::ReadHostRelLook(actor, snap.auxX, snap.auxY, snap.auxZ);
            // The chase axis, the live wisp-target identity (0 is idle); the mirror selects the
            // native chase look-at branch with it.
            snap.auxTargetEid = coop::piramid_sync::ReadHostWispTargetEid(actor);
        }
        batch.push_back(snap);
    }
    for (const DeadWa& d : dead) {
        {
            std::lock_guard<std::mutex> lk(g_actorToWaIdMutex);
            g_actorToWaId.erase(d.actor);
        }
        coop::element::RetireMirror(d.eid);
        UE_LOGI("world-actor[host dead-retire]: eid=%u actor no longer live (PE-invisible "
                "self-destroy) -- released%s", static_cast<uint32_t>(d.eid),
                connected ? " + broadcasting destroy" : " (alone: nothing to broadcast)");
        if (!connected) continue;  // a joiner never learned this eid -- no destroy to send
        coop::net::EntityDestroyPayload dp{};
        dp.elementId = static_cast<uint32_t>(d.eid);
        if (!s->SendReliable(coop::net::ReliableKind::WorldActorDestroy, &dp, sizeof(dp)))
            UE_LOGW("world-actor[host dead-retire]: SendReliable(WorldActorDestroy) failed for eid=%u",
                    static_cast<uint32_t>(d.eid));
    }
    // The host-read trace, 1 Hz while anything streams: the exact coordinates this tick read off
    // each live actor, what the net thread serialises. If these move while the client's applied
    // pose does not, the break is downstream; if they are frozen at spawn, the host read is the
    // break.
    if (!batch.empty()) {
        static long long s_lastReadTraceMs = 0;
        const long long nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
        if (nowMs - s_lastReadTraceMs >= 1000) {
            s_lastReadTraceMs = nowMs;
            for (const auto& snap : batch)
                UE_LOGI("[WA-TRACE host-read] eid=%u loc=(%.0f,%.0f,%.0f) yaw=%.1f aux=%.1f (n=%zu connected=%d)",
                        snap.elementId, snap.x, snap.y, snap.z, snap.yaw, snap.auxYaw, batch.size(), connected ? 1 : 0);
        }
    }
    if (!connected) return;  // publish is peer-dependent
    if (truncated > 0) {
        static bool s_warned = false;
        if (!s_warned) { s_warned = true;
            UE_LOGW("world-actor-pose: >%d WAs this tick -- %d truncated (raise kMaxWorldActorBatchEntries)",
                    coop::net::kMaxWorldActorBatchEntries, truncated); }
    }
    static bool s_loggedFirst = false;
    if (!batch.empty() && !s_loggedFirst) { s_loggedFirst = true;
        UE_LOGI("world-actor-pose: streaming %zu WorldActor(s) -> peers (first batch)", batch.size()); }
    s->SetLocalWorldActorPoseBatch(batch);  // by const-ref copy; our static `batch` keeps its buffer
}

// Mirror identity and the materialisation window (see world_actor_sync.h).
namespace {
std::mutex g_mirrorActorsMu;
std::unordered_map<void*, ue_wrap::reflection::SlotId> g_mirrorActors;   // live wire-materialized mirrors on this peer
thread_local int t_materializeDepth = 0;       // nested is impossible today; a counter is still free
}  // namespace

bool IsMirroredActor(void* actor) {
    if (!actor) return false;
    std::lock_guard<std::mutex> lk(g_mirrorActorsMu);
    const auto it = g_mirrorActors.find(actor);
    if (it == g_mirrorActors.end()) return false;
    if (ue_wrap::reflection::IsSlotStill(actor, it->second)) return true;
    g_mirrorActors.erase(it);   // another object stands at a dead mirror's address
    return false;
}

void ClearMirrorActors() {
    // A wire destroy erases one entry; a disconnect or world teardown K2-destroys the mirrors and drains
    // the table, so the map is cleared here too.
    std::lock_guard<std::mutex> lk(g_mirrorActorsMu);
    g_mirrorActors.clear();
}

void NoteMirrorActor(void* actor, bool add) {
    if (!actor) return;
    const ue_wrap::reflection::SlotId slot = add ? ue_wrap::reflection::SlotOf(actor) : ue_wrap::reflection::SlotId{};
    std::lock_guard<std::mutex> lk(g_mirrorActorsMu);
    if (add) g_mirrorActors[actor] = slot;
    else     g_mirrorActors.erase(actor);
}

// Thread-local alongside the depth, saved and restored rather than assigned, so a nested
// materialisation cannot leave the outer scope naming the inner one's eid.
thread_local unsigned int t_materializeEid = 0;
thread_local void* t_materializeActor = nullptr;

unsigned int MaterializingEid() { return t_materializeDepth > 0 ? t_materializeEid : 0u; }
void* MaterializingActor()      { return t_materializeDepth > 0 ? t_materializeActor : nullptr; }
void NoteMaterializingActor(void* actor) {
    if (t_materializeDepth > 0) t_materializeActor = actor;
}

MaterializeScope::MaterializeScope(unsigned int eid)
    : prevEid_(t_materializeEid), prevActor_(t_materializeActor) {
    ++t_materializeDepth;
    t_materializeEid   = eid;
    t_materializeActor = nullptr;   // not produced yet -- BeginDeferred publishes it
}
MaterializeScope::~MaterializeScope() {
    --t_materializeDepth;
    t_materializeEid   = prevEid_;
    t_materializeActor = prevActor_;
}

unsigned int HostEnroll(void* actor) {
    // Hosting-gated, not connected-gated: a WA spawned while the host is alone must still be
    // tracked, since the join snapshot delivers it to a later joiner; only the broadcast is
    // peer-dependent.
    auto* s = LoadSession();
    if (!s || s->role() != coop::net::Role::Host) return 0;
    if (!g_installed.load(std::memory_order_acquire) ||
        g_disabledThisProcess.load(std::memory_order_acquire)) return 0;
    if (!actor) return 0;
    void* cls = R::ClassOf(actor);
    if (!cls || !IsListed(cls)) return 0;
    if (g_devHeld && R::NameEquals(R::NameOf(cls), g_devHeld)) return 0;
    {
        // An actor enrols once: an owner that enrolled its own spawn is met again by the catch's drain.
        std::lock_guard<std::mutex> lk(g_actorToWaIdMutex);
        auto it = g_actorToWaId.find(actor);
        if (it != g_actorToWaId.end()) return static_cast<unsigned int>(it->second);
    }
    // An actor whose location or rotation cannot be read is not enrolled, before any element is made
    // for it: no spawn or snapshot row could place it. Post-Finish: the drain runs next pump tick.
    ue_wrap::FVector loc{};
    ue_wrap::FRotator rot{};
    if (!E::TryGetActorLocation(actor, loc) || !E::TryGetActorRotation(actor, rot)) {
        UE_LOGW("world-actor[host enroll]: actor %p not enrolled -- its location or rotation could not be read",
                actor);
        return 0;
    }
    const std::wstring clsW = R::ToString(R::NameOf(cls));
    auto wa = std::make_unique<coop::element::WorldActor>();
    std::string typeName8;
    for (size_t i = 0; i < clsW.size() && i < 63; ++i) typeName8.push_back(static_cast<char>(clsW[i]));
    wa->SetTypeName(std::move(typeName8));
    const coop::element::ElementId eid = WaMirrors().AllocAndInstall(std::move(wa), /*isHost=*/true);
    if (eid == coop::element::kInvalidId) {
        UE_LOGW("world-actor[host enroll]: AllocAndInstall kInvalidId for '%ls' -- skipped",
                clsW.c_str());
        return 0;
    }
    coop::element::WorldActor* el = WaMirrors().Get(eid);
    if (!el) {
        UE_LOGW("world-actor[host enroll]: eid=%u vanished post-alloc (disconnect race?)", eid);
        return 0;
    }
    el->SetActor(actor, R::SlotOf(actor));
    {
        std::lock_guard<std::mutex> lk(g_actorToWaIdMutex);
        g_actorToWaId[actor] = eid;
    }
    if (clsW == coop::wasp_hunt::kSwarmClass) coop::wasp_hunt::OnSwarmBorn(actor);
    coop::net::WorldActorSpawnPayload p{};
    p.elementId = static_cast<uint32_t>(eid);
    p.className.len = 0;
    for (size_t i = 0; i < clsW.size() && i < 63; ++i)
        p.className.data[p.className.len++] = static_cast<char>(clsW[i]);
    const auto scl = E::GetActorScale3D(actor);    // the deferred actor carries the spawner's scale
    p.locX = loc.X; p.locY = loc.Y; p.locZ = loc.Z;
    p.rotPitch = rot.Pitch; p.rotYaw = rot.Yaw; p.rotRoll = rot.Roll;
    p.scaleX = scl.X; p.scaleY = scl.Y; p.scaleZ = scl.Z;
    FillBirthBlob(p, cls, actor);
    // The host half of the birth instrument, once per enrolled WA keyed by eid, pairing with the
    // client's materialise line. Both halves print the material as well as the points: the
    // producer and the instrument read the points through the same offset, so a wrong read would
    // print agreement while the two coins drew differently; the material is independent evidence,
    // painted by the game from the real value.
    if (clsW == L"baocoin_C") {
        int32_t pts = -1;
        std::wstring mat;
        coop::coingun_sync::DescribeCoin(actor, pts, mat);
        if (WaLineSaid()) UE_LOGI("world-actor[host enroll]: '%ls' eid=%u at (%.0f,%.0f,%.0f) scale=(%.2f,%.2f,%.2f) "
                "birthLen=%u points=%d mat='%ls'",
                clsW.c_str(), eid, loc.X, loc.Y, loc.Z, scl.X, scl.Y, scl.Z, p.birthLen, pts,
                mat.empty() ? L"<unresolved>" : mat.c_str());
    } else {
        if (WaLineSaid()) UE_LOGI("world-actor[host enroll]: '%ls' eid=%u at (%.0f,%.0f,%.0f) scale=(%.2f,%.2f,%.2f)",
                clsW.c_str(), eid, loc.X, loc.Y, loc.Z, scl.X, scl.Y, scl.Z);
    }
    // Broadcast only with peers present; an alone-host enroll is delivered by the join snapshot,
    // and a peer-less send would only warn.
    if (s->connected()) {
        if (s->SendReliable(coop::net::ReliableKind::WorldActorSpawn, &p, sizeof(p)))
            coop::ufo_sync::OnHostSpawnSent(actor, eid);  // an ambient UFO's rolled path follows its spawn, in order
        else
            UE_LOGW("world-actor[host enroll]: SendReliable(WorldActorSpawn) failed for eid=%u "
                    "(element kept; the connect snapshot can still deliver it)", eid);
    }
    return static_cast<unsigned int>(eid);
}

bool HostRelease(void* actor) { return ReleaseActor(actor, "release"); }

namespace dev {
void WalkStandingAgain() { g_standingWalked = false; }
bool StandingWalked() { return g_standingWalked; }
}  // namespace dev

void DevHoldEnrol(const wchar_t* className) { g_devHeld = className; }

// The client half (the spawn and destroy receivers and the client tick) lives in
// world_actor_mirror.cpp; the shared internals are in world_actor_detail.h, implemented
// below: this TU owns the session pointer and the resolved spawn path.

const ue_wrap::class_resolve::Family& WorldActorFamily() {
    static const ue_wrap::class_resolve::Family family{L"world actor", P::name::kWorldActorAllowlist,
                                                       P::name::kWorldActorAllowlistSize, &IsListed};
    return family;
}

namespace detail {

coop::net::Session* Session() { return LoadSession(); }

SpawnPath GetSpawnPath() {
    return SpawnPath{g_spawnFn, g_finishSpawnFn, g_gsCdo, g_spawnReturnParamOff, g_k2DestroyFn};
}

bool IsAllowlistedClassNameW(const std::wstring& nm) {
    return coop::world_actor_sync::IsAllowlistedClassNameW(nm);
}

void ClearHostReverseMap() {
    std::lock_guard<std::mutex> lk(g_actorToWaIdMutex);
    g_actorToWaId.clear();
}

void ForgetStandingWalk() { g_standingWalked = false; }

void FillBirthBlob(coop::net::WorldActorSpawnPayload& p, void* cls, void* actor) {
    ::coop::world_actor_sync::FillBirthBlob(p, cls, actor);
}

}  // namespace detail

}  // namespace coop::world_actor_sync
