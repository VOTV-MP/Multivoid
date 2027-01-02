// coop/world/world_actor_mirror.cpp -- the client half of the world-actor lane (the NPC mirror
// shape): wire materialise, wire destroy and the per-frame pose apply and drive. The host
// half and the install and lifecycle owner is world_actor_sync.cpp; shared internals come
// through world_actor_detail.h. One public header, one namespace, two translation units.

#include "coop/world/world_actor_sync.h"

#include "world_actor_detail.h"  // co-located private header (src tree, not include/)

#include "coop/creatures/firetank_sync.h"  // the Firetank's flame and its box's fall
#include "coop/creatures/piramid_sync.h"  // the heading, look and wisp-target consumers
#include "coop/dev/births_drill.h"   // [dev] the births drill: a mirror made
#include "coop/dev/wa_keep_drill.h"  // [dev] the keep drill: a mirror materialized

#include "coop/element/identity_create.h"  // the single WorldActor mirror create funnel
#include "coop/items/coingun_sync.h"
#include "coop/world/greenfire_sync.h"  // the green fire's count
#include "coop/world/hexpillar_sync.h"  // the pillars' growth
#include "coop/creatures/wasp_hunt.h"  // a wasp swarm's life
#include "coop/world/world_actor_fire.h"  // the ground fire's birth vars
#include "coop/world/world_actor_hexpillar.h"  // a basalt pillar's growth
#include "coop/element/bind_wait.h"       // GiveUp: a spawn cancelled while its class loads
#include "coop/element/class_load_wait.h"  // ParkSpawn / Cancel: a spawn waiting on its class load
#include "coop/element/mirror_managers.h"  // WaMirrors
#include "coop/element/registry.h"
#include "coop/element/world_actor.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/props/prop_act_state.h"  // Retry: a state held for a copy not made yet
#include "coop/props/prop_echo_suppress.h"  // ScopedMirrorSpawn: the guest's birth rule lets it through
#include "coop/world/ufo_sync.h"  // a UFO copy flies again; one the host ends gives back its event
#include "coop/world/cookier_sync.h"
#include "coop/world/event_show_sync.h"  // the Ariral flyby's copy plays itself
#include "coop/world/flyover_sync.h"  // the sixth week's flyovers: the mothership's tick, its event given back
#include "coop/world/hole_sync.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_physics.h"  // StopActorSimulating
#include "ue_wrap/core/log.h"
#include "ue_wrap/world/hexpillar.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace coop::world_actor_sync {
namespace {

// A mirror's spawn and destroy lines are said for the first sixty of a session (a hosted shot makes one a press).
bool WaLineSaid() {
    static uint32_t n = 0;
    return ++n <= 60;
}


namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;
namespace D = coop::world_actor_sync::detail;

using coop::element::WaMirrors;

}  // namespace

