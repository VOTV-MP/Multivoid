// coop/dev/end_drill_prop.cpp -- see coop/dev/end_drill.h: the host's legs on one keyed prop. Ended by its lifespan, it
// must be told by prop_end's handler; ended by the destroy call from a posted task, it must be told once.

#include "end_drill_detail.h"  // co-located private header (src tree, not include/)

#include "coop/dev/end_red.h"
#include "coop/element/mirror_managers.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/props/prop_element_tracker.h"
#include "coop/props/prop_end.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"

namespace coop::dev::end_drill::detail {
namespace {

namespace E  = ue_wrap::engine;
namespace ER = coop::dev::end_red;
namespace PT = coop::prop_element_tracker;

// Steps 0 to 2 of both legs: a prop beside the host, its element id, the guest's copy. True once the end is due.
bool PropReady(Leg& leg) {
    Word w{};
    uint32_t v = 0;
    if (leg.step >= 1 && leg.step <= 3 && !leg.actor.Get()) {
        Remake(leg, "the prop ended before its leg");
        return false;
    }
    switch (leg.step) {
    case 0: {
        void* const me = Me();
        if (!me) return false;
        void* const prop = SpawnCup(Beside(me, 200.f, 0.f, 40.f));
        if (!prop) {
            Invalid("the prop did not spawn");
            return false;
        }
        Take(leg, prop);
        Step(leg, 1, "the prop's element id");
        return false;
    }
    case 1: {
        const coop::element::ElementId eid = PT::GetPropElementIdForActor(leg.raw);
        if (eid == coop::element::kInvalidId) return false;
        leg.eid = static_cast<uint32_t>(eid);
        Send(Word::kPropMade, leg.eid);
        Step(leg, 2, "the guest's copy of the prop");
        return false;
    }
    case 2:
        if (NextWord(w, v) && w == Word::kStands && v == leg.eid) Step(leg, 3, "the end");
        return false;
    default:
        return true;
    }
}

}  // namespace

void TellEnd(uint32_t eid) {
    if (coop::element::Prop* const el = coop::element::PropMirrors().Get(eid))
        PT::RetireDeadLocal(eid, el->GetActor(), el->GetInternalIdx(), el->GetSlotSerial());
    coop::net::PropDestroyPayload gone{};
    gone.elementId = eid;
    Sess()->SendPropDestroy(gone);
}

bool PropTick(Leg& leg) {
    Word w{};
    uint32_t v = 0;
    if (!PropReady(leg)) return false;
    switch (leg.step) {
    case 3:
        Watch(leg.raw);
        if (leg.control) ER::Set(ER::Red::Prop, leg.raw);
        coop::prop_end::dev::WatchEnd(leg.eid);
        if (!E::SetActorLifeSpan(leg.raw, kLifeS)) {
            Invalid("the prop could not be ended");
            return false;
        }
        Step(leg, 4, "the prop's end of play");
        return false;
    case 4:
        if (!EndSeen()) return false;
        // With the handlers muted the scan of dead elements may tell this destroy: the guest's copy would be gone by it.
        if (leg.control && !coop::element::PropMirrors().Get(leg.eid)) {
            Remake(leg, "the scan took the ended prop before its judge");
            return false;
        }
        leg.held = coop::prop_end::dev::WatchedTold() == 1;   // here: the end handler told it, once
        Send(Word::kPropJudge, leg.eid);
        Step(leg, 5, "the guest's judgement");
        return false;
    case 5: {
        if (!NextWord(w, v) || w != Word::kResult) return false;
        const bool stands = (v & kStandsBit) != 0;
        const uint32_t told = v >> kCountShift;
        if (leg.control) {
            if (!stands) Fail("the check is blind: prop (the guest's copy went with the handlers muted)");
            else TellEnd(leg.eid);
        } else if (stands) {
            Fail("the guest's copy of the prop stands after its end was told");
        } else if (told != 1) {
            Fail("the guest received %u PropDestroy for eid %u, not one", told, leg.eid);
        } else if (!leg.held) {
            Fail("the end handler did not tell the end of prop eid %u exactly once", leg.eid);
        }
        return !Ended();
    }
    default:
        return false;
    }
}

bool DestroyCallTick(Leg& leg) {
    Word w{};
    uint32_t v = 0;
    if (!PropReady(leg)) return false;
    switch (leg.step) {
    case 3:
        Watch(leg.raw);
        ue_wrap::game_thread::Post([ref = leg.actor] {
            if (void* const a = ref.Get()) E::DestroyActor(a);
        });
        Step(leg, 4, "the end of the prop the destroy call takes");
        return false;
    case 4:
        if (!EndSeen()) return false;
        Send(Word::kPropJudge, leg.eid);
        Step(leg, 5, "the guest's judgement");
        return false;
    case 5: {
        if (!NextWord(w, v) || w != Word::kResult) return false;
        const uint32_t told = v >> kCountShift;
        if (v & kStandsBit) Fail("the guest's copy of the prop stands after its destroy call");
        else if (told != 1) Fail("the guest received %u PropDestroy for eid %u, not one", told, leg.eid);
        return !Ended();
    }
    default:
        return false;
    }
}

}  // namespace coop::dev::end_drill::detail
