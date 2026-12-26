// coop/dev/end_drill_npc.cpp -- see coop/dev/end_drill.h: the host's creature legs. byDestroy false ends the creature by
// its lifespan, which ProcessEvent does not see; true ends it by K2_DestroyActor, whose PRE retires it before the end of
// play is handed out, so the handler's "still ours" test must stop a second EntityDestroy.

#include "end_drill_detail.h"  // co-located private header (src tree, not include/)

#include "coop/creatures/npc_sync.h"
#include "coop/dev/end_red.h"
#include "coop/element/mirror_managers.h"
#include "coop/element/npc.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"

namespace coop::dev::end_drill::detail {
namespace {

namespace E  = ue_wrap::engine;
namespace ER = coop::dev::end_red;

void Judge(Leg& leg, bool byDestroy, uint32_t result) {
    const bool stands = (result & kStandsBit) != 0;
    const uint32_t told = result >> kCountShift;
    if (leg.control) {
        if (byDestroy) {
            if (told != 2)
                Fail("the check is blind: npc-seen (%u EntityDestroy for eid %u with the test off, not two)", told,
                     leg.eid);
            return;
        }
        if (!stands) return Fail("the check is blind: npc (the guest's copy went with the handler muted)");
        coop::npc_sync::SyncDestroyedNpcByEid(leg.eid, leg.raw);   // the lane's own retire of the row
        return;
    }
    if (stands) return Fail("the guest's copy of the creature stands after its end was told");
    if (told != 1) return Fail("the guest received %u EntityDestroy for eid %u, not one", told, leg.eid);
    if (leg.held) Fail("the host still holds the row of creature eid %u", leg.eid);
}

}  // namespace

bool NpcTick(Leg& leg, bool byDestroy) {
    Word w{};
    uint32_t v = 0;
    if (leg.step >= 1 && leg.step <= 3 && !leg.actor.Get()) {
        Remake(leg, "the creature ended before its leg");
        return false;
    }
    switch (leg.step) {
    case 0: {
        void* const me = Me();
        if (!me) return false;
        void* const creature = SpawnCreature(me);
        if (!creature) {
            Invalid("the creature did not spawn");
            return false;
        }
        Take(leg, creature);
        Step(leg, 1, "the creature's element id");
        return false;
    }
    case 1: {
        const coop::element::ElementId eid = coop::npc_sync::GetNpcIdForActor(leg.raw);
        if (eid == coop::element::kInvalidId) return false;
        leg.eid = static_cast<uint32_t>(eid);
        Send(Word::kNpcMade, leg.eid);
        Step(leg, 2, "the guest's copy of the creature");
        return false;
    }
    case 2:
        if (NextWord(w, v) && w == Word::kStands && v == leg.eid) Step(leg, 3, "the end");
        return false;
    case 3:
        Watch(leg.raw);
        if (leg.control) ER::Set(byDestroy ? ER::Red::NpcStillOurs : ER::Red::Npc, leg.raw);
        if (byDestroy ? !E::DestroyActor(leg.raw) : !E::SetActorLifeSpan(leg.raw, kLifeS)) {
            Invalid("the creature could not be ended");
            return false;
        }
        Step(leg, 4, "the creature's end of play");
        return false;
    case 4: {
        if (!EndSeen()) return false;
        coop::element::Npc* const el = coop::element::NpcMirrors().Get(leg.eid);
        leg.held = el && el->GetActor() == leg.raw;
        Send(Word::kNpcJudge, leg.eid);
        Step(leg, 5, "the guest's judgement");
        return false;
    }
    case 5:
        if (!NextWord(w, v) || w != Word::kResult) return false;
        Judge(leg, byDestroy, v);
        return !Ended();
    default:
        return false;
    }
}

}  // namespace coop::dev::end_drill::detail
