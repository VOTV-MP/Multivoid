// coop/world/weather_lightning.cpp -- see coop/world/weather_lightning.h.

#include "coop/world/weather_lightning.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"  // the strike drill's red arms
#include "coop/element/element.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/level_visit.h"
#include "coop/player/players_registry.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/lightning_strike.h"

#include <atomic>
#include <cstdint>
#include <string>

namespace coop::weather_lightning {
namespace {

namespace P = ue_wrap::profile;
namespace R = ue_wrap::reflection;
namespace GT = ue_wrap::game_thread;
namespace LS = ue_wrap::lightning_strike;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowStrikeBeginPlay, "weather_lightning", L"lightningStrike_C", L"ReceiveBeginPlay", Declared);
UE_FACT_FN(kRowBeginDeferredSpawn, "weather_lightning", L"GameplayStatics", L"BeginDeferredActorSpawnFromClass",
           Declared);

std::atomic<coop::net::Session*> g_session{nullptr};

// Game thread, but for the session pointer.
constexpr int kStrikeTag = 0x5354524b;  // 'STRK'
bool g_gateAsked = false;       // the watch was registered (or refused, said)
bool g_saidNoSwitches = false;  // a client refused a strike whose switches did not resolve
bool g_saidVisiting = false;    // a copy was left unshown because this player is on another map
int g_ownerSlot = -1;           // HOST: the client whose rod's strike begins now, which has shown its own; -1 for any other

// The spawn path Apply bears a copy through, resolved once per process: the GameplayStatics parts are native, and
// lightningStrike_C is an import of mainPlayer_C, which is one class object in every world.
void* g_gameplayStaticsCdo = nullptr;
void* g_beginDeferredSpawnFn = nullptr;
void* g_finishSpawnFn = nullptr;
void* g_lightningStrikeClass = nullptr;
bool g_spawnPathRefused = false;  // GameplayStatics lacks a part of the spawn path: a fact of the build

// The strike drill's red arms: `no_send`, the host's strikes are not sent; `own_damage`, a client's are not muted.
bool Red(const char* arm) {
    static const std::string set = coop::config::ResolveEnum(::coop::config_registry::rows::strike_red);
    return set == arm;
}

// CLIENT, before a strike's begin play: the switches are written so this strike is a show only, between a lost link
// and the teardown too, while this player still stands in the host's world. They are not put back: this begin play
// alone reads them, a client's world ends with its session, and no save holds them. A strike that cannot be muted
// does not begin, so a client never damages its copy of the world.
sg::Verdict OnStrikePre(const sg::Call& /*call*/) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running() || s->role() != coop::net::Role::Client || Red("own_damage")) return sg::Verdict::Run;
    if (LS::SwitchOffWorldEffects()) return sg::Verdict::Run;
    if (!g_saidNoSwitches) {
        g_saidNoSwitches = true;
        UE_LOGE("weather: a lightning strike's damage switches did not resolve -- this client runs no strike");
    }
    return sg::Verdict::Cancel;
}

// HOST, after the strike's begin play: where it came down, to every client but the one it is of. The begin play has by then put the actor on
// the ground its trace hit, and its blast has already been captured, so ExplosionSpawn leaves ahead of the strike.
void OnStrikePost(const sg::Call& call) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->connected() || s->role() != coop::net::Role::Host || Red("no_send")) return;
    if (g_ownerSlot >= 0 && !s->AnyWorldReadyPeer(g_ownerSlot)) return;  // no one else to show it to
    ue_wrap::FVector at{};
    if (!LS::ReadLocation(call.object, at)) {
        UE_LOGW("weather: a lightning strike's location did not read -- nothing sent");
        return;
    }
    coop::net::LightningStrikePayload p{};
    const coop::element::ElementId self = coop::players::Registry::Get().LocalPlayerElementId();
    p.senderElementId = self == coop::element::kInvalidId ? 0u : self;
    p.locX = at.X;
    p.locY = at.Y;
    p.locZ = at.Z;
    if (!s->SendReliable(coop::net::ReliableKind::LightningStrike, &p, sizeof(p), g_ownerSlot)) {
        UE_LOGW("weather: lightning SendReliable failed -- strike at (%.0f, %.0f, %.0f) NOT broadcast", p.locX,
                p.locY, p.locZ);
        return;
    }
    UE_LOGI("weather: host broadcast LightningStrike at (%.0f, %.0f, %.0f)", p.locX, p.locY, p.locZ);
}