void OnWorldActorSpawn(const coop::net::WorldActorSpawnPayload& payload) {
    using ue_wrap::ParamFrame;
    using ue_wrap::Call;
    if (!D::Session()) return;
    // Host-authoritative: the host's receive edge refuses a client's copy (client_authorship.h). The eid
    // must be in the host range.
    if (!coop::element::Registry::IsAllowedHostAllocatedEid(payload.elementId)) {
        UE_LOGW("world-actor[client OnSpawn]: eid=%u out of host range [1, %u) -- dropping",
                payload.elementId, coop::element::kHostRangeSize);
        return;
    }
    if (payload.className.len == 0 || payload.className.len > 63) {
        UE_LOGW("world-actor[client OnSpawn]: bad className.len=%u -- dropping", payload.className.len);
        return;
    }
    // Re-validate the birth blob's length at the consumer too. The dispatch already checked it,
    // as it did the class-name length this function re-checks above; a receiver that trusts its
    // caller's range check is one refactor away from not having one.
    if (payload.birthLen > sizeof(payload.birth)) {
        UE_LOGW("world-actor[client OnSpawn]: bad birthLen=%u -- dropping", payload.birthLen);
        return;
    }
    std::wstring classW;
    classW.reserve(payload.className.len);
    for (uint8_t i = 0; i < payload.className.len; ++i)
        classW.push_back(static_cast<wchar_t>(static_cast<unsigned char>(payload.className.data[i])));
    // Trust boundary: finite and bounded floats (a NaN must not reach the spawn transform).
    const float vals[6] = {payload.locX, payload.locY, payload.locZ,
                           payload.rotPitch, payload.rotYaw, payload.rotRoll};
    for (float v : vals) {
        if (!std::isfinite(v)) {
            UE_LOGW("world-actor[client OnSpawn]: non-finite float -- dropping (eid=%u)", payload.elementId);
            return;
        }
    }
    if (std::fabs(payload.locX) > coop::net::kMaxCoord ||
        std::fabs(payload.locY) > coop::net::kMaxCoord ||
        std::fabs(payload.locZ) > coop::net::kMaxCoord) {
        UE_LOGW("world-actor[client OnSpawn]: loc out of bounds -- dropping (eid=%u)", payload.elementId);
        return;
    }
    // Trust-boundary allowlist gate: only allowlisted class names materialise, since a peer could send
    // an arbitrary class name.
    if (!D::IsAllowlistedClassNameW(classW)) {
        UE_LOGW("world-actor[client OnSpawn]: class '%ls' not on WA allowlist -- rejecting (eid=%u)",
                classW.c_str(), payload.elementId);
        return;
    }
    // Duplicate-eid guard. A row whose actor is dead is not a duplicate, it is a stale row: a
    // mirror row outlives its actor by design (the death watch retires the row on a later tick),
    // so testing row presence alone answered a legitimate re-announce of a live host actor with
    // "already mirrored", and that actor stayed invisible on the peer with this warning as the
    // only trace. The guard tests the actor: a live one is a real duplicate and still drops; a
    // dead one is drained here and the spawn below re-materialises it. The drain goes through
    // the same two steps the destroy path uses, take the row and un-note the actor, because
    // dropping the row alone leaks the stale pointer into the mirror-actor set, where a recycled
    // allocation makes an unrelated actor read as a mirror and its pickup gets cancelled.
    if (coop::element::WorldActor* existing = WaMirrors().Get(payload.elementId)) {
        void* prevActor = existing->GetActor();
        if (prevActor && existing->HoldsLive(prevActor)) {
            UE_LOGW("world-actor[client OnSpawn]: eid=%u already mirrored by a LIVE actor=%p -- "
                    "dropping duplicate", payload.elementId, prevActor);
            return;
        }
        UE_LOGW("world-actor[client OnSpawn]: eid=%u held a STALE row (actor=%p, not live) -- draining "
                "it and re-materialising rather than dropping this announce as a duplicate. A live "
                "host actor would otherwise have stayed invisible on this peer forever.",
                payload.elementId, prevActor);
        std::unique_ptr<coop::element::WorldActor> stale = WaMirrors().Take(payload.elementId);
        coop::world_actor_sync::NoteMirrorActor(prevActor, /*add=*/false);
        // The stale row's destructor unregisters the mirror eid here, which frees it for the
        // register the materialisation below performs.
    }
    const D::SpawnPath sp = D::GetSpawnPath();
    if (!sp.spawnFn || !sp.finishSpawnFn || !sp.gsCdo || sp.returnParamOff < 0) {
        UE_LOGW("world-actor[client OnSpawn]: receiver UFunctions unresolved -- dropping (eid=%u)",
                payload.elementId);
        return;
    }
    // The allowlist's names are the family (WorldActorFamily): a class this client has not loaded loads from its asset
    // inside the per-tick budget; one that exists nowhere here drops.
    const ue_wrap::class_resolve::Resolved resolved = ue_wrap::class_resolve::ResolveClass(
        classW.c_str(), coop::world_actor_sync::WorldActorFamily(), ue_wrap::class_resolve::Load::Budgeted);
    if (resolved.state == ue_wrap::class_resolve::ClassState::Pending) {
        // The spawn waits for its class (coop/element/class_load_wait, which marks the eid in bind_wait): it ends bound
        // (the mirror stands), given up, or cancelled by this eid's destroy.
        const uint32_t eid = payload.elementId;
        coop::element::class_load_wait::ParkSpawn(
            "WorldActorSpawn", classW, eid, [payload] { OnWorldActorSpawn(payload); },
            [eid] { return WaMirrors().Get(eid) != nullptr; });
        return;
    }
    void* actorClass = resolved.cls;
    if (!actorClass) {
        UE_LOGW("world-actor[client OnSpawn]: class '%ls' is not resolvable on this peer -- dropping (eid=%u)",
                classW.c_str(), payload.elementId);
        return;
    }
    void* worldCtx = E::GetWorldContext();
    if (!worldCtx) {
        UE_LOGW("world-actor[client OnSpawn]: no world context -- dropping (eid=%u)", payload.elementId);
        return;
    }
    ue_wrap::FTransform xform{};
    E::RotatorToQuat(payload.rotPitch, payload.rotYaw, payload.rotRoll,
                     xform.RotX, xform.RotY, xform.RotZ, xform.RotW);
    xform.TX = payload.locX; xform.TY = payload.locY; xform.TZ = payload.locZ;
    // Spawn-transform scale from the wire (sanitised: a zero scale is an invisible actor). The
    // pyramid spawns at a non-unit scale; a unit-scale mirror renders the wrong size and floats
    // at the host's hover height.
    xform.SX = coop::net::SanitizeWireScaleAxis(payload.scaleX);
    xform.SY = coop::net::SanitizeWireScaleAxis(payload.scaleY);
    xform.SZ = coop::net::SanitizeWireScaleAxis(payload.scaleZ);

    // The materialisation window. A mirror's component-bound delegates bind during BeginPlay,
    // inside FinishSpawning, before the mirror row below exists, so the row can never be the
    // sole is-this-a-mirror discriminator: a coin seeded onto a joiner standing where it lies
    // would fire its collect overlap in this window, be judged a non-mirror, and credit that
    // client locally. The window is published (the coin lane tests mirror-or-materialising) and
    // carries the eid being installed, so a consumer that must name the actor being born has one
    // identity source instead of hunting for a row that does not exist yet.
    coop::world_actor_sync::MaterializeScope materializeScope(payload.elementId);

    // Deferred-begin and finish-spawn the mirror.
    constexpr uint8_t kAlwaysSpawn = 1;
    void* spawned = nullptr;
    {
        ParamFrame begin(sp.spawnFn);
        if (!begin.valid()) {
            UE_LOGE("world-actor[client OnSpawn]: ParamFrame(BeginDeferred) invalid -- dropping eid=%u",
                    payload.elementId);
            return;
        }
        begin.Set<void*>(L"WorldContextObject", worldCtx);
        begin.Set<void*>(L"ActorClass", actorClass);
        begin.SetRaw(L"SpawnTransform", &xform, sizeof(xform));
        begin.Set<uint8_t>(L"CollisionHandlingOverride", kAlwaysSpawn);
        begin.Set<void*>(L"Owner", nullptr);
        // Our own mirror: the guest's birth rule (coop/world/shared_births) lets this spawn through. Around the begin
        // alone, so what the mirror's begin play bears is still judged.
        const coop::prop_echo_suppress::ScopedMirrorSpawn mirror;
        if (!Call(sp.gsCdo, begin)) {
            UE_LOGE("world-actor[client OnSpawn]: BeginDeferred call failed for '%ls' eid=%u",
                    classW.c_str(), payload.elementId);
            return;
        }
        spawned = begin.Get<void*>(L"ReturnValue");
    }
    if (!spawned) {
        UE_LOGE("world-actor[client OnSpawn]: BeginDeferred returned null for '%ls' eid=%u (the birth rule "
                "refused it?)", classW.c_str(), payload.elementId);
        return;
    }
    // The actor exists and its mirror row does not: publish it into the open window so a consumer
    // firing inside FinishSpawning's BeginPlay can identify this actor rather than merely observe
    // that some materialisation is in progress.
    coop::world_actor_sync::NoteMaterializingActor(spawned);
    // Seed the birth value before FinishSpawning runs BeginPlay. The coin's BeginPlay reads its
    // points once and sets its material from them (bronze, silver or gold), and the coin gun's
    // sell writes that integer between its own deferred begin and finish. This mirror had nothing
    // here, so every mirrored coin was born at the class default and painted bronze, and the
    // default is also the commonest real denomination, which is why the field report said
    // "different" and not "always wrong". We set the input and let the game paint; nothing here
    // touches a material. Class-scoped: the coin lane owns the coin specifics. A zero length means leave the default alone: writing zero would be an
    // invisible fail-open, painting bronze exactly like the bug.
    if (classW == L"baocoin_C" && payload.birthLen != 0) {
        if (payload.birthLen != sizeof(int32_t)) {
            UE_LOGW("world-actor[client OnSpawn]: baocoin_C eid=%u birthLen=%u, expected %zu -- "
                    "dropping the birth value (a wrong length is a protocol violation, not a short "
                    "coin)", payload.elementId, payload.birthLen, sizeof(int32_t));
        } else {
            int32_t pts = 0;
            std::memcpy(&pts, payload.birth, sizeof(pts));
            coop::coingun_sync::SeedCoinMirror(spawned, pts);
        }
    }
    // A ground fire's BeginPlay sizes its box and its flame from the vars its spawner set in this window; the host's are in the blob.
    if (classW == L"fire_C" && payload.birthLen != 0 &&
        !coop::world_actor_fire::SeedBirth(spawned, payload.birth, payload.birthLen)) {
        UE_LOGW("world-actor[client OnSpawn]: fire_C eid=%u birthLen=%u refused (not the fire's blob, or a value out of bounds) -- "
                "the mirror is born with the class defaults", payload.elementId, payload.birthLen);
    }
    // A basalt pillar's BeginPlay draws it at its growth.
    if (classW == ue_wrap::hexpillar::kClass && payload.birthLen != 0 &&
        !coop::world_actor_hexpillar::SeedBirth(spawned, payload.birth, payload.birthLen)) {
        UE_LOGW("world-actor[client OnSpawn]: hexpillar_C eid=%u birthLen=%u refused (not a growth) -- the mirror is born small",
                payload.elementId, payload.birthLen);
    }
    // A wasp swarm's BeginPlay sets its life span from the seconds its nest gave it.
    if (classW == coop::wasp_hunt::kSwarmClass && payload.birthLen != 0 &&
        !coop::wasp_hunt::SeedBirth(spawned, payload.birth, payload.birthLen)) {
        UE_LOGW("world-actor[client OnSpawn]: waspSwarm_C eid=%u birthLen=%u refused (not a life) -- the mirror lives the class's own",
                payload.elementId, payload.birthLen);
    }
    {
        ParamFrame finish(sp.finishSpawnFn);
        if (!finish.valid()) {
            UE_LOGE("world-actor[client OnSpawn]: ParamFrame(FinishSpawning) invalid -- forcing K2 on %p",
                    spawned);
            if (sp.k2DestroyFn && R::IsLive(spawned)) R::CallFunction(spawned, sp.k2DestroyFn, nullptr);
            return;
        }
        finish.Set<void*>(L"Actor", spawned);
        finish.SetRaw(L"SpawnTransform", &xform, sizeof(xform));
        if (!Call(sp.gsCdo, finish)) {
            UE_LOGE("world-actor[client OnSpawn]: FinishSpawning failed for %p '%ls' eid=%u -- forcing K2",
                    spawned, classW.c_str(), payload.elementId);
            if (sp.k2DestroyFn && R::IsLive(spawned)) R::CallFunction(spawned, sp.k2DestroyFn, nullptr);
            return;
        }
    }

    const coop::element::ElementId eid = static_cast<coop::element::ElementId>(payload.elementId);
    if (!coop::element::CreateOrAdoptWorldActorMirror(eid, spawned, classW, /*senderSlot=*/-1)) {
        UE_LOGW("world-actor[client OnSpawn]: CreateOrAdoptWorldActorMirror(eid=%u) failed -- destroying orphan actor %p",
                payload.elementId, spawned);
        if (sp.k2DestroyFn && R::IsLive(spawned)) R::CallFunction(spawned, sp.k2DestroyFn, nullptr);
        return;
    }
    // Park the mirror so the streamed pose drive is authoritative: the generic actor tick off (no
    // movement-component read; a world actor is a plain actor). Any residual component tick is
    // overwritten each frame by the pose drive's location and rotation writes (the MTA
    // dead-reckoning model).
    E::SetActorTickEnabled(spawned, false);
    coop::ufo_sync::OnMirrorMaterialized(spawned);  // an ambient UFO animates its own parts and flies again
    coop::cookier_sync::OnMirrorMaterialized(spawned);  // the Cookier shows and steps
    coop::prop_act_state::Retry(spawned, payload.elementId);  // a state that came before its copy (a snowman's look at a join)
    coop::flyover_sync::OnMirrorMaterialized(spawned);  // the mothership flies its ships on its own tick
    coop::hole_sync::OnMirrorMaterialized(spawned);  // the Igetis's beams follow its hands on its own tick
    coop::firetank_sync::OnMirrorMaterialized(spawned, payload.birth, payload.birthLen);  // the box falls, the flame shows
    coop::piramid_sync::OnMirrorMaterialized(spawned);  // the pyramid's beams, look-at and hover run on its own tick
    coop::hexpillar_sync::OnMirrorMaterialized(payload.elementId, spawned);  // a pillar takes a growth that came first
    // The green fire takes the host's count once its flame exists; its tick goes on again, but for one already ending.
    coop::greenfire_sync::OnMirrorMaterialized(payload.elementId, spawned, payload.birth, payload.birthLen);
    coop::event_show_sync::OnMirrorMaterialized(spawned);  // the Ariral flyby plays itself on its own tick
    // A pose-driven mirror must not also simulate: the two fight and the mirror drifts off the
    // host's transform. The coin simulates with its sphere and the jellyfish with its capsule, each its
    // root; whatever component a mirrored class simulates with is stopped, found from its members.
    if (const int stopped = E::StopActorSimulating(spawned))
        if (WaLineSaid()) UE_LOGI("world-actor[client OnSpawn]: eid=%u '%ls' -- %d simulating component(s) stopped, the pose "
                "drive moves it", payload.elementId, classW.c_str(), stopped);
    coop::world_actor_sync::NoteMirrorActor(spawned, /*add=*/true);
    // The instrument. This line fires once per mirror, keyed by eid, so the birth seam is where
    // host and client can be paired; the host logs its own points and material at its enrol.
    // Both halves read the material because producer and instrument read the points through the
    // same offset at the same site, so a wrong read would print agreement while the coins still
    // drew differently; the material is independent evidence, painted by the game from the real
    // value. Liveness-guarded: this runs after FinishSpawning executed the coin's own BeginPlay,
    // and the describe call dereferences the actor and dispatches on its component.
    if (classW == L"baocoin_C" && R::IsLive(spawned)) {
        int32_t pts = -1;
        std::wstring mat;
        coop::coingun_sync::DescribeCoin(spawned, pts, mat);
        if (WaLineSaid()) UE_LOGI("world-actor[client OnSpawn]: materialized mirror eid=%u class='%ls' actor=%p "
                "loc=(%.0f,%.0f,%.0f) scale=(%.2f,%.2f,%.2f) birthLen=%u points=%d mat='%ls'",
                payload.elementId, classW.c_str(), spawned, payload.locX, payload.locY, payload.locZ,
                xform.SX, xform.SY, xform.SZ, payload.birthLen, pts,
                mat.empty() ? L"<unresolved>" : mat.c_str());
    } else {
        if (WaLineSaid()) UE_LOGI("world-actor[client OnSpawn]: materialized mirror eid=%u class='%ls' actor=%p loc=(%.0f,%.0f,%.0f) "
                "scale=(%.2f,%.2f,%.2f)", payload.elementId, classW.c_str(), spawned,
                payload.locX, payload.locY, payload.locZ, xform.SX, xform.SY, xform.SZ);
    }
    coop::dev::wa_keep_drill::NoteMirrorMaterialized(classW.c_str());  // [dev] the keep drill's client verdict point
    coop::dev::births_drill::NoteMirror(classW.c_str());              // [dev] the births drill's mirrors made
}

