// coop/dev/end_drill_settle.cpp -- see coop/dev/end_drill.h: the host's leg on a pile that ends inside its land settle.
// A rain clump the guest holds falls with its carry open; in the tick its land begins to settle, the pile is destroyed.
// No to-pile may follow the destroy: the guest must hold nothing for the id once the settle is over.

#include "end_drill_detail.h"  // co-located private header (src tree, not include/)

#include "coop/props/trash_channel.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"

namespace coop::dev::end_drill::detail {
namespace {

namespace E  = ue_wrap::engine;
namespace TC = coop::trash_channel;

ue_wrap::CachedObjRef g_rain;

}  // namespace

void ResetSettle() { g_rain.Reset(); }

bool SettleTick(Leg& leg) {
    Word w{};
    uint32_t v = 0;
    switch (leg.step) {
    case 0:
        if (!g_rain.Get()) g_rain.Set(SpawnRain());
        if (!g_rain.Get()) {
            Invalid("the flesh rain did not spawn");
            return false;
        }
        Step(leg, 1, "a falling clump with its carry open");
        return false;
    case 1: {
        uint32_t eid = 0;
        if (!PickClump(/*carried=*/true, eid)) return false;
        leg.eid = eid;
        Send(Word::kClumpMade, eid);
        Step(leg, 2, "the guest's copy of the clump");
        return false;
    }
    case 2:
        if (!TC::IsCarrying(leg.eid) || TC::HasPendingSettle(leg.eid))
            Remake(leg, "the clump landed before the guest held it");
        else if (NextWord(w, v) && w == Word::kStands && v == leg.eid) Step(leg, 3, "the clump's land");
        return false;
    case 3: {
        if (!TC::HasPendingSettle(leg.eid)) {
            if (!TC::IsCarrying(leg.eid)) Remake(leg, "the clump's carry closed with no land");
            return false;
        }
        void* const pile = TC::LiveActorOf(leg.eid);
        if (!pile || !ue_wrap::prop::IsChipPile(pile)) return false;
        if (!E::DestroyActor(pile)) {
            Invalid("the landing pile could not be destroyed");
            return false;
        }
        Step(leg, 4, "the end of the settle");
        return false;
    }
    case 4:
        if (TC::HasPendingSettle(leg.eid)) return false;
        Send(Word::kClumpJudge, leg.eid);
        Step(leg, 5, "the guest's judgement");
        return false;
    case 5:
        if (!NextWord(w, v) || w != Word::kResult) return false;
        if (v & kPileAfterBit) Fail("a to-pile followed the destroy of eid %u", leg.eid);
        else if (v & kStandsBit)
            Fail("the guest holds a copy for eid %u, whose pile ended inside its land settle", leg.eid);
        return !Ended();
    default:
        return false;
    }
}

}  // namespace coop::dev::end_drill::detail