bool TryResolve() {
    if (g_spawnPathRefused) return false;
    // The spawn path is the engine's own GameplayStatics, there from boot: a part of it that does not resolve is a fact
    // of this engine build, said once and not asked again.
    if (!g_beginDeferredSpawnFn || !g_finishSpawnFn) {
        g_gameplayStaticsCdo = R::FindClassDefaultObject(P::name::GameplayStaticsClass);
        void* gsCls = g_gameplayStaticsCdo ? R::ClassOf(g_gameplayStaticsCdo) : nullptr;
        g_beginDeferredSpawnFn = ue_wrap::facts::Resolve(kRowBeginDeferredSpawn).Fn();
        g_finishSpawnFn = gsCls ? R::FindFunction(gsCls, P::name::FinishSpawningActorFn) : nullptr;
        if (!g_beginDeferredSpawnFn || !g_finishSpawnFn) {
            g_spawnPathRefused = true;
            UE_LOGE("weather: lightning spawn path unresolved on GameplayStatics (cdo=%p begin=%p finish=%p) -- no "
                    "strike is spawned this process", g_gameplayStaticsCdo, g_beginDeferredSpawnFn, g_finishSpawnFn);
            return false;
        }
    }
    // One index lookup, a miss included, so a caller may ask on every use until the class loads.
    if (!g_lightningStrikeClass)
        g_lightningStrikeClass = ue_wrap::object_index::ClassByName(P::name::LightningStrikeClass);
    return g_lightningStrikeClass != nullptr;
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_gateAsked) return;
    g_gateAsked = true;
    if (!sg::WatchName(kRowStrikeBeginPlay, kStrikeTag, &OnStrikePre, &OnStrikePost))
        UE_LOGE("weather: the script gate refused the watch on lightningStrike_C.ReceiveBeginPlay -- the host's "
                "strikes do not cross, and a client's own strikes act on its world");
}

bool StrikeFor(const ue_wrap::FVector& at, int ownerSlot) {
    if (!TryResolve()) return false;
    g_ownerSlot = ownerSlot;
    const bool made = ue_wrap::engine::SpawnActor(g_lightningStrikeClass, at) != nullptr;
    g_ownerSlot = -1;
    return made;
}

void OnDisconnect() {
    g_saidNoSwitches = false;
    g_saidVisiting = false;
    g_session.store(nullptr, std::memory_order_release);
}

void Apply(const coop::net::LightningStrikePayload& payload) {
    if (!GT::IsGameThread()) {
        UE_LOGW("weather: lightning Apply off-game-thread -- dropping");
        return;
    }
    // The "is sender host?" trust-bound check is the world event dispatcher's: it validates
    // senderPeerSlot == 0 before posting here.
    // The host's location is one of this map, so a player on another map is shown nothing.
    if (coop::level_visit::Visiting()) {
        if (!g_saidVisiting) {
            g_saidVisiting = true;
            UE_LOGI("weather: the host's strikes are not shown while this player is on another map (said once)");
        }
        return;
    }
    g_saidVisiting = false;
    if (!TryResolve()) {
        UE_LOGW("weather: lightning Apply spawn path not resolved "
                "(cdo=%p begin=%p finish=%p cls=%p) -- dropping",
                g_gameplayStaticsCdo, g_beginDeferredSpawnFn, g_finishSpawnFn,
                g_lightningStrikeClass);
        return;
    }

    // Build FTransform at the received location. FTransform layout:
    //   FQuat Rotation (16 B, XYZW; the identity's W is the 0x0C write below)
    //   FVector Translation @ 0x10 (12 B)
    //   FVector Scale3D @ 0x20 (12 B; identity = (1,1,1))
    // Strike orientation is not meaningful -- the bolt is vertical -- so the rotation is left
    // identity.
    alignas(16) uint8_t xform[48] = {};
    *reinterpret_cast<float*>(xform + 0x0C) = 1.f;   // FQuat.W = 1 (identity)
    *reinterpret_cast<float*>(xform + 0x10) = payload.locX;
    *reinterpret_cast<float*>(xform + 0x14) = payload.locY;
    *reinterpret_cast<float*>(xform + 0x18) = payload.locZ;
    *reinterpret_cast<float*>(xform + 0x20) = 1.f;   // Scale.X
    *reinterpret_cast<float*>(xform + 0x24) = 1.f;   // Scale.Y
    *reinterpret_cast<float*>(xform + 0x28) = 1.f;   // Scale.Z

    ue_wrap::ParamFrame f(g_beginDeferredSpawnFn);
    f.Set<void*>(L"WorldContextObject", coop::players::Registry::Get().Local());
    f.Set<void*>(L"ActorClass", g_lightningStrikeClass);
    f.SetRaw(L"SpawnTransform", xform, sizeof(xform));
    // CollisionHandlingOverride = 1 (AlwaysSpawn). UE4's enum: 0 = Undefined delegates to the class
    // default, which may be collision-conditional and would silently drop a strike landing on a
    // geometry edge; 2-4 are the conditional modes. The host already spawned at this location, so
    // the client always materialises it.
    f.Set<uint8_t>(L"CollisionHandlingOverride", 1);
    ue_wrap::Call(g_gameplayStaticsCdo, f);
    void* actor = f.Get<void*>(L"ReturnValue");
    if (!actor) {
        UE_LOGW("weather: lightning Apply BeginDeferred returned null "
                "for loc=(%.0f, %.0f, %.0f) -- skipping",
                payload.locX, payload.locY, payload.locZ);
        return;
    }
    // FinishSpawningActor(Actor, SpawnTransform).
    ue_wrap::ParamFrame f2(g_finishSpawnFn);
    f2.Set<void*>(L"Actor", actor);
    f2.SetRaw(L"SpawnTransform", xform, sizeof(xform));
    ue_wrap::Call(g_gameplayStaticsCdo, f2);
    UE_LOGI("weather: lightning Apply spawned lightningStrike_C=%p at "
            "(%.0f, %.0f, %.0f)", actor, payload.locX, payload.locY, payload.locZ);
}

}  // namespace coop::weather_lightning
