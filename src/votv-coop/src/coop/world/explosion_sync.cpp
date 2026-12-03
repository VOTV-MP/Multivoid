// coop/world/explosion_sync.cpp -- see coop/world/explosion_sync.h.

#include "coop/world/explosion_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/world/explosion_parking.h"
#include "coop/world/explosion_request.h"
#include "coop/world/salt_rocket_flight.h"
#include "coop/world/salt_rocket_ignite.h"
#include "coop/world/spawn_authority.h"

#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/ufunction_hook.h"
#include "ue_wrap/devices/serverbox.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/explosion.h"
#include "ue_wrap/world/explosion_source.h"
#include "ue_wrap/actors/prop.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <unordered_map>
#include <vector>

namespace coop::explosion_sync {
namespace {

namespace R  = ue_wrap::reflection;
namespace UH = ue_wrap::ufunction_hook;
namespace X  = ue_wrap::explosion;
namespace GT = ue_wrap::game_thread;
namespace E  = ue_wrap::engine;
namespace SG = ue_wrap::script_gate;

std::atomic<coop::net::Session*> g_session{nullptr};

UE_FACT_FN(kRowBeginDeferred, "explosion", L"GameplayStatics", L"BeginDeferredActorSpawnFromClass", Declared);
UE_FACT_FN(kRowCaptureBeginPlay, "explosion", L"explosion_C", L"ReceiveBeginPlay", Declared);
constexpr int kTagCapture = 0x45584350;  // 'EXCP'

// The install runs off the pump every tick, so a resolve that fails is retried on a one-second throttle, at
// most 30 tries, then said once; never a per-tick retry.
constexpr uint64_t kResolveRetryMs  = 1000;
constexpr int      kMaxResolveTries = 30;
bool     g_hookInstalled = false;
bool     g_gaveUp        = false;
bool     g_captureRegistered = false;
bool     g_captureInstalled = false;
bool     g_captureGaveUp    = false;
int      g_captureTries     = 0;
bool     g_captureReadLogged = false;
bool     g_sendFailLogged    = false;
uint64_t g_nextTryMs     = 0;
int      g_tries         = 0;

Counters g_counters{};
void*    g_lastWorld = nullptr;

thread_local int t_laneScopeDepth = 0;

constexpr const char* kDropNames[static_cast<int>(DropReason::Count)] = {
    "length", "class", "ignoreKind", "nonfinite", "coord", "scale", "parking", "range", "flags"};
bool g_dropLogged[static_cast<int>(DropReason::Count)] = {};

// Count a drop under its reason and say it once per reason and session. `at` is where it was found.
void Drop(DropReason reason, const char* at) {
    const int i = static_cast<int>(reason);
    ++g_counters.dropped[i];
    if (g_dropLogged[i]) return;
    g_dropLogged[i] = true;
    UE_LOGW("[EXPLOSION] spawn dropped reason=%s at=%s", kDropNames[i], at);
}

bool AllFinite(const float* v, int n) {
    for (int i = 0; i < n; ++i)
        if (!std::isfinite(v[i])) return false;
    return true;
}

// A finite value can still overflow in the Blueprint's own scale multiply; the bounds keep the product finite.
bool InRange(float v, float lo, float hi) { return v >= lo && v <= hi; }

constexpr float kMaxRadius = 100000.f;
constexpr float kMaxShake  = 1.0e6f;
constexpr float kMaxForce  = 1.0e8f;
constexpr float kMaxDamage = 1.0e30f;
constexpr float kMaxFire   = 1.0e6f;

// The actor the explosion must not hurt, as its kind names it: an element's live actor, or a server box by its
// index in the gamemode's list. Null for none or for one that is not there.
void* IgnoreActorOf(const coop::net::ExplosionSpawnPayload& p) {
    if (p.ignoreKind == 1) {
        const coop::element::Element* e = coop::element::Registry::Get().Get(p.ignoreId);
        return e ? e->LiveActor() : nullptr;
    }
    if (p.ignoreKind == 2) {
        std::vector<void*> servers;
        ue_wrap::serverbox::ReadServers(servers);
        return p.ignoreId < servers.size() ? servers[p.ignoreId] : nullptr;
    }
    return nullptr;
}

uint64_t NowMs() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

// The dev birth lines (ini explosion_birth_log): a measurement of which Blueprint spawned each explosion on the host,
// where the capture only knows the class id, and of where a client's dissolved birth reads. Read once, in Install, on
// the game thread, before any spawn can reach the hook.
bool g_birthLog = false;

// Where the dissolved actor stands when the post hook sees it, for the dev line: its root component's world location
// and the actor's scale, or "noroot" while the unfinished actor has no root yet. Only with the birth line on.
void DescribeRoot(void* actor, char* out, size_t cap) {
    void* root = E::RootComponentOf(actor);
    if (!root) {
        std::snprintf(out, cap, " at=noroot");
        return;
    }
    const ue_wrap::FVector at = E::GetComponentLocation(root);
    const ue_wrap::FVector scale = E::GetActorScale3D(actor);
    // The wrappers answer (0,0,0) and (1,1,1) when their call fails, so those exact answers are marked '?': they may
    // be a failed read. A zero location also carries the relative location, which is settled mid-init.
    const bool atFailed = at.X == 0.f && at.Y == 0.f && at.Z == 0.f;
    const bool scaleFailed = scale.X == 1.f && scale.Y == 1.f && scale.Z == 1.f;
    char rel[64] = "";
    if (atFailed) {
        const ue_wrap::FVector r = E::GetComponentRelativeLocation(root);
        std::snprintf(rel, sizeof(rel), " rel=(%.1f,%.1f,%.1f)", r.X, r.Y, r.Z);
    }
    std::snprintf(out, cap, " at=(%.1f,%.1f,%.1f)%s%s scale=(%.3f,%.3f,%.3f)%s", at.X, at.Y, at.Z, atFailed ? "?" : "",
                  rel, scale.X, scale.Y, scale.Z, scaleFailed ? "?" : "");
}

// Every Blueprint deferred spawn passes here: a null test and one client-session test. A host or single player
// stops there, or, when the host's birth line is on (one plain flag), tests the class (up to three pointer or name
// tests and a two-step super walk) and logs a match. A client runs the projectile note's class compare, then the same
// class test and super walk on a miss.
//
// A match is dissolved: the Blueprint's result is nulled, so what it does with the spawn reads nothing, and the
// unfinished actor is destroyed by a posted task, never inside the callback (the native call is still on the
// stack). The task validates by the slot, since an unfinished deferred actor can fail a serial test.
//
// MTA cancels the same way and then requests the explosion its own player owns (CClientExplosionManager.cpp:148,188):
// here a rocket or sticky bomb born inside its launcher's fire body is noted before the filter, and an explosion's
// birth sends its request (coop/world/explosion_request_client.cpp) before the dissolve nulls the result.
// CLIENT: the explosions a shared prop's own graph made here, each held to its begin play.
struct PropBlast {
    void* actor;
    int32_t index;
    uint32_t eid;
    uint64_t atMs;
};
std::vector<PropBlast> g_propBlasts;
std::unordered_map<uint32_t, uint64_t> g_propAskAt;   // HOST: each prop's last request made
uint64_t g_slotAskAt[coop::net::kMaxPeers] = {};   // HOST: each sender's

// A mirror of the host's prop element (a shared prop), by its eid; 0 for anything else.
uint32_t SharedPropEid(void* o) {
    if (!o || !R::IsLive(o) || !ue_wrap::prop::IsDescendantOfProp(o)) return 0;
    const coop::element::ElementId eid = coop::element::Registry::Get().EidForActor(o);
    const coop::element::Element* const el = eid != coop::element::kInvalidId ? coop::element::Registry::Get().Get(eid) : nullptr;
    return el && el->IsMirror() && el->GetType() == coop::element::ElementType::Prop ? static_cast<uint32_t>(eid) : 0u;
}

bool BuildSpawn(void* actor, int classId, coop::net::ExplosionSpawnPayload& p);

void OnBirth(void* /*context*/, void* sourceObject, void* result) {
    if (!result) return;
    if (!coop::spawn_authority::IsActiveClientSession()) {
        // HOST: a prop whose blast a client's request just made here goes off once: its own copy, set off by that blast's
        // push a moment later, makes none of its own.
        if (sourceObject && !g_propAskAt.empty()) {
            const coop::element::ElementId eid = coop::element::Registry::Get().EidForActor(sourceObject);
            const auto it = eid != coop::element::kInvalidId ? g_propAskAt.find(static_cast<uint32_t>(eid)) : g_propAskAt.end();
            bool byName = false;
            if (it != g_propAskAt.end() && NowMs() < it->second + 1500 && X::ClassIdOf(R::ClassOf(result), byName) >= 0) {
                if (void** r = static_cast<void**>(UH::CurrentResult())) *r = nullptr;
                const int32_t index = R::InternalIndexOf(result);
                GT::Post([result, index] {
                    if (R::IsLiveByIndex(result, index)) E::DestroyActor(result);
                });
                UE_LOGI("[EXPLOSION] HOST: prop eid=%u's own second blast dissolved (its requested one was made)",
                        static_cast<unsigned>(eid));
                return;
            }
        }
        if (g_birthLog) {
            bool hostByName = false;
            const int classId = X::ClassIdOf(R::ClassOf(result), hostByName);
            if (classId >= 0)
                UE_LOGI("[EXPLOSION] host birth src=%ls class=%d",
                        sourceObject ? R::ClassNameOf(sourceObject).c_str() : L"?", classId);
        }
        return;
    }
    coop::explosion_request::OnClientProjectileBirth(result);
    bool byName = false;
    const int classId = X::ClassIdOf(R::ClassOf(result), byName);
    if (classId < 0) return;
    if (InLaneSpawnScope()) return;
    if (classId == static_cast<int>(X::Cls::Explosion)) coop::explosion_request::OnClientBirth(sourceObject, result);
    // A shared prop's own explosion, no source kind of the request lane's: kept to its begin play, whose capture reads it
    // and asks the host for it (OnCapturePre); the explosion itself never runs here.
    // So is a grenade's or a pipe bomb's out of the hand (the request lane asks for one only in it), and the blast of this
    // player's own held item that is no source kind (a rifle's shot, the fork in a socket): that one with no prop (eid 0).
    {
        namespace XS = ue_wrap::explosion_source;
        const XS::Kind k = XS::KindOfClass(sourceObject ? R::ClassOf(sourceObject) : nullptr);
        const bool inHand = sourceObject && coop::hand_item::IsLocalHandViewActor(sourceObject);
        const bool thrown = (k == XS::Kind::Grenade || k == XS::Kind::Pipebomb || k == XS::Kind::PoopGrenade ||
                             k == XS::Kind::SoapGrenade) && !inHand;
        const uint32_t eid = SharedPropEid(sourceObject);
        if ((eid && (k == XS::Kind::None || thrown)) || (inHand && k == XS::Kind::None)) {
            g_propBlasts.push_back(PropBlast{result, R::InternalIndexOf(result), eid, NowMs()});
            UE_LOGI("[EXPLOSION] a %s explosion here (src=%ls eid=%u): asked of the host at its begin play",
                    eid ? "shared prop's" : "held item's", R::ClassNameOf(sourceObject).c_str(), eid);
            return;
        }
    }
    const int32_t index = R::InternalIndexOf(result);
    if (void** r = static_cast<void**>(UH::CurrentResult())) *r = nullptr;
    GT::Post([result, index] {
        if (!R::IsLiveByIndex(result, index)) return;
        if (E::DestroyActor(result)) ++g_counters.destroyedByTask;
    });
    ++g_counters.dissolved;
    if (byName) ++g_counters.dissolvedByName;
    g_counters.lastDissolved      = result;
    g_counters.lastDissolvedIndex = index;
    char where[160] = "";
    if (g_birthLog) DescribeRoot(result, where, sizeof(where));
    UE_LOGI("[EXPLOSION] dissolved role=client src=%ls by=%s%s",
            sourceObject ? R::ClassNameOf(sourceObject).c_str() : L"?", byName ? "name" : "class", where);
}

// The host's capture: at an explosion's begin-play, where the Blueprint's own writes are done, its class, transform
// and parameters are built into an ExplosionSpawn. Always Run: the host's explosion is the game's own.
bool BuildSpawn(void* actor, int classId, coop::net::ExplosionSpawnPayload& p) {
    X::Params params{};
    if (!X::ReadParams(actor, params) || !X::ReadTransform(actor, p.loc, p.rot, p.scale)) return false;
    p.classId = static_cast<uint8_t>(classId);
    p.flags = static_cast<uint8_t>((params.ignoreWalls ? 1u : 0u) | (params.skipSetting ? 2u : 0u));
    p.objType = static_cast<uint8_t>(params.objType < 0 ? 0 : (params.objType > 255 ? 255 : params.objType));
    p.damage = params.damage;
    p.radius = params.radius;
    p.force = params.force;
    p.fireStrength = params.fireStrength;
    p.fireFuel = params.fireFuel;
    p.innerShake = params.innerShake;
    p.outerShake = params.outerShake;
    // The actor the blast must not hurt: an element by its id, else a server box by its list index.
    if (void* ignore = X::FirstIgnore(actor)) {
        const coop::element::ElementId eid = coop::element::Registry::Get().EidForActor(ignore);
        if (eid != coop::element::kInvalidId) {
            p.ignoreKind = 1;
            p.ignoreId = eid;
        } else if (const int32_t box = ue_wrap::serverbox::IndexOf(ignore); box >= 0) {
            p.ignoreKind = 2;
            p.ignoreId = static_cast<uint32_t>(box);
        }
    }
    return true;
}

// CLIENT: a held shared prop's explosion at its begin play: read, asked of the host, and never run here.
SG::Verdict ClientPropBlastPre(coop::net::Session& s, void* actor) {
    const uint64_t now = NowMs();
    for (size_t i = 0; i < g_propBlasts.size();) {
        const PropBlast b = g_propBlasts[i];
        const bool stale = now > b.atMs + 5000;
        if (b.actor != actor && !stale) {
            ++i;
            continue;
        }
        g_propBlasts[i] = g_propBlasts.back();
        g_propBlasts.pop_back();
        if (b.actor != actor) continue;
        bool byName = false;
        coop::net::PropExplosionRequestPayload p{};
        p.eid = b.eid;
        const int classId = X::ClassIdOf(R::ClassOf(actor), byName);
        if (classId >= 0 && BuildSpawn(actor, classId, p.blast))
            s.SendReliable(coop::net::ReliableKind::PropExplosionRequest, &p, sizeof(p));
        UE_LOGI("[EXPLOSION] a shared prop's explosion (eid=%u class=%d) asked of the host", b.eid, classId);
        GT::Post([actor, index = b.index] {
            if (R::IsLiveByIndex(actor, index)) E::DestroyActor(actor);
        });
        return SG::Verdict::Cancel;
    }
    return SG::Verdict::Run;
}

SG::Verdict OnCapturePre(const SG::Call& c) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (c.object && s && s->connected() && s->role() == coop::net::Role::Client && !g_propBlasts.empty())
        return ClientPropBlastPre(*s, c.object);
    if (!c.object || !s || !s->connected() || s->role() != coop::net::Role::Host || !s->AnyWorldReadyPeer())
        return SG::Verdict::Run;
    bool byName = false;
    const int classId = X::ClassIdOf(R::ClassOf(c.object), byName);
    if (classId < 0) return SG::Verdict::Run;
    coop::net::ExplosionSpawnPayload p{};
    if (!BuildSpawn(c.object, classId, p)) {
        if (!g_captureReadLogged) {
            g_captureReadLogged = true;
            UE_LOGE("[EXPLOSION] host capture could not read an explosion's parameters or transform; it is not sent");
        }
        return SG::Verdict::Run;
    }
    ++g_counters.captured;
    // Declared divergence from MTA, which relays an explosion only to the players within MAX_EXPLOSION_SYNC_DISTANCE
    // (CGame.cpp:2932-2943): here every client gets it. The victim computes its own damage on its own copy and the
    // host has no camera to cull by, and COOP_scope syncs the whole map with events broadcast unconditionally (Source
    // culls its explosion effect by PAS too). The session leaves out a peer whose world is not ready, and the
    // capture does not run without a ready peer, so a false return is a real refusal. A send that fails is a
    // one-shot cue lost, never retried.
    if (!s->SendReliable(coop::net::ReliableKind::ExplosionSpawn, &p, sizeof(p))) {
        ++g_counters.sendFailed;
        if (!g_sendFailLogged) {
            g_sendFailLogged = true;
            UE_LOGW("[EXPLOSION] host capture send class=%d failed to every world-ready peer; not retried", classId);
        }
    }
    UE_LOGI("[EXPLOSION] host capture class=%d", classId);
    return SG::Verdict::Run;
}

}  // namespace

