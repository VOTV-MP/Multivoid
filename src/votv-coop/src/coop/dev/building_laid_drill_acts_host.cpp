// coop/dev/building_laid_drill_acts_host.cpp -- the host's steps of the laid pieces drill's act arms (a client's own put, take,
// refused put and forged done, coop/building/building_laid_ask): the piece a take arm takes, and the judgements at the lane's
// own counts. The client's word follows its ask or done on the one ordered stream; the lane takes a chunk on the game thread's
// next pump, so a word is judged a tick after it is first seen. See coop/dev/building_laid_drill.h.

#include "building_laid_drill_detail.h"

#include "coop/building/building_birth.h"
#include "coop/building/building_laid_ask.h"
#include "coop/dev/drill_marker.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/engine/engine.h"

namespace coop::dev::building_laid_drill::detail {

namespace DM = coop::dev::drill_marker;
namespace BA = coop::building_laid_ask;
namespace E  = ue_wrap::engine;

namespace {

enum class HSt { WaitReady, Named, WaitActed, Judge, WaitEnrol, WaitDestroyOp, Finished };
HSt g_h = HSt::WaitReady;
uint64_t g_stepAt = 0;
BA::Counts g_base;
ue_wrap::CachedObjRef g_piece;
uint32_t g_eid = 0, g_destroyedEid = 0;
int g_judgeTicks = 0;

void Go(HSt s) {
    g_h = s;
    g_stepAt = Now();
}

bool Late(const char* why) {
    if (Now() - g_stepAt <= kBoundMs) return false;
    Invalid("%s", why);
    return true;
}

bool IsTake() { return CurrentArm() == Arm::Take || CurrentArm() == Arm::TakeCandle; }
bool IsPut() { return CurrentArm() == Arm::Put || CurrentArm() == Arm::PutCandle || CurrentArm() == Arm::PutLights; }

void OnSent(uint8_t op, uint32_t eid, bool sent) {
    if (op == coop::net::kBuildingStateDestroy && sent) g_destroyedEid = eid;
}

uint32_t EidOf(void* actor) {
    const coop::element::ElementId eid = actor ? coop::element::Registry::Get().EidForActor(actor) : coop::element::kInvalidId;
    return eid == coop::element::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}

// The take arms' piece, in front of the host's player.
bool MakeTaken() {
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    if (!me || !E::TryGetActorLocation(me, at)) return false;
    const ue_wrap::FVector fwd = E::GetActorForwardVector(me);
    void* const p = MakeActor(ClassOf(CurrentArm()), ue_wrap::FVector{at.X + fwd.X * kAheadCm, at.Y + fwd.Y * kAheadCm, at.Z - 60.f});
    g_piece.Set(p);
    return p != nullptr;
}

void Judge(coop::net::Session& s) {
    const BA::Counts c = BA::Read();
    if (CurrentArm() == Arm::Forged) {
        if (c.laid > g_base.laid) return Fail("a forged done laid a piece on the host");
        if (c.refused > g_base.refused) return Pass("the forged done was refused and nothing was laid");
        Late("the forged done never reached the host");
        return;
    }
    if (c.received == g_base.received && c.dones == g_base.dones)
        return Fail("the client's act never reached the host (no ask before its word)");
    if (c.dones == g_base.dones) {
        Late("the client's done never came");
        return;
    }
    if (IsPut()) {
        if (c.laid == g_base.laid)
            return Fail(CurrentArm() == Arm::PutLights ? "the granted string of lights was not laid on the host (%u light(s) added)"
                                                       : "the granted put was not laid on the host (%u)", c.lights - g_base.lights);
        g_piece.Set(BA::dev::LastLaid());
        return Go(HSt::WaitEnrol);
    }
    if (c.taken == g_base.taken) return Fail("the granted take did not end the host's piece");
    return Go(HSt::WaitDestroyOp);
}

}  // namespace

void ActsHostTick(coop::net::Session& s) {
    switch (g_h) {
    case HSt::WaitReady:
        if (!PeerSaid(kReady)) return;
        if (IsTake() && !MakeTaken()) return Invalid("the piece to take was not made");
        return Go(HSt::Named);
    case HSt::Named:
        if (IsTake()) {
            g_eid = EidOf(g_piece.Get());
            if (!g_eid) {
                Late("the piece to take took no building row");
                return;
            }
            DM::Send(s, DM::Tag::kLaid, PieceWord(g_eid, CurrentArm(), 0));
            coop::building_birth::dev::SentHook() = &OnSent;
        }
        g_base = BA::Read();
        DM::Send(s, DM::Tag::kLaid, kGo);
        Fact("the counts are based -- told the client to act");
        return Go(HSt::WaitActed);
    case HSt::WaitActed:
        if (CurrentArm() == Arm::Refused) return;  // the client judges its own item; its verdict ends this peer too
        if (!PeerSaid(kActed)) {
            Late("the client never acted");
            return;
        }
        return Go(HSt::Judge);
    case HSt::Judge:
        if (++g_judgeTicks < 2) return;  // a tick after the word: the chunks before it have been taken
        return Judge(s);
    case HSt::WaitEnrol:
        g_eid = EidOf(g_piece.Get());
        if (!g_eid) {
            Late("the laid piece took no building row");
            return;
        }
        {
            const bool lights = CurrentArm() == Arm::PutLights;
            const int points = lights ? LightPoints(g_piece.Get()) : 0;
            DM::Send(s, DM::Tag::kLaid, PieceWord(g_eid, lights ? Arm::Lights : CurrentArm(), points < 0 ? 0u : static_cast<uint32_t>(points)));
        }
        DM::Send(s, DM::Tag::kLaid, kAllSent);
        Fact("the client's put was laid here as eid %u -- told the client", g_eid);
        return Go(HSt::Finished);
    case HSt::WaitDestroyOp:
        if (g_destroyedEid != g_eid) {
            Late("the lane never sent the taken piece's destroy");
            return;
        }
        DM::Send(s, DM::Tag::kLaid, kGone);
        Fact("the taken piece's destroy op went -- told the client");
        return Go(HSt::Finished);
    case HSt::Finished:
        return;
    }
}

}  // namespace coop::dev::building_laid_drill::detail
