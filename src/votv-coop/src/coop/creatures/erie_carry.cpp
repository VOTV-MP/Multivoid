// coop/creatures/erie_carry.cpp -- see coop/creatures/erie_carry.h.
//
// 0.9.0n eriePlushLive_C.actionOptionIndex 7 mints the form's drag class at its own transform, calls the player's
// pickupObjectDirect with it and ends the Erie. erieDrag_C's tick traces from its last place to its new one against the
// static world: a floor or a wall it met makes the Erie again, and the drag ends.

#include "coop/creatures/erie_carry.h"

#include "coop/dev/erie_red.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/puppet_hold.h"
#include "coop/player/remote_player.h"
#include "coop/props/trash_channel.h"      // SendThrowIntent
#include "coop/world/world_actor_sync.h"   // HostEnroll

#include "ue_wrap/actors/player_grab.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"

namespace coop::erie_carry {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace ER = coop::dev::erie_red;
namespace PG = ue_wrap::player_grab;

constexpr uint8_t kActionPickUp = 7;
constexpr const wchar_t* kDrag = L"erieDrag_C";   // its evil and good forms are its children

struct Hold {
    uint32_t eid = 0;   // the drag's element id, 0 for no hold
    ue_wrap::CachedObjRef drag;
    coop::puppet_hold::InView turn;
};
Hold g_holds[N::kMaxPeers];   // HOST, by the carrier's slot
int g_held = 0;               // how many stand
uint32_t g_owedOff[N::kMaxPeers] = {};   // HOST, by slot: the drag of an ended hold its carrier is still to be told of
int g_owed = 0;                          // how many wait

uint32_t g_carried = 0;       // the guest's own
bool g_asked = false;         // its let-go or throw is on its way

dev::Counts g_counts;
dev::LeaveEnds g_leaveEnds;

bool InRoster(uint8_t slot) { return slot >= 1 && slot < N::kMaxPeers; }

coop::RemotePlayer* StandingPuppet(uint8_t slot) {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(slot);
    return rp && rp->valid() && !rp->IsRagdollDisplayed() ? rp : nullptr;
}

// False when the send did not go out.
bool Tell(N::Session& s, uint8_t slot, uint32_t eid, bool on) {
    N::ErieCarryPayload p{};
    p.eid = eid;
    p.on = on ? 1 : 0;
    return s.SendReliableToSlot(slot, N::ReliableKind::ErieCarry, &p, sizeof(p));
}

// The ends that did not go out, tried again until they do.
void TellOwed(N::Session& s) {
    for (uint8_t slot = 1; slot < N::kMaxPeers; ++slot) {
        if (!g_owedOff[slot] || !Tell(s, slot, g_owedOff[slot], false)) continue;
        g_owedOff[slot] = 0;
        --g_owed;
    }
}

// The puppet's hand opens, as the game's own let-go: the body keeps the velocity the hold gave it.
void Release(uint8_t slot, const Hold& h) {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(slot);
    if (rp && rp->valid() && h.drag.Alive()) E::ReleaseMainPlayerGrabIfHolding(rp->GetActor(), h.drag.Get());
}

// The hold ends and its drag, where it lives, falls. The record is out before the hand opens. The carrier is told.
void End(N::Session& s, uint8_t slot, uint32_t& counter, const char* why) {
    const Hold h = g_holds[slot];
    g_holds[slot] = Hold{};
    --g_held;
    ++counter;
    Release(slot, h);
    if (!Tell(s, slot, h.eid, false)) {
        g_owedOff[slot] = h.eid;
        ++g_owed;
    }
    UE_LOGI("erie_carry: HOST slot %u's hold of the drag eid %u ends: %s", static_cast<unsigned>(slot), h.eid, why);
}

N::Session* g_session = nullptr;   // the session the holds were begun in: a throw's and a leave's end are told on it

}  // namespace

