// coop/world/greenfire_sync.cpp -- see coop/world/greenfire_sync.h.

#include "coop/world/greenfire_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/death_seam.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"  // kMaxPeers
#include "coop/world/world_actor_sync.h"   // IsMirroredActor

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/greenfire.h"
#include "ue_wrap/world/world_instances.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

namespace coop::greenfire_sync {
namespace {

namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace GF = ue_wrap::greenfire;
namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowExtinguish, "greenfire_sync", L"greenfire_C", L"extinguishFire", Declared);
constexpr int kTag = 0x47464931;  // 'GFI1'

constexpr int32_t kSendEvery = 8;            // touches left: every eighth value crosses, and none
constexpr float   kEidBound = 16777216.f;    // 2^24: every whole number below it is exact in a float
constexpr size_t  kMaxHeld = 8;

// A copy whose own ending this lane started: the actor, and its element until the host's destroy.
struct Ending {
    EL::ElementId eid;
    ue_wrap::CachedObjRef fire;
};

std::atomic<N::Session*> g_session{nullptr};
bool g_watchTried = false;
bool g_endSubscribed = false;

int32_t g_before = -1;        // HOST: the touches left as the running extinguishFire found them
bool g_ourTouch = false;      // CLIENT: the touch running now is this lane's own
uint32_t g_refused = 0;       // CLIENT: this player's touches refused on its copy
uint32_t g_endedByItself = 0; // CLIENT: copies whose own ending removed them
std::unordered_map<uint32_t, int32_t> g_held;  // CLIENT: the lowest count of a copy not made yet
std::vector<Ending> g_ending;                  // CLIENT

N::Session* RunningAs(N::Role role) {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() && s->role() == role ? s : nullptr;
}

// [dev] The drill's red arms (config_registry_rows_dev_own_roll.inc).
bool RedArm(const char* arm) {
    static const std::string s = coop::config::ResolveEnum(::coop::config_registry::rows::own_roll_red);
    return s == arm;
}

sg::Verdict OnExtinguishPre(const sg::Call& c) {
    if (RunningAs(N::Role::Host)) {
        if (!GF::ReadTouches(c.object, g_before)) g_before = -1;
        return sg::Verdict::Run;
    }
    if (!RunningAs(N::Role::Client) || g_ourTouch || !coop::world_actor_sync::IsMirroredActor(c.object))
        return sg::Verdict::Run;
    const uint32_t n = ++g_refused;
    if ((n & (n - 1)) == 0) UE_LOGI("greenfire_sync: client-refuse a touch of its copy %p (call #%u)", c.object, n);
    return sg::Verdict::Cancel;
}

void OnExtinguishPost(const sg::Call& c) {
    N::Session* const s = RunningAs(N::Role::Host);
    int32_t left = 0;
    if (!s || !c.object || !GF::ReadTouches(c.object, left) || left == g_before || left < 0 || left % kSendEvery != 0) return;
    if (RedArm("fire_count")) return;
    const EL::ElementId eid = EL::Registry::Get().EidForActor(c.object);
    if (eid == EL::kInvalidId || static_cast<float>(eid) >= kEidBound) return;  // not enrolled yet: its birth blob says it
    N::EventCuePayload p{};
    p.cueId = kCueGreenfireTouches;
    p.x = static_cast<float>(left);
    p.y = static_cast<float>(eid);
    for (int slot = 1; slot < coop::players::kMaxPeers; ++slot)
        if (s->IsSlotWorldReady(slot) && !s->SendReliableToSlot(slot, N::ReliableKind::EventCue, &p, sizeof(p)))
            UE_LOGW("greenfire_sync: the count %d was not sent to slot %d", left, slot);
}

// A copy's end of play after this lane started its ending: the ending's own, since the host's destroy left the actor.
void OnFireEnd(const EL::death_seam::ActorEnd& end) {
    for (auto it = g_ending.begin(); it != g_ending.end(); ++it) {
        if (it->fire.Slot() != end.slot) continue;
        g_ending.erase(it);
        ++g_endedByItself;
        UE_LOGI("greenfire_sync: the copy %p has ended by its own ending", end.actor);
        return;
    }
}

// The copy brought down to the host's `left`: written one above it and touched once, so the game's own script draws the flame,
// and at none plays the ending.
void Apply(uint32_t eid, void* fire, int32_t left) {
    int32_t now = 0;
    if (!GF::ReadTouches(fire, now) || left >= now || !GF::WriteTouches(fire, left + 1)) return;
    g_ourTouch = true;
    const bool touched = GF::Touch(fire);
    g_ourTouch = false;
    if (!touched) {
        UE_LOGW("greenfire_sync: eid=%u did not take the host's count %d", eid, left);
        return;
    }
    if (left != 0) return;
    Ending ending{static_cast<EL::ElementId>(eid), {}};
    ending.fire.Set(fire);
    g_ending.push_back(ending);
}

void Hold(uint32_t eid, int32_t left) {
    if (g_held.size() >= kMaxHeld && !g_held.count(eid)) return;
    int32_t& held = g_held.try_emplace(eid, left).first->second;  // its class may still be loading
    held = std::min(held, left);
}

}  // namespace

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (!session || g_watchTried) return;
    g_watchTried = true;
    if (sg::WatchName(kRowExtinguish, kTag, &OnExtinguishPre, &OnExtinguishPost))
        UE_LOGI("greenfire_sync: the fire's extinguishFire watch is registered");
    else
        UE_LOGE("greenfire_sync: the fire's extinguishFire watch was refused -- a client's copy keeps its own count and "
                "the host's is not sent");
}

