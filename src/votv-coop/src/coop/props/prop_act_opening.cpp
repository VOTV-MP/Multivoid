// coop/props/prop_act_opening.cpp -- opening a loose order box and a wrapped burger (family 40 of prop_act's registry): a
// guest's opening is the host's to run.
//
// 0.9.0n: prop_orderBox_C's `player_use` opens the box only with Alt held (graph entry 1958: the items are born, the box
// ends). prop_burger_C's `playerGrabbed` counts the save's "burger" advancement (entry 15) and unwraps into food (entry
// 152); the call that completes the advancement pays the achievement "burgerFinder" and leaves the burger. A guest's call
// is cancelled and asked (Apply::HostRun): the host runs the same graph on its own prop, so what is made reaches every
// player, and counts the advancement in its own save, whoever opened. The achievement belongs to the opener's profile:
// the host's answer says the burger completed it, and the guest progresses it there. A host opens as in single player,
// unless a guest is just taking that very prop. Known limits: the advancement's progress popup shows on the host, whose
// save counts; an opener who leaves before the answer does not get the achievement. MTA judges a use on the server, runs
// it and confirms (CPickup.cpp:379-480); here the use is a key press the server does not see, so the guest asks. Game thread.

#include "prop_act_kit.h"  // co-located private header: the families' ask, a property by name, the host's run scope

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_judge.h"
#include "coop/props/prop_act_lines.h"
#include "coop/props/prop_act_request.h"
#include "coop/session/net_pump.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/profile.h"
#include "ue_wrap/world/votv_lib.h"

#include <cstdint>
#include <optional>
#include <string>