void Install(coop::net::Session* s) {
    g_session.store(s, std::memory_order_release);
    coop::explosion_request::Install(s);
    coop::salt_rocket_flight::Install(s);
    coop::salt_rocket_ignite::Install(s);
    const bool birthSettled = g_hookInstalled || g_gaveUp;
    const bool captureSettled = g_captureInstalled || g_captureGaveUp;
    if (birthSettled && captureSettled) return;
    const uint64_t now = NowMs();
    if (now < g_nextTryMs) return;
    g_nextTryMs = now + kResolveRetryMs;
    if (!birthSettled) {
        const ue_wrap::facts::Resolved fn = ue_wrap::facts::Resolve(kRowBeginDeferred);
        if (fn && UH::InstallPostHook(fn, &OnBirth)) {
            g_birthLog = coop::config::ResolveFlag(::coop::config_registry::rows::explosion_birth_log);
            g_hookInstalled = true;
            UE_LOGI("[EXPLOSION] birth seam installed on BeginDeferredActorSpawnFromClass");
        } else if (++g_tries >= kMaxResolveTries) {
            g_gaveUp = true;
            UE_LOGE("[EXPLOSION] BeginDeferredActorSpawnFromClass did not resolve or would not take a post hook in "
                    "%d tries; a client's own explosions are not dissolved", kMaxResolveTries);
        }
    }
    if (!captureSettled) {
        if (!g_captureRegistered) {
            if (SG::WatchName(kRowCaptureBeginPlay, kTagCapture, &OnCapturePre, nullptr)) {
                g_captureRegistered = true;
            } else if (++g_captureTries >= kMaxResolveTries) {
                g_captureGaveUp = true;
                UE_LOGE("[EXPLOSION] the capture watch was refused %d times; the host's explosions are not sent",
                        kMaxResolveTries);
            }
        }
        // WatchName returns at registration; the watch intercepts only once its name resolved.
        if (g_captureRegistered) {
            SG::ResolvePendingNames();
            if (SG::NameWatchLive(kRowCaptureBeginPlay, kTagCapture)) {
                g_captureInstalled = true;
                UE_LOGI("[EXPLOSION] capture watch installed on explosion_C::ReceiveBeginPlay");
            } else if (SG::NameWatchSettled(kRowCaptureBeginPlay, kTagCapture)) {
                g_captureGaveUp = true;
                UE_LOGE("[EXPLOSION] the capture watch settled dead in the script gate; the host's explosions are "
                        "not sent");
            }
        }
    }
}