void OnWorldActorDestroy(const coop::net::EntityDestroyPayload& payload) {
    if (!D::Session()) return;
    if (!coop::element::Registry::IsAllowedHostAllocatedEid(payload.elementId)) {
        UE_LOGW("world-actor[client OnDestroy]: eid=%u out of host range -- dropping", payload.elementId);
        return;
    }
    const coop::element::ElementId eid = static_cast<coop::element::ElementId>(payload.elementId);
    coop::hexpillar_sync::OnMirrorEnded(payload.elementId);
    const bool endsItself = coop::greenfire_sync::OnMirrorDestroyed(payload.elementId);  // a green fire in its own ending
    // A spawn still waiting on its class's load for this eid ends here: it is never spawned.
    if (coop::element::class_load_wait::Cancel("WorldActorSpawn", payload.elementId)) {
        UE_LOGI("world-actor[client OnDestroy]: eid=%u -- its spawn was waiting on a class load and is cancelled; it "
                "will never spawn", payload.elementId);
        coop::element::bind_wait::GiveUp(payload.elementId, "destroyed while its class was loading");
        return;
    }
    std::unique_ptr<coop::element::WorldActor> drained = WaMirrors().Take(eid);
    if (!drained) {
        UE_LOGI("world-actor[client OnDestroy]: eid=%u not in mirror table -- ignoring", payload.elementId);
        return;
    }
    void* actor = drained->GetActor();
    coop::world_actor_sync::NoteMirrorActor(actor, /*add=*/false);
    const D::SpawnPath sp = D::GetSpawnPath();
    // Index-validated liveness, not the plain check: a cached mirror actor drained from the table
    // plus a destroy call. If its slot was recycled (this can race a world teardown), the plain
    // check passes the foreign occupant and the call runs on the wrong object.
    if (endsItself && actor && drained->HoldsLive(actor)) {
        UE_LOGI("world-actor[client OnDestroy]: mirror eid=%u actor=%p is left to its own ending", payload.elementId, actor);
    } else if (actor && sp.k2DestroyFn && drained->HoldsLive(actor)) {
        coop::ufo_sync::OnMirrorEnding(actor);
        coop::flyover_sync::OnMirrorEnding(actor);
        R::CallFunction(actor, sp.k2DestroyFn, nullptr);
        if (WaLineSaid()) UE_LOGI("world-actor[client OnDestroy]: K2_DestroyActor on mirror eid=%u actor=%p",
                payload.elementId, actor);
    } else if (actor && !drained->HoldsLive(actor)) {
        if (WaLineSaid()) UE_LOGI("world-actor[client OnDestroy]: mirror eid=%u actor already not-live -- skipping K2",
                payload.elementId);
    }
    // The drained row's destructor unregisters the mirror eid here.
}

