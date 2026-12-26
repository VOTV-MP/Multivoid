// coop/dev/end_drill_owned.cpp -- see coop/dev/end_drill.h: the host's side of the legs of the two lanes a peer owns its
// own things in. The host's eye, the guest's eye, the guest's hook and the guest ending its own copy of the host's eye.

#include "end_drill_detail.h"  // co-located private header (src tree, not include/)

#include "coop/creatures/owner_entity_sync.h"
#include "coop/dev/end_red.h"
#include "coop/dev/set_clock.h"
#include "coop/items/hook_sync.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_element_tracker.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"

namespace coop::dev::end_drill::detail {
namespace {

namespace E  = ue_wrap::engine;
namespace ER = coop::dev::end_red;
namespace HD = coop::hook_sync::dev;
namespace OD = coop::owner_entity_sync::dev;

constexpr int kGuest = 1;

// The eyes end themselves by day, so they are made at night.
bool Night() {
    if (coop::dev::set_clock::ApplyTimeFraction(kNight)) return true;
    Invalid("the clock could not be set to night");
    return false;
}

// Step 0 of a leg with a host's eye: at night, far behind the host.
void MakeEye(Leg& leg) {
    void* const me = Me();
    if (!me || !Night()) return;
    void* const eye = SpawnEye(me);
    if (!eye) return Invalid("the host's eye did not spawn");
    Take(leg, eye);
    Step(leg, 1, "the eye's row");
}

// Step 1 of the same: its number, told to the guest.
void TellEye(Leg& leg) {
    leg.seq = OD::OwnedSeq(leg.raw);
    if (!leg.seq) return;
    Send(Word::kEyerMade, leg.seq);
    Step(leg, 2, "the guest's copy of the eye");
}

void DestroyMade(Leg& leg) {
    if (void* const a = leg.actor.Get()) E::DestroyActor(a);
    leg.actor.Reset();
}

}  // namespace

bool EyerHostTick(Leg& leg) {
    Word w{};
    uint32_t v = 0;
    if (leg.step >= 1 && leg.step <= 3 && !leg.actor.Get()) {
        Remake(leg, "the host's eye ended before its leg");
        return false;
    }
    switch (leg.step) {
    case 0: MakeEye(leg); return false;
    case 1: TellEye(leg); return false;
    case 2:
        if (NextWord(w, v) && w == Word::kStands && v == leg.seq) Step(leg, 3, "the end");
        return false;
    case 3:
        Watch(leg.raw);
        if (leg.control) ER::Set(ER::Red::Eyer, leg.raw);
        if (!E::SetActorLifeSpan(leg.raw, kLifeS)) {
            Invalid("the eye could not be ended");
            return false;
        }
        Step(leg, 4, "the eye's end of play");
        return false;
    case 4:
        if (!EndSeen() || OD::OwnedPending(leg.seq)) return false;
        leg.held = OD::OwnedHeld(leg.seq);
        Send(Word::kEyerJudge, leg.seq);
        Step(leg, 5, "the guest's judgement");
        return false;
    case 5: {
        if (!NextWord(w, v) || w != Word::kResult) return false;
        const bool stands = (v & kStandsBit) != 0;
        if (leg.control) {
            if (!stands) Fail("the check is blind: eyer-host (the guest's copy went with the handler muted)");
            else OD::DropOwnedRow(leg.seq);   // the lane's own drop of the row, its destroy told
        } else if (stands) {
            Fail("the guest's copy of the host's eye stands after its end was told");
        } else if (leg.held) {
            Fail("the host still holds the row of its ended eye");
        }
        return !Ended();
    }
    default:
        return false;
    }
}

bool EyerGuestTick(Leg& leg) {
    Word w{};
    uint32_t v = 0;
    if (leg.step == 0) {
        if (!Night()) return false;
        Send(Word::kGuestEyer);
        Step(leg, 1, "the number of the guest's eye");
        return false;
    }
    const bool got = NextWord(w, v);
    if (got && w == Word::kGone) {
        Remake(leg, "the guest's eye ended before its leg");
        return false;
    }
    switch (leg.step) {
    case 1:
        if (got && w == Word::kMade) {
            leg.seq = static_cast<uint16_t>(v);
            Step(leg, 2, "the host's copy of the guest's eye");
        }
        return false;
    case 2:
        if (OD::MirrorActor(kGuest, leg.seq)) {
            Send(Word::kGuestEnd);
            Step(leg, 3, "the guest's end of its eye");
        }
        return false;
    case 3:
        if (!got || w != Word::kEnded) return false;
        if (OD::MirrorHeld(kGuest, leg.seq)) Fail("the host's copy of the guest's eye stands after its end was told");
        else if (!(v & kRowGoneBit)) Fail("the guest still holds the row of its ended eye");
        return !Ended();
    default:
        return false;
    }
}

bool HookTick(Leg& leg) {
    Word w{};
    uint32_t v = 0;
    if (leg.step == 0) {
        coop::RemotePlayer* const guest = coop::players::Registry::Get().Puppet(kGuest);
        leg.what = "the guest's body";
        ue_wrap::FVector at{};
        if (!guest || !guest->TryGetLocation(at)) return false;
        void* const cup = SpawnCup(ue_wrap::FVector{at.X + 120.f, at.Y, at.Z + 40.f});
        if (!cup) {
            Invalid("the cup for the hook did not spawn");
            return false;
        }
        Take(leg, cup);
        Step(leg, 1, "the cup's element id");
        return false;
    }
    if (leg.step == 1) {
        if (!leg.actor.Get()) {
            Remake(leg, "the cup went before the hook");
            return false;
        }
        const coop::element::ElementId eid = coop::prop_element_tracker::GetPropElementIdForActor(leg.raw);
        if (eid == coop::element::kInvalidId) return false;
        leg.eid = static_cast<uint32_t>(eid);
        Send(Word::kGuestHook, leg.eid | (leg.control ? kControlBit : 0u));
        Step(leg, 2, "the number of the guest's hook");
        return false;
    }
    const bool got = NextWord(w, v);
    if (got && w == Word::kGone) {
        DestroyMade(leg);
        Remake(leg, "the guest's hook ended before its leg");
        return false;
    }
    switch (leg.step) {
    case 2:
        if (got && w == Word::kMade) {
            leg.seq = static_cast<uint16_t>(v);
            Step(leg, 3, "the host's mirror of the hook");
        }
        return false;
    case 3:
        leg.other = HD::MirrorActor(kGuest, leg.seq);
        if (leg.other) {
            Send(Word::kGuestEnd);
            Step(leg, 4, "the guest's end of its hook");
        }
        return false;
    case 4:
        if (!got || w != Word::kEnded) return false;
        if (leg.control) {
            if (!HD::MirrorActor(kGuest, leg.seq)) {
                Fail("the check is blind: hook (the host's mirror went with the handler muted)");
                return false;
            }
            Send(Word::kCleanup);
            Step(leg, 5, "the guest's cleanup");
            return false;
        }
        if (HD::MirrorHeld(kGuest, leg.seq)) Fail("the host's mirror of the guest's hook stands after its end was told");
        else if (HD::ParkHolds(leg.other)) Fail("the park's index still holds the ended mirror");
        else if (!(v & kRowGoneBit)) Fail("the guest still holds the row of its ended hook");
        else DestroyMade(leg);
        return !Ended();
    case 5:
        if (!got || w != Word::kCleaned) return false;
        DestroyMade(leg);
        return true;
    default:
        return false;
    }
}

bool MirrorTick(Leg& leg) {
    Word w{};
    uint32_t v = 0;
    if (leg.step >= 1 && leg.step <= 2 && !leg.actor.Get()) {
        Remake(leg, "the host's eye ended before its leg");
        return false;
    }
    switch (leg.step) {
    case 0: MakeEye(leg); return false;
    case 1: TellEye(leg); return false;
    case 2:
        if (NextWord(w, v) && w == Word::kStands && v == leg.seq) {
            Send(Word::kEndYourCopy, leg.seq);
            Step(leg, 3, "the guest's end of its copy");
        }
        return false;
    case 3:
        if (!NextWord(w, v)) return false;
        if (w == Word::kGone) {
            DestroyMade(leg);
            Remake(leg, "the guest's copy of the eye went before its leg");
            return false;
        }
        if (w != Word::kEnded) return false;
        if (!(v & kRowGoneBit)) Fail("the guest still holds the row of the copy it ended");
        else if (!(v & kMarkGoneBit)) Fail("the ended copy still carries its brain mark on the guest");
        else if (!leg.actor.Get()) {   // the eye's own timer: no word on the lane
            DestroyMade(leg);
            Remake(leg, "the host's eye ended during its leg");
            return false;
        } else if (OD::OwnedSeq(leg.raw) != leg.seq)
            Fail("the host's row of its eye went when the guest ended its copy");
        else DestroyMade(leg);
        return !Ended();
    default:
        return false;
    }
}

}  // namespace coop::dev::end_drill::detail
