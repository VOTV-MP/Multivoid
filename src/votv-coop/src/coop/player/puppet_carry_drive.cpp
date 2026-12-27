// coop/player/puppet_carry_drive.cpp -- see coop/player/puppet_carry_drive.h.

#include "coop/player/puppet_carry_drive.h"

#include "coop/net/protocol.h"       // TrashClumpPoseSnapshot (the carry pose batch entry)
#include "coop/net/session.h"        // PublishTrashCarryPose (host publish)
#include "coop/player/players_registry.h"
#include "coop/player/puppet_hold.h"      // the handle's target, from the puppet's view
#include "coop/player/remote_player.h"
#include "coop/props/trash_channel.h"     // IsCarrying / HasPendingSettle / CtxForEid / OnHolderGone
#include "ue_wrap/engine/engine.h"          // TryGetActorLocation / TryGetActorRotation
#include "ue_wrap/engine/engine_mainplayer.h"  // ReleaseMainPlayerGrabIfHolding
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"      // IsLiveAt / SlotOf
#include "ue_wrap/core/types.h"           // FVector / FRotator / NormalizeAxis

#include <cmath>
#include <cstdint>
#include <vector>

namespace coop::puppet_carry_drive {
namespace {

namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;

struct PuppetHeld {
    uint32_t eid   = 0;        // the trash entity
    uint8_t  slot  = 0;        // the peer whose puppet holds it
    void*    clump = nullptr;  // the held garbageClump actor (cross-tick: validate via clumpIdx)
    R::SlotId  clumpIdx;    // slot and serial captured at NotePuppetHeld (IsLiveAt)
    // FLIGHT (set by NoteLetGo: a throw, a holder gone): the puppet's handle let go, so the host
    // STOPS feeding it and the clump is a free body. We keep streaming its pose each tick so every
    // client renders the ARC, until the carry latch closes (the land's commit, the clump at rest) ->
    // the entry is dropped.
    bool     flying = false;
    // How far the clump trails the hold point, worst case this carry (cm). The hold is the game's own
    // physics handle, a force-limited spring: a free carry trails by a few centimetres, and a clump
    // pressed against something heavy trails by as much as the player pushes -- which is the point.
    float    maxLagCm = 0.f;
    // The clump's orientation at the grab, in the view's frame. Natively the player's `grabrot`
    // arrow takes the held component's rotation at the grab and turns with the camera, so a hold
    // keeps the thing as it was picked up and carries it round with the look. A puppet's grabrot
    // is inert (it reads zero whatever the puppet does: measured), so the same composition is
    // done here: target rotation = the view now * this.
    coop::puppet_hold::InView inView;
};

std::vector<PuppetHeld> g_held;  // GT-only; per peer at most one carry, and any flights it let go before

}  // namespace

void NotePuppetHeld(coop::element::ElementId eid, uint8_t slot, void* clump, const ue_wrap::FRotator& clumpRot) {
    if (eid == 0u || eid == coop::element::kInvalidId || !clump) return;
    const uint32_t e = static_cast<uint32_t>(eid);
    for (auto& h : g_held) {                       // idempotent: a re-register updates in place
        if (h.eid == e) {
            h.slot = slot; h.clump = clump; h.clumpIdx = R::SlotOf(clump); h.flying = false;
            h.inView = coop::puppet_hold::TurnInView(slot, clumpRot);
            UE_LOGI("[PUPPET-DRIVE] re-note eid=%u slot=%u clump=%p", e, slot, clump);
            return;
        }
    }
    PuppetHeld held{e, slot, clump, R::SlotOf(clump), false};
    held.inView = coop::puppet_hold::TurnInView(slot, clumpRot);
    g_held.push_back(held);
    const bool ticking = coop::puppet_hold::StartHandle(slot);
    UE_LOGI("[PUPPET-DRIVE] NOTE eid=%u slot=%u clump=%p ticking=%d -- the host advances the "
            "puppet's handle target each tick (the puppet's own tick, which does it natively, is off)",
            e, slot, clump, ticking ? 1 : 0);
}

void NoteLetGo(coop::element::ElementId eid) {
    const uint32_t e = static_cast<uint32_t>(eid);
    for (auto& h : g_held) {
        if (h.eid == e) {
            h.flying = true;   // stop feeding the handle; keep streaming the free body until the latch closes
            UE_LOGI("[PUPPET-DRIVE] LET GO eid=%u slot=%u -- hand-drive OFF, flight pose stream ON "
                    "(physics owns the arc; the land or the rest ends it)", e, h.slot);
            return;
        }
    }
}

void Tick(coop::net::Session& s) {
    static thread_local int sTick = 0;
    ++sTick;
    for (auto it = g_held.begin(); it != g_held.end(); ) {
        const coop::element::ElementId E = static_cast<coop::element::ElementId>(it->eid);
        // Guard 1 (FIRST): the carry latch closed (TickCarry ran BEFORE this in TickGameplay) = the
        // land's commit, the let-go clump came to rest as a clump, or the clump ended with no land
        // (trash_channel closes the carry, and its hold, at the end of play). In each case nothing is
        // left to stream, and nothing to release.
        if (!coop::trash_channel::IsCarrying(E)) {
            UE_LOGI("[PUPPET-DRIVE] eid=%u slot=%u -- carry latch closed (landed, at rest, or ended) -> drive OFF", it->eid, it->slot);
            it = g_held.erase(it);
            continue;
        }
        // Guard 2: the clump still live? (cross-tick cached pointer -> IsLiveAt, never bare IsLive.) The
        // re-pile DESTROYS the clump (K2_DestroyActor(self)) while a land-settle is pending (g_carry still
        // open for kLandSettleTicks) -- that is a LANDING, NOT a lost clump: erase WITHOUT releasing so the
        // settle can COMMIT the ToPile. Only a clump gone with NO pending settle is a genuine loss: release
        // the hold there so the eid is re-grabbable, or g_heldBy strands it un-grabbable.
        if (!R::IsLiveAt(it->clump, it->clumpIdx)) {
            // This row's clump is gone; the ENTITY may not be. A broom or a hand that took the pile
            // a throw landed as, in the very tick its land committed, re-opens E's carry on a new
            // clump (the latch reads open again, so guard 1 passes): a release here would retire a
            // live entity everywhere. The row is simply stale.
            void* now = coop::trash_channel::LiveActorOf(E);
            if (now && now != it->clump) {
                UE_LOGI("[PUPPET-DRIVE] eid=%u slot=%u -- this clump is gone and the entity lives on in %p "
                        "-> drive OFF, nothing released", it->eid, it->slot, now);
            } else if (coop::trash_channel::HasPendingSettle(E)) {
                UE_LOGI("[PUPPET-DRIVE] eid=%u slot=%u -- clump consumed by a re-pile (settle pending) -> drive OFF (land commits)",
                        it->eid, it->slot);
            } else {
                UE_LOGI("[PUPPET-DRIVE] eid=%u slot=%u -- clump gone with NO land -> drive OFF + release hold", it->eid, it->slot);
                coop::trash_channel::ReleaseClientHold(s, E);
            }
            it = g_held.erase(it);
            continue;
        }
        // Guard 3 (hand-drive only): can the puppet still hold? With no puppet there is no hand, and
        // a peer that fell holds nothing: the game drops what a fainting player has (mainPlayer:
        // dropGrabObject on the faint), but this clump is in the PUPPET's hand, where the remote
        // player's own drop cannot reach. The clump is a live body in the world: it is let go,
        // never retired, and streams on below like any release.
        coop::RemotePlayer* rp = it->flying ? nullptr : coop::players::Registry::Get().Puppet(it->slot);
        if (!it->flying && (!rp || !rp->valid() || rp->IsRagdollDisplayed())) {
            coop::trash_channel::OnHolderGone(s, E);
            it->flying = true;
        }
        const bool publish = s.TrashCarryPoseTurn(it->eid, /*ahead=*/true) != coop::net::PoseTurn::Wait;
        if (it->flying && !publish) { ++it; continue; }   // a free body between its turns: nothing to read
        // The hold target below needs no clump position; the lag metric and the pose do, and an
        // unreadable clump gives neither this tick.
        ue_wrap::FVector loc{};
        const bool locRead = E::TryGetActorLocation(it->clump, loc);
        if (!it->flying) {
            ue_wrap::FVector hold{};
            if (coop::puppet_hold::Steer(*rp, it->inView, hold) && locRead) {
                const float lx = loc.X - hold.X, ly = loc.Y - hold.Y, lz = loc.Z - hold.Z;
                const float lag = std::sqrt(lx * lx + ly * ly + lz * lz);
                if (lag > it->maxLagCm) it->maxLagCm = lag;
            }
        }
        // STREAM the clump's CURRENT pose (hand pos when carrying, physics pos when flying) to ALL peers so
        // every client renders the carry + the throw arc. Host-authoritative + host-originated (the relay
        // can't echo to the grabber; a client drives only slot 0). eid+ctx keyed -> the receiver's per-eid
        // ActiveDrive interp; ctx is the carry generation (stale-pose guard on the client). A clump a
        // player moved, carried or thrown, goes ahead of the ones a broom set rolling.
        ue_wrap::FRotator rot{};
        if (publish && locRead && E::TryGetActorRotation(it->clump, rot)) {   // unread: no pose this tick
            coop::net::TrashClumpPoseSnapshot snap{};
            snap.eid   = it->eid;
            snap.x = loc.X; snap.y = loc.Y; snap.z = loc.Z;
            snap.pitch = ue_wrap::NormalizeAxis(rot.Pitch);
            snap.yaw   = ue_wrap::NormalizeAxis(rot.Yaw);
            snap.roll  = ue_wrap::NormalizeAxis(rot.Roll);
            snap.ctx   = coop::trash_channel::CtxForEid(E);
            s.PublishTrashCarryPose(snap, /*ahead=*/true);
            if ((sTick % 60) == 0)
                UE_LOGI("[TRASH-CARRY] HOST PUBLISH eid=%u slot=%u %s -> (%.1f,%.1f,%.1f) ctx=%u maxLagCm=%.1f",
                        it->eid, it->slot, it->flying ? "FLIGHT" : "carry", loc.X, loc.Y, loc.Z,
                        static_cast<unsigned>(snap.ctx), it->maxLagCm);
        }
        ++it;
    }
}

void OnTakenOver(coop::element::ElementId eid) {
    const uint32_t e = static_cast<uint32_t>(eid);
    for (auto it = g_held.begin(); it != g_held.end(); ++it) {
        if (it->eid != e) continue;
        // Still in the puppet's hand: its handle lets go and its grabbing_actor clears, or two
        // handles pull one body and the clump's re-pile gate keeps reading the puppet as the holder.
        bool released = false;
        if (!it->flying) {
            coop::RemotePlayer* rp = coop::players::Registry::Get().Puppet(it->slot);
            if (rp && rp->valid()) released = E::ReleaseMainPlayerGrabIfHolding(rp->GetActor(), it->clump);
        }
        UE_LOGI("[PUPPET-DRIVE] eid=%u slot=%u -- taken over by the host's hand or a broom -> drive OFF (the "
                "entity lives on in the taker's clump; puppet handle released=%d)", it->eid, it->slot,
                released ? 1 : 0);
        g_held.erase(it);
        return;
    }
}

void OnDisconnect() {
    g_held.clear();
}

}  // namespace coop::puppet_carry_drive