void Tick() {
    void* world = ue_wrap::world_identity::CurrentWorld();
    if (world != g_lastWorld) {
        g_lastWorld = world;
        X::Reset();
        ue_wrap::explosion_source::Reset();
        coop::explosion_request::OnWorldChange();
        coop::salt_rocket_flight::OnWorldChange();
        coop::salt_rocket_ignite::OnWorldChange();
    }
    X::Resolve();
    coop::explosion_request::Tick();
    coop::salt_rocket_flight::Tick();
    coop::salt_rocket_ignite::Tick();
}

void OnDisconnect() {
    coop::explosion_request::OnDisconnect();
    coop::salt_rocket_flight::OnDisconnect();
    coop::salt_rocket_ignite::OnDisconnect();
    const Counters c = GetCounters();
    if (c.dissolved || c.captured || c.applied[0] || c.applied[1] || c.applied[2])
        UE_LOGI("[EXPLOSION] session end: dissolved=%u byName=%u destroyedByTask=%u captured=%u sendFailed=%u "
                "applied=%u/%u/%u", c.dissolved, c.dissolvedByName, c.destroyedByTask, c.captured, c.sendFailed,
                c.applied[0], c.applied[1], c.applied[2]);
    X::Reset();
    g_lastWorld = nullptr;
    g_counters  = Counters{};
    g_propBlasts.clear();
    g_propAskAt.clear();
    for (uint64_t& t : g_slotAskAt) t = 0;
    std::memset(g_dropLogged, 0, sizeof(g_dropLogged));
    g_captureReadLogged = false;
    g_sendFailLogged = false;
}

