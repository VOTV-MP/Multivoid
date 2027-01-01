// coop/props/prop_act_halloween.cpp -- a guest's take of a Halloween pumpkin, a family of prop_act's registry.
//
// 0.9.0n halloweenPumpkin_C::actionOptionIndex, whatever the action, runs the gamemode's halloweenMaster->addPumpkin and
// destroys the pumpkin; it reads no player. The pumpkins are the host's (the world-actor lane), so a guest's take is asked
// of the host, which runs the pumpkin's own act with the asker's body: the take is counted once, on the host
// (coop/world/halloween_sync tells every player), and the pumpkin ends for all. The act runs at the grant and not inside
// the asker's feedback scope, since the count itself carries the hint and the laugh to every player.

#include "coop/element/element.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_judge.h"
#include "coop/props/prop_act_request.h"

#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/facts/function_row.h"

#include <optional>

namespace coop::prop_act_halloween {
namespace {

namespace N  = coop::net;
namespace EL = coop::element;
namespace sg = ue_wrap::script_gate;
namespace RQ = coop::prop_act_request;
namespace PF = coop::prop_act_families;
using coop::prop_act_host::Tally;

UE_FACT_FN(kRowTake, "prop_act_halloween", L"halloweenPumpkin_C", L"actionOptionIndex", Declared);
constexpr int kTagTake = 0x48504B31;  // 'HPK1'
constexpr const wchar_t* kTargets[] = {L"halloweenPumpkin_C", nullptr};
constexpr N::IntentBudget kBudget = {3.0f, 2.0f};  // a hand's pace

sg::Verdict PreTake(const sg::Call& c) {
    N::Session* const s = RQ::internal::LinkedSession();
    // The host's own take runs, and so does the grant's run of the pumpkin below: the pumpkin is held for the asker only
    // while that run lasts, so there is no other client's hold for the host's take to meet.
    if (!s || s->role() == N::Role::Host) return sg::Verdict::Run;
    EL::ElementId eid = EL::kInvalidId;
    if (!PF::SharedTarget(c.object, EL::ElementType::WorldActor, eid)) return sg::Verdict::Run;
    RQ::Pending p;
    p.eid = eid;
    p.row = RQ::kFamily;
    p.target.Set(c.object);
    RQ::Ask(p, N::PropActFamily::HalloweenPumpkin);
    return sg::Verdict::Cancel;
}

std::optional<Tally> Judge(N::Session&, uint8_t slot, const N::PropActRequestPayload& req, void*) {
    if (!coop::prop_act_judge::TakeBudget(req.family, slot)) return Tally::FitFamilyBudget;
    return std::nullopt;
}

bool ApplyTake(uint8_t slot, void* pumpkin) {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(slot);
    void* const body = rp && rp->valid() ? rp->GetActor() : nullptr;
    const bool ran = body && ue_wrap::prop_use::CallActionOptionIndex(pumpkin, body, nullptr, {}, 0, nullptr);
    UE_LOGI("prop_act: slot %u took a Halloween pumpkin (ran=%d)", static_cast<unsigned>(slot), ran ? 1 : 0);
    return ran;
}

const PF::WatchDef kWatches[] = {{kRowTake, kTagTake, &PreTake, "pumpkin take",
                                  "a client's take of a Halloween pumpkin counts on its own machine only"}};

const PF::Family kFamily = {
    .id = static_cast<uint8_t>(N::PropActFamily::HalloweenPumpkin),
    .name = "halloween pumpkin",
    .target = EL::ElementType::WorldActor,
    .apply = PF::Apply::AtGrant,
    .watches = kWatches,
    .watchCount = sizeof(kWatches) / sizeof(kWatches[0]),
    .judge = &Judge,
    .applyAtGrant = &ApplyTake,
    .budget = kBudget,
    .serveBudget = kBudget,
    .targetClasses = kTargets,
    .ignoresHold = true,  // a pumpkin is not carried; a hold on it moves nothing of the take
};
const PF::Registrar kRegister(kFamily);

}  // namespace
}  // namespace coop::prop_act_halloween