void TickClientWorldActors() {
    auto* s = D::Session();
    if (!s || s->role() == coop::net::Role::Host) return;  // client-only (host streams, doesn't drive)

    // First, apply the latest received batch: open an interpolation window per actor. The
    // per-entry float validation is the trust boundary (a NaN must not reach the location and
    // rotation writes).
    // Kept across ticks and handed in empty: the take swaps buffers, so neither thread allocates.
    static std::vector<coop::net::WorldActorPoseSnapshot> batch;
    batch.clear();
    if (s->TakeRemoteWorldActorBatch(batch)) {
        // A once-a-second per-entry outcome trace: every skip branch below was silent, and a wrong
        // eid, a not-a-mirror or a range-clamped entry freezes the mirror with zero evidence; a
        // first-batch line only proves arrival.
        static long long s_lastApplyTraceMs = 0;
        const long long nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
        const bool trace = !batch.empty() && (nowMs - s_lastApplyTraceMs >= 1000);
        if (trace) s_lastApplyTraceMs = nowMs;
        for (const auto& snap : batch) {
            if (!std::isfinite(snap.x) || !std::isfinite(snap.y) || !std::isfinite(snap.z) ||
                !std::isfinite(snap.pitch) || !std::isfinite(snap.yaw) || !std::isfinite(snap.roll)) {
                if (trace) UE_LOGW("[WA-TRACE client-apply] eid=%u SKIP non-finite pose", snap.elementId);
                continue;
            }
            if (std::fabs(snap.x) > 1.0e6f || std::fabs(snap.y) > 1.0e6f || std::fabs(snap.z) > 1.0e6f) {
                if (trace) UE_LOGW("[WA-TRACE client-apply] eid=%u SKIP out-of-range (%.0f,%.0f,%.0f)",
                                   snap.elementId, snap.x, snap.y, snap.z);
                continue;
            }
            coop::element::WorldActor* el = WaMirrors().Get(snap.elementId);
            if (!el || !el->IsMirror()) {  // not materialized yet (connect gap) / defensive
                if (trace) UE_LOGW("[WA-TRACE client-apply] eid=%u SKIP %s", snap.elementId,
                                   el ? "element-not-mirror" : "no-element");
                continue;
            }
            el->SetTargetPose(snap);
            if (trace) UE_LOGI("[WA-TRACE client-apply] eid=%u wire=(%.0f,%.0f,%.0f) yaw=%.1f aux=%.1f -> SetTargetPose",
                               snap.elementId, snap.x, snap.y, snap.z, snap.yaw, snap.auxYaw);
        }
        static bool s_loggedFirst = false;
        if (!batch.empty() && !s_loggedFirst) { s_loggedFirst = true;
            UE_LOGI("world-actor-pose: client applying %zu WorldActor pose(s) (first batch)", batch.size()); }
    }

    // Second, advance the interpolation and drive every live mirror.
    StepMirrors();
}