LaneSpawnScope::LaneSpawnScope() { ++t_laneScopeDepth; }
LaneSpawnScope::~LaneSpawnScope() { --t_laneScopeDepth; }

bool InLaneSpawnScope() { return t_laneScopeDepth > 0; }

Counters GetCounters() { return g_counters; }

// The checks every received explosion passes, a host's or a client's request alike.
bool SpawnSane(const coop::net::ExplosionSpawnPayload& p);

bool OnSpawnReceived(const uint8_t* data, size_t len) {
    coop::net::ExplosionSpawnPayload p{};
    if (!data || len != sizeof(p)) {
        Drop(DropReason::Length, "receive");
        return false;
    }
    std::memcpy(&p, data, sizeof(p));
    if (!SpawnSane(p)) return false;
    GT::Post([p] { Apply(p); });
    return true;
}

bool SpawnSane(const coop::net::ExplosionSpawnPayload& p) {
    if (p.classId >= static_cast<uint8_t>(X::Cls::Count)) {
        Drop(DropReason::Class, "receive");
        return false;
    }
    if (p.ignoreKind > 2) {
        Drop(DropReason::IgnoreKind, "receive");
        return false;
    }
    if ((p.flags & ~3u) != 0) {
        Drop(DropReason::Flags, "receive");
        return false;
    }
    if (!AllFinite(p.loc, 3) || !AllFinite(p.rot, 3) || !AllFinite(p.scale, 3) || !std::isfinite(p.damage) ||
        !std::isfinite(p.radius) || !std::isfinite(p.force) || !std::isfinite(p.fireStrength) ||
        !std::isfinite(p.fireFuel) || !std::isfinite(p.innerShake) || !std::isfinite(p.outerShake)) {
        Drop(DropReason::NonFinite, "receive");
        return false;
    }
    for (const float c : p.loc) {
        if (std::fabs(c) > coop::net::kMaxCoord) {
            Drop(DropReason::Coord, "receive");
            return false;
        }
    }
    // The open bound of SanitizeWireScaleAxis, but a drop and not its fallback to 1.
    for (const float s : p.scale) {
        if (!(s > 0.01f && s < 100.f)) {
            Drop(DropReason::Scale, "receive");
            return false;
        }
    }
    if (!InRange(p.radius, 0.f, kMaxRadius) || !InRange(p.innerShake, 0.f, kMaxShake) ||
        !InRange(p.outerShake, 0.f, kMaxShake) || !InRange(p.force, -kMaxForce, kMaxForce) ||
        !InRange(p.damage, 0.f, kMaxDamage) || !InRange(p.fireStrength, 0.f, kMaxFire) ||
        !InRange(p.fireFuel, 0.f, kMaxFire)) {
        Drop(DropReason::Range, "receive");
        return false;
    }
    return true;
}

