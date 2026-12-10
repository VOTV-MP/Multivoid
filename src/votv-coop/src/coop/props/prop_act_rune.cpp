// coop/props/prop_act_rune.cpp -- the rune (family 20) of prop_act's registry: the host runs its grab.
//
// 0.9.0n prop_rune_C (the base of prop_rune_1_C, prop_rune_2_C and their siblings; none declares an `actionOptionIndex` of its
// own): its use is its grab. Any action of its `actionOptionIndex` broadcasts `grabbed`, which an altar or an explosion
// listens for, and runs `setActive(false)`, which hides its two lights; `active` is that look. The grab is one phase and needs
// nothing of the asker's hand, so the host runs it on its own copy for the asker (Apply::HostRun): the altar's listener is the
// host's, and so the only copy that answers. The state (the `active` byte) is the family's state kind 9: the host's POST on
// `setActive` tells it, and a copy takes it through its own `setActive`. The BP checks no `active` before the broadcast, so the
// judge reads reach alone.
// Prior art for the shape: Ghezra/Multivoid's prop verb lane (#314), adopted into prop_act.

#include "coop/element/element.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_request.h"
#include "coop/props/prop_act_run.h"
#include "coop/props/prop_act_state.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <cstdint>
#include <optional>

namespace coop::prop_act_rune {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace EL = coop::element;
namespace sg = ue_wrap::script_gate;
namespace RQ = coop::prop_act_request;
namespace RU = coop::prop_act_run;
namespace PF = coop::prop_act_families;
using coop::prop_act_host::Tally;

UE_FACT_FN(kRowAction, "prop_act_rune", L"prop_rune_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowSetActive, "prop_act_rune", L"prop_rune_C", L"setActive", Declared);
constexpr int kTagAction = 0x50524E01, kTagSetActive = 0x50524E02;   // "PRN" 1 and 2

constexpr const wchar_t* kClasses[] = {L"prop_rune_C", nullptr};
constexpr uint8_t kRuneKind = 9;
constexpr uint8_t kActGrab = 4;       // the game's interaction action the use key ends in
constexpr float kReachUU = 400.0f;    // the rune's own reach beyond its bounds
constexpr const char* kDead = "a client's grab of a rune runs on its own copy only, unasked, and the host's altar never hears it";
constexpr const char* kSetActiveDead = "the host's rune goes dark and no client's copy is told";

R::BoolOffset s_active(L"active");

bool ReadActive(void* o, bool& on) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!o || !s_active.Of(o, off, mask)) return false;
    on = (*(static_cast<const uint8_t*>(o) + off) & mask) != 0;
    return true;
}

// ---- the state ----

bool Read(void* prop, uint8_t* buf, uint8_t& len) {
    bool on = false;
    if (!ReadActive(prop, on)) return false;
    buf[0] = on ? 1 : 0;
    len = 1;
    return true;
}

// CLIENT: the host's level onto this copy, through the rune's own `setActive`, which shows or hides its lights. A joiner's is the
// same: the rune has no transition.
bool Write(void* prop, const uint8_t* buf, uint8_t len, bool /*join*/) {
    if (len != 1) return false;
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(prop), L"setActive"));
    return f.valid() && f.Set<bool>(L"active", buf[0] != 0) && ue_wrap::Call(prop, f);
}

bool Valid(const uint8_t* buf, uint8_t len) { return len == 1 && buf[0] <= 1; }

// ---- the client's half ----

// CLIENT: any action of a shared rune is its grab: cancelled here and asked of the host, as the chest's verbs are. The red lets it
// run on the copy unasked.
sg::Verdict PreAction(const sg::Call& c) {
    N::Session* const s = RQ::internal::LinkedSession();
    if (!s || s->role() != N::Role::Client || !c.object) return sg::Verdict::Run;
    EL::ElementId eid = EL::kInvalidId;
    if (!PF::SharedTarget(c.object, EL::ElementType::Prop, eid)) return sg::Verdict::Run;   // a copy the host does not own is the game's
    if (RU::PreOff()) return sg::Verdict::Run;
    RQ::Pending p;
    p.eid = eid;
    p.row = RQ::kFamily;
    p.target.Set(c.object);
    RQ::Ask(p, N::PropActFamily::Rune);
    return sg::Verdict::Cancel;
}

// HOST: the rune went dark, whoever grabbed it: the state is told when it moved.
void PostChanged(const sg::Call& c) {
    N::Session* const s = RQ::internal::LinkedSession();
    if (s && s->role() == N::Role::Host && c.object) coop::prop_act_state::Changed(c.object);
}

// ---- the host's half ----

// The grab carries nothing: its verb is all zero.
std::optional<Tally> Judge(N::Session&, uint8_t, const N::PropActRequestPayload& req, void*) {
    for (const char b : req.verb)
        if (b != 0) return Tally::FitFamilyArg;
    return std::nullopt;
}

// The grab on the host's copy, as the asker's press would have run it: the game's own action with the asker's puppet as its
// player, whose body broadcasts `grabbed` and sets the rune inactive.
bool ApplyHostRun(N::Session&, uint8_t slot, const N::PropActRequestPayload&, void* rune) {
    if (!RU::RunAction(rune, kActGrab, RU::BodyOf(slot))) return false;
    UE_LOGI("prop_act: slot %u's grab of a rune ran on the host", static_cast<unsigned>(slot));
    coop::prop_act_state::Changed(rune);
    return true;
}

// ---- the registry's entry ----

const PF::WatchDef kWatches[] = {{kRowAction, kTagAction, &PreAction, "rune grab", kDead, nullptr},
                                 {kRowSetActive, kTagSetActive, nullptr, "rune dark", kSetActiveDead, &PostChanged}};

const PF::Family kFamily = {
    .id = static_cast<uint8_t>(N::PropActFamily::Rune),
    .name = "rune",
    .target = EL::ElementType::Prop,
    .apply = PF::Apply::HostRun,
    .watches = kWatches,
    .watchCount = 2,
    .judge = &Judge,
    .applyHostRun = &ApplyHostRun,
    .reachUU = kReachUU,
    .stateKind = kRuneKind,
    .stateClasses = kClasses,
    .read = &Read,
    .write = &Write,
    .valid = &Valid,
};
const PF::Registrar kRegister(kFamily);

}  // namespace
}  // namespace coop::prop_act_rune