void OnDisconnect() {
    g_held.clear();
    // A copy still ending bears nothing to its end, so its record outlives the session; the ids are the next session's.
    std::erase_if(g_ending, [](const Ending& e) { return !e.fire.Is(e.fire.Raw()); });
    for (Ending& e : g_ending) e.eid = EL::kInvalidId;
    g_session.store(nullptr, std::memory_order_release);
}

void OnMirrorMaterialized(uint32_t eid, void* actor, const uint8_t* birth, uint8_t birthLen) {
    if (!actor || !GF::IsClass(R::ClassOf(actor))) return;
    if (!g_endSubscribed) g_endSubscribed = EL::death_seam::SubscribeClass(GF::kClass, &OnFireEnd);
    int32_t left = -1;  // the birth blob's count, -1 for none
    if (birthLen == sizeof(left)) std::memcpy(&left, birth, sizeof(left));
    if (birthLen != 0 && (left < 0 || left > GF::kTouches)) {
        UE_LOGW("greenfire_sync: eid=%u birthLen=%u refused (not a count) -- the copy is whole", eid, birthLen);
        left = -1;
    }
    // Its pull at a player's eyes is each player's own; a copy made during the ending pulls nobody's.
    if (left != 0) E::SetActorTickEnabled(actor, true);
    // Its ending removes its spawner: this world's own, as the host's removes the host's.
    void* spawner[1] = {};
    if (ue_wrap::world_instances::Find(GF::kSpawnerClass, spawner, 1) < 1 || !GF::SetSpawner(actor, spawner[0]))
        UE_LOGW("greenfire_sync: eid=%u has no spawner here -- its ending leaves this world's standing", eid);
    if (left == 0) {
        // Joined during the host's ending: a copy without its flame. MTA sends a joiner a moving object in resume mode
        // (CEntityAddPacket.cpp:255-265, CPositionRotationAnimation.cpp:60-75) and a blown vehicle as its blow state with
        // no explosion replayed (CEntityAddPacket.cpp:458-470). This is the second shape, for the ending is one latent
        // chain of the fire's ubergraph with no entry in its middle.
        GF::WriteTouches(actor, 0);
        GF::Douse(actor);
    } else if (left > 0) {
        Apply(eid, actor, left);
    }
    const auto it = g_held.find(eid);
    if (it == g_held.end()) return;
    const int32_t held = it->second;
    g_held.erase(it);
    Apply(eid, actor, held);
}

bool OnMirrorDestroyed(uint32_t eid) {
    g_held.erase(eid);
    for (auto it = g_ending.begin(); it != g_ending.end(); ++it) {
        if (it->eid != static_cast<EL::ElementId>(eid)) continue;
        if (RedArm("fire_end")) {
            g_ending.erase(it);
            return false;
        }
        // MTA's client destroys an element on the server's remove packet (CPacketHandler.cpp:4298); this actor is kept,
        // out of the mirror table, for the ending it plays is the copy's own.
        it->eid = EL::kInvalidId;  // the id is used again; the record waits for the actor's end
        return true;
    }
    return false;
}

bool OnCue(const N::EventCuePayload& p) {
    if (p.cueId != kCueGreenfireTouches) return false;
    if (!RunningAs(N::Role::Client)) return true;
    const bool count = p.x >= 0.f && p.x < static_cast<float>(GF::kTouches) && p.x == std::floor(p.x);
    const bool id = p.y >= 1.f && p.y < kEidBound && p.y == std::floor(p.y);
    if (!count || !id || !EL::Registry::IsAllowedHostAllocatedEid(static_cast<uint32_t>(p.y))) {
        UE_LOGW("greenfire_sync: a count out of range -- dropped");
        return true;
    }
    const uint32_t eid = static_cast<uint32_t>(p.y);
    const int32_t left = static_cast<int32_t>(p.x);
    void* const fire = EL::LiveActorOfType(static_cast<EL::ElementId>(eid), EL::ElementType::WorldActor);
    if (!fire)
        Hold(eid, left);
    else if (GF::IsClass(R::ClassOf(fire)))
        Apply(eid, fire, left);
    return true;
}

bool IsEndingCopy(void* source) {
    if (!source) return false;
    for (const Ending& e : g_ending)
        if (e.fire.Is(source)) return true;
    return false;
}

namespace dev {
uint32_t RefusedTouches() { return g_refused; }
uint32_t EndedByItself() { return g_endedByItself; }
}  // namespace dev

}  // namespace coop::greenfire_sync
