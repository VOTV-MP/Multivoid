// coop/props/hand_give.cpp -- see coop/props/hand_give.h.

#include "coop/props/hand_give.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/bind_wait.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/interactables/physmods_ask.h"  // OnTaken: a module's slot is held until its grip ends
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/props/host_spawn_watcher.h"
#include "coop/props/prop_drive_stream.h"
#include "coop/props/remote_prop.h"
#include "remote_prop_drive.h"   // RemoteHandHolderOf (src-private, not under include/)
#include "coop/creatures/erie_carry.h"
#include "coop/props/trash_channel.h"

#include "ue_wrap/actors/player_grab.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"

#include <cmath>
#include <cstring>
#include <vector>

namespace coop::hand_give {
namespace {

namespace E = ue_wrap::engine;
namespace N = coop::net;
namespace R = ue_wrap::reflection;

constexpr float kReachCm = 400.f;   // a piece farther from the camera than this is not taken

struct Owed {
    uint8_t slot = 0;
    Into into = Into::Grip;
    ue_wrap::CachedObjRef actor;
    BeforeGive before = nullptr;
    uint32_t ctx = 0;

    void Tell(uint32_t eid) const {
        if (before) before(slot, eid, ctx);
    }
};
std::vector<Owed> g_owed;                    // HOST: gives waiting for their prop's element id
std::vector<N::HandGivePayload> g_ready;     // CLIENT: given props bound here, not yet taken
uint32_t g_lastGiveEid = 0;
dev::Found g_lastFound;
bool g_keepInGrip = false;  // [dev] the module drill's

// The pile take drill reads how the copy was found; no other take pays for the reading.
bool DrillArmed() {
    static const bool s = coop::config::ResolveEnum(coop::config_registry::rows::pile_take_drill) != "off";
    return s;
}

bool TakeOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::hand_give_off);
    return s;
}

void ReplayGive(const uint8_t* bytes, size_t n, int /*senderSlot*/) {
    N::HandGivePayload give{};
    if (n != sizeof(give)) return;
    std::memcpy(&give, bytes, sizeof(give));
    g_ready.push_back(give);
}

// The gripped prop goes on into the hand slot, or into the inventory when the hand is full: the game's own verbs, which
// ask the host for the prop as a player's own press does.
void IntoHand(void* local, void* actor, uint32_t eid) {
    E::MainPlayerGrabState hands{};
    if (!E::ReadMainPlayerGrabState(local, hands)) {
        UE_LOGW("hand_give: eid=%u stays in the grip, the player's hands cannot be read", eid);
        return;
    }
    const bool empty = !hands.holdingActor;
    bool took = false;   // false when the verb was cancelled and asked of the host
    const bool ran = empty ? E::CallMainPlayerHoldObject(local, actor, took)
                           : E::CallPutObjectInventory2(local, actor, /*noNotify=*/false, took);
    if (ran)
        UE_LOGI("hand_give: eid=%u asked into the %s", eid, empty ? "hand" : "inventory");
    else
        UE_LOGW("hand_give: eid=%u stays in the grip, the %s verb did not run", eid, empty ? "hold" : "inventory");
}

// Why the player does not take the piece now, or null.
const char* Refusal(void* local, void* actor) {
    bool ragdoll = false, dead = false;
    if (E::ReadMainPlayerRagdollState(local, ragdoll, dead) && (ragdoll || dead)) return "the player is dead or fallen";
    void* seat = nullptr;
    if (E::ReadMainPlayerSittingOn(local, seat) && seat) return "the player is seated";
    E::MainPlayerGrabState hands{};
    if (!E::ReadMainPlayerGrabState(local, hands)) return "the player's hands cannot be read";
    if (hands.grabbingActor && R::IsLive(hands.grabbingActor)) return "the player holds something";
    if (coop::trash_channel::ClientCarryEid() != coop::element::kInvalidId) return "the player carries a clump";
    if (coop::erie_carry::CarriedEid()) return "the player carries an Erie";
    uint8_t holder = 0;
    uint16_t holdGen = 0;
    if (coop::remote_prop::RemoteHandHolderOf(actor, holder, holdGen)) return "another player holds it";
    ue_wrap::FVector cam{}, at{};
    if (!E::ReadMainPlayerCameraLocation(local, cam) || !E::TryGetActorLocation(actor, at))
        return "its distance cannot be read";
    const float dx = at.X - cam.X, dy = at.Y - cam.Y, dz = at.Z - cam.Z;
    return dx * dx + dy * dy + dz * dz > kReachCm * kReachCm ? "it is too far from the player" : nullptr;
}