const char* Refusal(uint8_t slot) {
    if (!InRoster(slot)) return "it is no guest";
    coop::RemotePlayer* const rp = StandingPuppet(slot);
    if (!rp) return "its puppet does not stand";
    if (g_holds[slot].eid) return "it carries an Erie";
    if (g_owedOff[slot]) return "the end of its last hold is still to be told";   // a new hold's word never passes it
    E::MainPlayerGrabState hands{};
    if (!E::ReadMainPlayerGrabState(rp->GetActor(), hands)) return "its hand cannot be read";
    return hands.grabbingActor && R::IsLive(hands.grabbingActor) ? "its hand holds something" : nullptr;
}

bool TakeUp(N::Session& s, uint8_t slot, void* erie) {
    coop::RemotePlayer* const rp = InRoster(slot) ? StandingPuppet(slot) : nullptr;
    void* const puppet = rp ? rp->GetActor() : nullptr;
    if (!puppet || !erie) return false;
    {
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(erie), L"actionOptionIndex"));
        if (!f.valid() || !f.Set<void*>(L"player", puppet) || !f.Set<uint8_t>(L"action", kActionPickUp)) return false;
        const PG::LookScope look(puppet);
        if (!look.ok() || !ue_wrap::Call(erie, f)) return false;   // the Erie ends in the call
    }
    E::MainPlayerGrabState hands{};
    void* const drag = E::ReadMainPlayerGrabState(puppet, hands) ? hands.grabbingActor : nullptr;
    if (!drag || !R::IsLive(drag) || !coop::hand_item::ClassNameIsA(R::ClassNameOf(drag), kDrag) || !PG::Grips(puppet, drag)) {
        UE_LOGW("erie_carry: HOST slot %u's puppet did not grip the Erie's drag: it falls where it was born",
                static_cast<unsigned>(slot));
        return true;
    }
    ue_wrap::FRotator rot{};
    const bool read = E::TryGetActorRotation(drag, rot);
    Hold h;
    h.eid = coop::world_actor_sync::HostEnroll(drag);   // told to everyone ahead of the carrier's word, on one lane
    if (!h.eid) {
        E::ReleaseMainPlayerGrabIfHolding(puppet, drag);
        UE_LOGW("erie_carry: HOST the drag in slot %u's puppet's hand has no element: let go", static_cast<unsigned>(slot));
        return true;
    }
    h.drag.Set(drag);
    if (read) h.turn = coop::puppet_hold::TurnInView(slot, rot);
    const bool ticking = coop::puppet_hold::StartHandle(slot);
    if (!Tell(s, slot, h.eid, true)) {   // a carrier that does not know could never let go
        E::ReleaseMainPlayerGrabIfHolding(puppet, drag);
        UE_LOGW("erie_carry: HOST slot %u could not be told it carries the drag eid %u: let go", static_cast<unsigned>(slot),
                h.eid);
        return true;
    }
    g_holds[slot] = h;
    ++g_held;
    ++g_counts.taken;
    g_session = &s;
    UE_LOGI("erie_carry: HOST slot %u carries the Erie's drag eid %u (the handle ticks: %d)", static_cast<unsigned>(slot),
            h.eid, ticking ? 1 : 0);
    return true;
}

bool OnThrowIntent(uint8_t slot, uint32_t eid, uint8_t mode, const ue_wrap::FVector& camFwd) {
    if (!InRoster(slot) || !eid || g_holds[slot].eid != eid || !g_session) return false;
    void* const drag = g_holds[slot].drag.Get();
    const bool hard = mode == N::throw_mode::kHardThrow;
    End(*g_session, slot, hard ? g_counts.thrown : g_counts.dropped, hard ? "thrown" : "let go");
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(slot);
    if (hard && drag && rp && rp->valid() && !ER::Is(ER::Red::NoThrow)) coop::puppet_hold::Throw(*rp, drag, camFwd);
    return true;
}