// HOST: a client's shared prop's explosion. Its prop must stand here near the place (a prop already gone took its own
// blast, the host's, with it), the sender's body within reach, and neither the prop nor the sender asked a moment ago.
void OnPropRequest(int senderSlot, const uint8_t* data, size_t len) {
    coop::net::PropExplosionRequestPayload p{};
    if (!data || len != sizeof(p) || senderSlot < 1 || senderSlot >= static_cast<int>(coop::net::kMaxPeers)) return;
    std::memcpy(&p, data, sizeof(p));
    if (!SpawnSane(p.blast)) return;
    const uint64_t now = NowMs();
    void* const src = coop::element::LivePropActor(static_cast<coop::element::ElementId>(p.eid));
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(senderSlot));
    ue_wrap::FVector at{}, body{};
    const auto dist2 = [&](const ue_wrap::FVector& a) {
        const float dx = a.X - p.blast.loc[0], dy = a.Y - p.blast.loc[1], dz = a.Z - p.blast.loc[2];
        return dx * dx + dy * dy + dz * dz;
    };
    const auto it = g_propAskAt.find(p.eid);
    if (p.eid == 0) {
        // A held item's own blast (its holder's): no prop to stand; the sender's body within 150 m of it, at its pace.
        const bool near = rp && rp->valid() && E::TryGetActorLocation(rp->GetActor(), body) && dist2(body) <= 15000.f * 15000.f;
        const char* why = !near ? "the sender is far" : g_slotAskAt[senderSlot] && now < g_slotAskAt[senderSlot] + 150 ? "too soon" : nullptr;
        if (why) {
            UE_LOGI("[EXPLOSION] HOST refused slot %d's held item's explosion: %s", senderSlot, why);
            return;
        }
        g_slotAskAt[senderSlot] = now;
        const X::Cls cls = static_cast<X::Cls>(p.blast.classId);
        if (!X::ResolveNow(cls)) return;
        const X::Params params{p.blast.damage, p.blast.radius, p.blast.force, p.blast.fireStrength, p.blast.fireFuel,
                               p.blast.innerShake, p.blast.outerShake, static_cast<int32_t>(p.blast.objType),
                               (p.blast.flags & 1u) != 0, (p.blast.flags & 2u) != 0};
        void* const actor = X::SpawnDeferred(cls, p.blast.loc, p.blast.rot, p.blast.scale, params, IgnoreActorOf(p.blast));
        UE_LOGI("[EXPLOSION] HOST made slot %d's held item's explosion (class=%u ok=%d)", senderSlot,
                static_cast<unsigned>(p.blast.classId), actor ? 1 : 0);
        return;
    }
    const char* why = !src                                                               ? "its prop is gone here"
                      : !E::TryGetActorLocation(src, at) || dist2(at) > 600.f * 600.f     ? "not at its prop"
                      : !rp || !rp->valid() || !E::TryGetActorLocation(rp->GetActor(), body) || dist2(body) > 8000.f * 8000.f
                          ? "the sender is far"
                      : it != g_propAskAt.end() && now < it->second + 2000               ? "its prop asked a moment ago"
                      : g_slotAskAt[senderSlot] && now < g_slotAskAt[senderSlot] + 150   ? "too soon"
                                                                                         : nullptr;
    if (why) {
        UE_LOGI("[EXPLOSION] HOST refused slot %d's prop explosion (eid=%u): %s", senderSlot, p.eid, why);
        return;
    }
    g_propAskAt[p.eid] = now;
    g_slotAskAt[senderSlot] = now;
    const X::Cls cls = static_cast<X::Cls>(p.blast.classId);
    if (!X::ResolveNow(cls)) return;
    const X::Params params{p.blast.damage, p.blast.radius, p.blast.force, p.blast.fireStrength, p.blast.fireFuel,
                           p.blast.innerShake, p.blast.outerShake, static_cast<int32_t>(p.blast.objType),
                           (p.blast.flags & 1u) != 0, (p.blast.flags & 2u) != 0};
    // The host's own: its capture sends it to every peer, the sender too. It spares its own prop (that copy's end is the
    // sender's destroy), and a blast that copy makes of its own in the next moment is dissolved (OnBirth).
    p.blast.ignoreKind = 1;
    p.blast.ignoreId = p.eid;
    void* const actor = X::SpawnDeferred(cls, p.blast.loc, p.blast.rot, p.blast.scale, params, IgnoreActorOf(p.blast));
    UE_LOGI("[EXPLOSION] HOST made slot %d's prop explosion (eid=%u class=%u ok=%d)", senderSlot, p.eid,
            static_cast<unsigned>(p.blast.classId), actor ? 1 : 0);
}