// True when the prop went into the grip.
bool Take(void* local, uint32_t eid, Into into) {
    void* const actor = coop::remote_prop::ResolveLiveActorByEid(eid);
    if (!actor) {
        UE_LOGI("hand_give: eid=%u not taken, the prop is gone", eid);
        return false;
    }
    if (DrillArmed()) {   // before the unpark below changes what it reads
        const ue_wrap::FVector v = E::GetActorVelocity(actor);
        g_lastFound = {coop::prop_drive_stream::IsParked(actor), std::sqrt(v.X * v.X + v.Y * v.Y + v.Z * v.Z)};
    }
    if (TakeOff()) {
        UE_LOGI("hand_give: eid=%u: the give came and was not taken (hand_give_off)", eid);
        return false;
    }
    if (const char* why = Refusal(local, actor)) {
        UE_LOGI("hand_give: eid=%u lies where it is: %s", eid, why);
        return false;
    }
    // A birth still falling is parked here, and the game grips only a simulating body.
    coop::prop_drive_stream::UnparkForGrab(actor);
    if (!ue_wrap::player_grab::PickUpIntoHand(local, actor)) {
        UE_LOGI("hand_give: eid=%u lies where it is: the game's grip did not hold it", eid);
        return false;
    }
    UE_LOGI("hand_give: eid=%u taken into the hand", eid);
    if (into == Into::Hand && !g_keepInGrip) IntoHand(local, actor, eid);
    return true;
}

}  // namespace

void Give(uint8_t slot, void* actor, Into into, BeforeGive before, uint32_t ctx) {
    if (!actor) return;
    Owed o;
    o.slot = slot;
    o.into = into;
    o.before = before;
    o.ctx = ctx;
    o.actor.Set(actor);
    g_owed.push_back(o);
}

void HostTick(N::Session& session) {
    if (g_owed.empty()) return;
    size_t kept = 0;
    for (size_t i = 0; i < g_owed.size(); ++i) {
        const Owed o = g_owed[i];
        void* const actor = o.actor.Get();
        if (!actor) {
            UE_LOGI("hand_give: the prop for slot %u is gone before its give", static_cast<unsigned>(o.slot));
            o.Tell(0);
            continue;
        }
        const coop::element::ElementId eid = coop::element::Registry::Get().EidForActor(actor);
        if (eid != coop::element::kInvalidId) {
            N::HandGivePayload p{};
            p.eid = static_cast<uint32_t>(eid);
            p.into = static_cast<uint8_t>(o.into);
            o.Tell(p.eid);
            if (!session.SendReliableToSlot(o.slot, N::ReliableKind::HandGive, &p, sizeof(p)))
                UE_LOGW("hand_give: eid=%u for slot %u was not sent", p.eid, static_cast<unsigned>(o.slot));
            continue;
        }
        if (coop::host_spawn_watcher::IsPendingSpawn(actor)) {
            g_owed[kept++] = o;
            continue;
        }
        UE_LOGW("hand_give: the prop for slot %u has no id and none is coming; it lies where it was made",
                static_cast<unsigned>(o.slot));
        o.Tell(0);
    }
    g_owed.resize(kept);
}

void OnGive(uint32_t eid, Into into) {
    g_lastGiveEid = eid;
    N::HandGivePayload give{};
    give.eid = eid;
    give.into = static_cast<uint8_t>(into);
    if (coop::remote_prop::ResolveLiveActorByEid(eid)) {
        g_ready.push_back(give);
        return;
    }
    const uint16_t kind = static_cast<uint16_t>(N::ReliableKind::HandGive);
    if (!coop::element::bind_wait::Hold(eid, kind, /*senderSlot=*/0, &ReplayGive, &give, sizeof(give),
                                        /*coalesce=*/true)) {
        coop::element::bind_wait::NoteNeverBound(kind, eid);
        coop::physmods_ask::OnTaken(eid, false);
    }
}

void TakeReady(void* local) {
    if (g_ready.empty() || !local) return;
    for (size_t i = 0; i < g_ready.size(); ++i) {
        const bool gripped = Take(local, g_ready[i].eid, static_cast<Into>(g_ready[i].into));
        coop::physmods_ask::OnTaken(g_ready[i].eid, gripped);
    }
    g_ready.clear();
}

void OnPeerLeft(uint8_t slot) {
    size_t kept = 0;
    for (size_t i = 0; i < g_owed.size(); ++i) {
        if (g_owed[i].slot != slot) g_owed[kept++] = g_owed[i];
        else g_owed[i].Tell(0);
    }
    g_owed.resize(kept);
}

void OnClientWorldReady() { g_ready.clear(); }

void OnDisconnect() {
    g_owed.clear();
    g_ready.clear();
    g_lastGiveEid = 0;
    g_lastFound = {};
    g_keepInGrip = false;
}

namespace dev {
void KeepInGrip(bool on) { g_keepInGrip = on; }
uint32_t LastGiveEid() { return g_lastGiveEid; }
size_t Waiting() { return g_owed.size(); }
Found LastFound() { return g_lastFound; }
}  // namespace dev

}  // namespace coop::hand_give