void Tick(N::Session& s) {
    if (g_owed) TellOwed(s);
    if (!g_held) return;
    void* const local = coop::players::Registry::Get().Local();
    for (uint8_t slot = 1; slot < N::kMaxPeers; ++slot) {
        Hold& h = g_holds[slot];
        if (!h.eid) continue;
        if (!h.drag.Alive()) {
            End(s, slot, g_counts.gone, "the drag is gone from the hand (landed, or taken by the host)");
            continue;
        }
        coop::RemotePlayer* rp = StandingPuppet(slot);
        if (!rp && ER::Is(ER::Red::NoLetGo)) rp = coop::players::Registry::Get().Puppet(slot);   // [dev] red noletgo
        if (!rp || !rp->valid()) {
            End(s, slot, g_counts.holderGone, "the carrier fell or is gone");
            continue;
        }
        if (local && R::IsLive(local) && E::IsMainPlayerGrabbing(local, h.drag.Get())) {   // two handles never pull one body
            End(s, slot, g_counts.gone, "the host's own hand took it");
            continue;
        }
        if (!PG::Grips(rp->GetActor(), h.drag.Get())) {   // another grab took the puppet's hand over
            End(s, slot, g_counts.gone, "the puppet's hand no longer grips it");
            continue;
        }
        ue_wrap::FVector at{};
        if (!ER::Is(ER::Red::NoHold)) coop::puppet_hold::Steer(*rp, h.turn, at);
    }
}

void OnPeerLeft(uint8_t slot) {
    if (!InRoster(slot)) return;
    if (g_holds[slot].eid && g_session && !ER::Is(ER::Red::NoLeave)) {   // [dev] red noleave
        ++g_leaveEnds.count;
        g_leaveEnds.eid = g_holds[slot].eid;
        End(*g_session, slot, g_counts.holderGone, "the carrier left");
    }
    if (g_owedOff[slot]) {   // nobody left to tell
        g_owedOff[slot] = 0;
        --g_owed;
    }
}

bool Carries(uint8_t slot) { return InRoster(slot) && g_holds[slot].eid; }

uint32_t CarriedEid() { return g_carried; }

void OnCarry(const N::ErieCarryPayload& p) {
    if (p.on) {
        g_carried = p.eid;
        g_asked = false;
    } else if (p.eid == g_carried) {
        g_carried = 0;
        g_asked = false;
    }
    UE_LOGI("erie_carry: CLIENT the hold of the drag eid %u %s", p.eid, p.on ? "begins" : "ended");
}

bool OnUsePress(N::Session& s) {
    if (!g_carried) return false;
    if (!g_asked) g_asked = coop::trash_channel::SendThrowIntent(s, g_carried, N::throw_mode::kRelease, ue_wrap::FVector{});
    return true;
}

bool OnFirePress(N::Session& s, const ue_wrap::FVector& camFwd) {
    if (!g_carried) return false;
    if (!g_asked) g_asked = coop::trash_channel::SendThrowIntent(s, g_carried, N::throw_mode::kHardThrow, camFwd);
    return true;
}

void OnDisconnect() {
    for (uint8_t slot = 1; slot < N::kMaxPeers; ++slot)
        if (g_holds[slot].eid) Release(slot, g_holds[slot]);   // the host's drag falls and lands
    for (Hold& h : g_holds) h = Hold{};
    g_held = 0;
    for (uint32_t& eid : g_owedOff) eid = 0;
    g_owed = 0;
    g_carried = 0;
    g_asked = false;
    g_session = nullptr;
    g_counts = dev::Counts{};
}

namespace dev {
const Counts& Read() { return g_counts; }
const LeaveEnds& ReadLeaveEnds() { return g_leaveEnds; }
uint32_t HeldEid(uint8_t slot) { return InRoster(slot) ? g_holds[slot].eid : 0; }
}  // namespace dev

}  // namespace coop::erie_carry