// MTA resolves the position against the client's copy of the origin and warps the victim back by the latency when
// there is none (CPacketHandler.cpp:4620-4670); here the position is the host's, absolute, with no compensation.
void Apply(const coop::net::ExplosionSpawnPayload& p) {
    if (!coop::spawn_authority::IsActiveClientSession() || InLaneSpawnScope()) return;
    // Without the birth seam this client's own game runs its explosions too, so the host's copy would be a second.
    if (!g_hookInstalled) return Drop(DropReason::Parking, "apply (the birth seam is not installed)");
    if (!coop::explosion_parking::Live()) return Drop(DropReason::Parking, "apply");
    const X::Cls cls = static_cast<X::Cls>(p.classId);
    if (!X::ResolveNow(cls)) return Drop(DropReason::Class, "apply");
    const X::Params params{p.damage, p.radius, p.force, p.fireStrength, p.fireFuel, p.innerShake, p.outerShake,
                           static_cast<int32_t>(p.objType), (p.flags & 1u) != 0, (p.flags & 2u) != 0};
    void* actor = nullptr;
    {
        LaneSpawnScope scope;  // the birth seam leaves the lane's own spawn alone
        actor = X::SpawnDeferred(cls, p.loc, p.rot, p.scale, params, IgnoreActorOf(p));
    }
    if (!actor) {
        UE_LOGW("[EXPLOSION] apply class=%u spawned nothing", static_cast<unsigned>(p.classId));
        return;
    }
    ++g_counters.applied[p.classId];
    // A monotonic stamp (the log's own has a one-second grain), so a drill can time a blast against the laser that
    // made it: the Octa lane logs the laser's `t=` from the same clock.
    g_counters.lastApplyMs = coop::net::NowMs();
    UE_LOGI("[EXPLOSION] apply class=%u t=%llu", static_cast<unsigned>(p.classId),
            static_cast<unsigned long long>(g_counters.lastApplyMs));
}

}  // namespace coop::explosion_sync