namespace coop::prop_act_opening {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace EL = coop::element;
namespace K  = coop::prop_act_kit;
namespace sg = ue_wrap::script_gate;
namespace RQ = coop::prop_act_request;
namespace PF = coop::prop_act_families;
using coop::prop_act_host::Tally;

UE_FACT_FN(kRowUse, "prop_act_opening", L"prop_orderBox_C", L"player_use", Declared);
UE_FACT_FN(kRowGrabbed, "prop_act_opening", L"prop_burger_C", L"playerGrabbed", Declared);
UE_FACT_FN(kRowBoxGraph, "prop_act_opening", L"prop_orderBox_C", L"ExecuteUbergraph_prop_orderBox", Declared);
UE_FACT_FN(kRowBurgerGraph, "prop_act_opening", L"prop_burger_C", L"ExecuteUbergraph_prop_burger", Declared);
constexpr int kTagUse = 0x504F5001, kTagGrabbed = 0x504F5002;   // "POP" 1 and 2
constexpr const char* kDead = "a guest's opening of an order box or a burger runs on its own copy alone, unasked";

enum Kind : uint8_t { kBox = 1, kBurger = 2 };
constexpr const wchar_t* kClasses[] = {L"prop_orderBox_C", L"prop_burger_C", nullptr};
const char* const kWhat[] = {"", "an order box", "a burger"};
constexpr int32_t kBoxEntry = 1958;      // the items are born and the box ends; nothing from here on reads a player
constexpr int32_t kBurgerEntry = 152;    // the food is born and the burger ends
constexpr float kReachUU = 400.0f;       // a press at the use trace's length past the prop's bounds

uint8_t g_completed[N::kMaxPeers] = {};  // HOST: the answer's detail byte, set by the apply and taken by replyBytes

uint8_t KindOf(void* o) { return static_cast<uint8_t>(K::KindIndex(o, kClasses) + 1); }   // 0: neither

// The drill's red arms (the config row opening_red), read once.
bool Red(const char* arm) {
    static const std::string red = coop::config::ResolveEnum(::coop::config_registry::rows::opening_red);
    return red == arm;
}

// ---- the press ----

sg::Verdict PreOpen(const sg::Call& c, Kind kind) {
    if (!c.object || !K::Linked()) return sg::Verdict::Run;
    // The host's own press waits out a guest's reservation of the prop; its run of a guest's ask is that reservation's.
    if (K::IsHost()) return K::InHostRun() ? sg::Verdict::Run : RQ::internal::HostPre(c.object);
    if (Red("ask")) return sg::Verdict::Run;
    // The box's own body opens only with Alt held: a press without it does nothing there, so there is nothing to ask.
    if (kind == kBox && !Red("alt")) {
        void* const player = K::ObjectParam(c, L"player");
        if (!player || !K::GetBool(player, L"input_alt")) return sg::Verdict::Run;
    }
    EL::ElementId eid = EL::kInvalidId;
    if (!PF::SharedTarget(c.object, EL::ElementType::Prop, eid)) {
        // Once the world is announced, a prop with no element of the host's is this player's own. Before that it may be a
        // shared one not bound yet, and opening it here would make its contents twice.
        if (coop::net_pump::IsInAnnouncedWorld(c.object)) return sg::Verdict::Run;
        coop::prop_act_lines::ShowNotReady();
        return sg::Verdict::Cancel;
    }
    // A second press while the ask is on its way is the player's double press: nothing is sent.
    const auto family = static_cast<uint8_t>(N::PropActFamily::Opening);
    if (!Red("twice") && RQ::NewestWanted(family, static_cast<uint32_t>(eid))) return sg::Verdict::Cancel;
    const bool ok = K::Ask(c.object, EL::ElementType::Prop, N::PropActFamily::Opening, kind);
    UE_LOGI("prop_act_opening: CLIENT %s of eid %u asked of the host (ok=%d)", kWhat[kind], static_cast<unsigned>(eid),
            ok ? 1 : 0);
    return sg::Verdict::Cancel;
}

sg::Verdict PreUse(const sg::Call& c) { return PreOpen(c, kBox); }
sg::Verdict PreGrabbed(const sg::Call& c) { return PreOpen(c, kBurger); }

// The burger that completed the advancement stays, and its opener gets the achievement on its own profile.
void OnReplyBytes(uint32_t eid, const PF::Verb&, bool granted, uint8_t detail, uint8_t) {
    if (!granted || detail != 1 || Red("award")) return;
    const bool ok = ue_wrap::profile::ProgressAchievement(L"burgerFinder", false);
    UE_LOGI("prop_act_opening: CLIENT the burger of eid %u completed the advancement: its achievement progressed here (ok=%d)",
            eid, ok ? 1 : 0);
}

// ---- the host's half ----

std::optional<Tally> Judge(N::Session&, uint8_t slot, const N::PropActRequestPayload& req, void* target) {
    const uint8_t kind = static_cast<uint8_t>(req.verb[0]);
    if ((kind != kBox && kind != kBurger) || !K::ZeroFrom(req.verb, 1) || KindOf(target) != kind) return Tally::FitFamilyArg;
    if (!coop::prop_act_judge::TakeBudget(static_cast<uint8_t>(N::PropActFamily::Opening), slot)) return Tally::FitFamilyBudget;
    return std::nullopt;
}

// The host's run: a burger counts its advancement first, as the game's entry 15 does, and unless that completed it the
// prop's own graph runs, which ends the prop. A prop still there afterwards refuses the ask.
bool ApplyHostRun(N::Session&, uint8_t slot, const N::PropActRequestPayload& req, void* prop) {
    const uint8_t kind = static_cast<uint8_t>(req.verb[0]);
    const K::HostRunScope running;
    bool completed = false;
    if (kind == kBurger && !Red("count")) {
        R::FName name{};
        if (!ue_wrap::votv_lib::ProgressAdvancement(ue_wrap::fname_utils::StringToFName(L"burger"), false, prop, completed, name))
            return false;
    }
    if (!completed) {
        const bool box = kind == kBox;
        const wchar_t* const graph = (box ? kRowBoxGraph : kRowBurgerGraph).Name();
        if (!ue_wrap::CallGraphEntry(prop, graph, box ? kBoxEntry : kBurgerEntry)) return false;
        if (R::IsLive(prop)) {
            UE_LOGW("prop_act_opening: HOST slot %u's opening of %s, eid %u, left it in place -- refused",
                    static_cast<unsigned>(slot), kWhat[kind], static_cast<unsigned>(req.eid));
            return false;
        }
    }
    if (slot < N::kMaxPeers) g_completed[slot] = completed ? 1 : 0;
    UE_LOGI("prop_act_opening: HOST slot %u's opening of %s, eid %u, ran (advancement completed=%d)", static_cast<unsigned>(slot),
            kWhat[kind], static_cast<unsigned>(req.eid), completed ? 1 : 0);
    return true;
}

void ReplyBytes(uint8_t slot, uint8_t& detail, uint8_t&) {
    if (slot >= N::kMaxPeers) return;
    detail = g_completed[slot];
    g_completed[slot] = 0;
}

// ---- the registry's entry ----

const PF::WatchDef kWatches[] = {{kRowUse, kTagUse, &PreUse, "order box opened", kDead},
                                 {kRowGrabbed, kTagGrabbed, &PreGrabbed, "burger unwrapped", kDead}};
const PF::Family kFamily = {
    .id = static_cast<uint8_t>(N::PropActFamily::Opening),
    .name = "opening",
    .target = EL::ElementType::Prop,
    .apply = PF::Apply::HostRun,
    .watches = kWatches,
    .watchCount = sizeof(kWatches) / sizeof(kWatches[0]),
    .judge = &Judge,
    .budget = {4.0f, 2.0f},
    .applyHostRun = &ApplyHostRun,
    .reachUU = kReachUU,
    .targetClasses = kClasses,
    .onReply = &K::OnReply,
    .replyBytes = &ReplyBytes,
    .onReplyBytes = &OnReplyBytes,
};
const PF::Registrar kRegister(kFamily);

}  // namespace
}  // namespace coop::prop_act_opening