void StepMirrors() {
    auto* s = D::Session();
    if (!s || s->role() == coop::net::Role::Host) return;  // client-only
    // Smooth between packets. Reused scratch, no heap allocation; game thread only.
    static std::vector<coop::element::WorldActor*> elems;
    WaMirrors().Snapshot(elems);
    for (coop::element::WorldActor* el : elems) {
        if (!el || !el->IsMirror()) continue;
        el->Tick();
        // The pyramid's visible heading lives in its arrow components and its head look target in
        // its relative look; neither is the actor transform the generic drive writes, so hand the
        // interpolated or latest values to the lane.
        if (el->HasPose() && el->GetTypeName() == "piramid2_C") {
            void* actor = el->GetActor();
            if (actor && el->HoldsLive(actor)) {
                coop::piramid_sync::ApplyMirrorHeadingYaw(actor, el->CurrentAuxYaw());
                float ax = 0.f, ay = 0.f, az = 0.f;
                el->CurrentAuxVec(ax, ay, az);
                coop::piramid_sync::ApplyMirrorRelLook(actor, ax, ay, az);
                // Mirror the wisp-target identity: the native tick's chase look-at branch runs on
                // both ends during the walk (gathering-owned windows skipped inside).
                coop::piramid_sync::ApplyMirrorWispTarget(actor, el->CurrentAuxTargetEid());
            }
        }
    }
}

}  // namespace coop::world_actor_sync
