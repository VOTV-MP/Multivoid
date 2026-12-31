// coop/props/prop_act_hostact.cpp -- the host action family (family 27 of prop_act's registry): a client's action 4 on a world
// prop that makes props and moves a count of its own, run by the host so what it makes and the count are the host's.
//
// 0.9.0n, each one's actionOptionIndex on action 4: a bandage bag replaces itself with its opened bag (lib.replaceProp) and
// spawns a bandage where it stood; a scuba mask with a tank (`fuel` 0 or more) spawns the tank with that fuel and empties itself
// (`fuel` -1); a toilet paper roll spawns a paper sheet and takes one from `sheets`, at none spawning the empty roll and ending
// itself; a brick stack takes one from `bricks`, spawns a `brick` at its socket `a` and puts it in the player's hands
// (pickupObjectDirect), ending itself at none; a bought fishing bait box (prop_ubaitBox_C, its four kinds one class's children)
// spawns four baits of its `type` around itself and ends itself. On a client each made its props on that client alone, its copy's count moved
// alone, and a stack or a mask could give the same brick or tank twice. Now a client's action 4 is cancelled and asked
// (Apply::HostRun): the host runs the prop's own action 4 with the asker's body as its player, or, for the brick stack, counts
// the brick off, spawns it at the socket, ends the stack at none and gives the brick to the asker's hand
// (coop/props/hand_give). The stock family keeps each count (coop/props/prop_act_stock). Ported from
// Ghezra/Multivoid's prop verb lane (#312-#349). Game thread.

#include "prop_act_kit.h"  // co-located private header: the families' ask, the host's run scope, the gamemode's spawn of a row

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/props/hand_give.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_host.h"
#include "coop/props/prop_act_judge.h"
#include "coop/props/prop_act_request.h"
#include "coop/props/prop_act_run.h"
#include "coop/props/prop_act_state.h"

#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/facts/function_row.h"

#include <optional>

namespace coop::prop_act_hostact {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace K  = coop::prop_act_kit;
namespace sg = ue_wrap::script_gate;
namespace RQ = coop::prop_act_request;
namespace PF = coop::prop_act_families;
namespace RU = coop::prop_act_run;
using coop::prop_act_host::Tally;

UE_FACT_FN(kRowBag, "prop_act_hostact", L"prop_bandageBag_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowMask, "prop_act_hostact", L"prop_equipment_scuba_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowRoll, "prop_act_hostact", L"prop_toiletPaperRoll_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowStack, "prop_act_hostact", L"prop_container_brickstack_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowBait, "prop_act_hostact", L"prop_ubaitBox_C", L"actionOptionIndex", Declared);
constexpr int kTagBag = 0x50484130, kTagMask = 0x50484131, kTagRoll = 0x50484132, kTagStack = 0x50484133,
              kTagBait = 0x50484134;   // "PHA0".."PHA4"
constexpr const char* kDead = "a client's action 4 on a bandage bag, scuba mask, toilet roll, brick stack or bait box runs on its copy alone";
constexpr uint8_t kAction = 4;

enum Kind : uint8_t { kBag = 1, kMask = 2, kRoll = 3, kStack = 4, kBait = 5 };
const wchar_t* const kClasses[] = {L"prop_bandageBag_C", L"prop_equipment_scuba_C", L"prop_toiletPaperRoll_C",
                                   L"prop_container_brickstack_C", L"prop_ubaitBox_C", nullptr};
const char* const kWhat[] = {"", "a bandage bag opened", "a scuba mask's tank taken off", "a sheet torn off a toilet roll",
                             "a brick taken off a brick stack", "a bait box opened"};

uint8_t KindOf(void* o) { return static_cast<uint8_t>(K::KindIndex(o, kClasses) + 1); }   // 0: none of the five
// Whether the prop's action 4 gives anything now: a mask with a tank, a roll with sheets, a stack with bricks.
bool Gives(uint8_t kind, void* o) {
    switch (kind) {
    case kMask: { const float* f = K::FloatAt(o, L"fuel"); return f && *f >= 0.f; }
    case kRoll: { const int32_t* n = K::IntAt(o, L"sheets"); return n && *n > 0; }
    case kStack: { const int32_t* n = K::IntAt(o, L"bricks"); return n && *n > 0; }
    default: return kind == kBag || kind == kBait;
    }
}

// ---- the client's half ----

// The drill's red (prop_act_port_ask_off): a client's press is not asked, and its copy runs it alone as before the port.
bool AskOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_act_port_ask_off);
    return s;
}

sg::Verdict PreAction(const sg::Call& c) {
    if (!K::Linked()) return sg::Verdict::Run;
    // The host's own press waits out a client's reservation of the prop; its run of a client's ask is that reservation's.
    if (K::IsHost()) return K::InHostRun() ? sg::Verdict::Run : RQ::internal::HostPre(c.object);
    if (RQ::internal::ReplayInProgress()) return sg::Verdict::Cancel;
    if (K::ActionOf(c) != kAction || AskOff()) return sg::Verdict::Run;
    const uint8_t kind = KindOf(c.object);
    // Nothing to give: the game's own verb does nothing (or shows its hint) and runs.
    if (!kind || !Gives(kind, c.object)) return sg::Verdict::Run;
    // A copy the host does not own is the game's own; a shared one never runs the body here, whatever the ask came to.
    EL::ElementId eid = EL::kInvalidId;
    if (!PF::SharedTarget(c.object, EL::ElementType::Prop, eid)) return sg::Verdict::Run;
    const bool ok = K::Ask(c.object, EL::ElementType::Prop, N::PropActFamily::HostAction, kind);
    UE_LOGI("prop_act_hostact: CLIENT %s of eid %u asked of the host (ok=%d)", kWhat[kind], static_cast<unsigned>(eid), ok ? 1 : 0);
    return sg::Verdict::Cancel;
}

// ---- the host's half ----

std::optional<Tally> Judge(N::Session&, uint8_t slot, const N::PropActRequestPayload& req, void* target) {
    const uint8_t kind = static_cast<uint8_t>(req.verb[0]);
    if (kind < kBag || kind > kBait || !K::ZeroFrom(req.verb, 1) || KindOf(target) != kind) return Tally::FitFamilyArg;
    if (!Gives(kind, target)) return Tally::FitFamilyRule;
    if (!coop::prop_act_judge::TakeBudget(static_cast<uint8_t>(N::PropActFamily::HostAction), slot)) return Tally::FitFamilyBudget;
    return std::nullopt;
}

bool ApplyHostRun(N::Session&, uint8_t slot, const N::PropActRequestPayload&, void* target) {
    const uint8_t kind = KindOf(target);
    if (!kind || !Gives(kind, target)) return false;
    bool ok = false;
    if (kind == kStack) {
        int32_t* const bricks = K::IntAt(target, L"bricks");
        void* const socket = K::Comp(target, L"a");
        ue_wrap::FVector at{};
        if (!socket || !E::TryGetComponentLocation(socket, at)) E::TryGetActorLocation(target, at);
        void* const brick = K::SpawnRow(L"brick", at);
        ok = brick != nullptr;
        if (ok) --*bricks;
        if (ok) coop::prop_act_state::Changed(target);   // no body of the stack's ran to tell it
        if (ok) coop::hand_give::Give(slot, brick);      // the game's own action puts it in the taker's hands
        if (ok && *bricks <= 0) E::DestroyActor(target);
    } else {
        const K::HostRunScope running;
        ok = ue_wrap::prop_use::CallActionOptionIndex(target, RU::BodyOf(slot), nullptr, {}, kAction, nullptr);
    }
    UE_LOGI("prop_act_hostact: HOST slot %u's %s ran (ok=%d)", static_cast<unsigned>(slot), kWhat[kind], ok ? 1 : 0);
    return ok;
}

// ---- the registry's entry ----

const PF::WatchDef kWatches[] = {{kRowBag, kTagBag, &PreAction, "a bandage bag opened", kDead},
                                 {kRowMask, kTagMask, &PreAction, "a scuba mask's tank taken off", kDead},
                                 {kRowRoll, kTagRoll, &PreAction, "a sheet torn off a toilet roll", kDead},
                                 {kRowStack, kTagStack, &PreAction, "a brick taken off a stack", kDead},
                                 {kRowBait, kTagBait, &PreAction, "a bait box opened", kDead}};
const PF::Family kFamily = {
    .id = static_cast<uint8_t>(N::PropActFamily::HostAction),
    .name = "host action",
    .target = EL::ElementType::Prop,
    .apply = PF::Apply::HostRun,
    .watches = kWatches,
    .watchCount = sizeof(kWatches) / sizeof(kWatches[0]),
    .judge = &Judge,
    .budget = {4.0f, 2.0f},
    .applyHostRun = &ApplyHostRun,
    .reachUU = 400.0f,   // a press at the use trace's length past the prop's bounds
    .onReply = &K::OnReply,
};
const PF::Registrar kRegister(kFamily);

}  // namespace
}  // namespace coop::prop_act_hostact
