// coop/props/prop_act_chest.cpp -- the treasure chest (family 12) of prop_act's registry: the host runs its open and its gold.
//
// 0.9.0n prop_treasureChest_C: its sphere's begin overlap with a prop_treasureKey_C destroys the key, sets `hasKey` and runs upd;
// actionOptionIndex action 4 opens it (`open()`: `opened`, its sound and lid timeline) when it has the key and is shut, action 7
// clears `hasGold`, runs upd and adds 5000 points with a hint; upd shows the gold and the key, and breaks the lid's constraint once
// `opened`. Both verbs are one-phase and need nothing of the asker's hand, so the host runs them on its own copy for the asker
// (Apply::HostRun), the game's own hint and sounds going to the asker through the feedback scope the engine opens. The chest's
// state (key, open, gold) is the family's state kind 1: every peer's copy takes it from the host (coop/props/prop_act_state).
// Prior art for the shape: Ghezra/Multivoid's prop verb lane (#311), adopted into prop_act.

#include "coop/element/element.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_request.h"
#include "coop/props/prop_act_state.h"
#include "coop/props/prop_record_claims.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/economy.h"
#include "ue_wrap/world/votv_lib.h"

#include <cstdint>
#include <optional>

namespace coop::prop_act_chest {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace EL = coop::element;
namespace sg = ue_wrap::script_gate;
namespace RQ = coop::prop_act_request;
namespace PF = coop::prop_act_families;
using coop::prop_act_host::Tally;

UE_FACT_FN(kRowAction, "prop_act_chest", L"prop_treasureChest_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowKey, "prop_act_chest", L"prop_treasureChest_C",
           L"BndEvt__prop_treasureChest_Sphere_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
// The lid timeline's finish: the BP's `op__FinishedFunc` (entry 999 of its graph) sets `hasGold`, a change no verb makes.
UE_FACT_FN(kRowFinished, "prop_act_chest", L"prop_treasureChest_C", L"op__FinishedFunc", Declared);
constexpr int kTagAction = 0x50434801, kTagKey = 0x50434802, kTagFinished = 0x50434803;   // "PCH" 1, 2 and 3

constexpr const wchar_t* kChest = L"prop_treasureChest_C";
constexpr const wchar_t* kClasses[] = {kChest, nullptr};
constexpr uint8_t kOpOpen = 1, kOpGold = 2;    // the request's op, in verb[0]
constexpr uint8_t kActOpen = 4, kActGold = 7;  // the game's interaction actions
constexpr uint8_t kStateKey = 1, kStateOpen = 2, kStateGold = 4;
constexpr int32_t kGoldPoints = 5000;
constexpr const char* kDead = "a client's open or gold of a treasure chest runs on its own copy only, unasked, and the copies diverge";
constexpr const char* kKeyDead = "a treasure chest's copy on a client takes a key's touch itself and destroys the host's key";
constexpr const char* kFinishedDead = "the host's treasure chest gets its gold when its lid ends and no client is told";

R::BoolOffset s_hasKey(L"hasKey"), s_opened(L"opened"), s_hasGold(L"hasGold");

bool FlagOf(void* o, R::BoolOffset& f, bool& on) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!o || !f.Of(o, off, mask)) return false;
    on = (*(static_cast<const uint8_t*>(o) + off) & mask) != 0;
    return true;
}
bool ReadFlag(void* o, R::BoolOffset& f) {
    bool on = false;
    return FlagOf(o, f, on) && on;
}
void WriteFlag(void* o, R::BoolOffset& f, bool on) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!o || !f.Of(o, off, mask)) return;
    uint8_t& b = *(static_cast<uint8_t*>(o) + off);
    b = on ? static_cast<uint8_t>(b | mask) : static_cast<uint8_t>(b & ~mask);
}

bool CallNamed(void* o, const wchar_t* fn) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(o), fn));
    return f.valid() && ue_wrap::Call(o, f);
}

bool RunAction(void* o, uint8_t action, void* player) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(o), L"actionOptionIndex"));
    if (!f.valid()) return false;
    f.Set<void*>(L"player", player);
    f.Set<uint8_t>(L"action", action);
    return ue_wrap::Call(o, f);
}

// The sender's body on the host, or null: the player the game's own action reads is its puppet.
void* BodyOf(uint8_t slot) {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(slot);
    return rp && rp->valid() ? rp->GetActor() : nullptr;
}

bool PreOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_act_hostrun_pre_off);
    return s;
}

bool VerbOnlyOp(const char (&verb)[N::kPropActVerbBytes]) {
    for (size_t i = 1; i < sizeof(verb); ++i)
        if (verb[i] != 0) return false;
    return true;
}

uint8_t ActionOf(const sg::Call& c) {
    static R::ParamOffset s_action(L"action");
    const int32_t off = c.function && c.locals ? s_action.Of(c.function) : -1;
    return off >= 0 ? c.locals[off] : 0xFF;
}

// ---- the state ----

// The state is one byte: the key, open and gold bits.
bool Read(void* prop, uint8_t* buf, uint8_t& len) {
    bool key = false, open = false, gold = false;
    if (!FlagOf(prop, s_hasKey, key) || !FlagOf(prop, s_opened, open) || !FlagOf(prop, s_hasGold, gold)) return false;
    buf[0] = static_cast<uint8_t>((key ? kStateKey : 0) | (open ? kStateOpen : 0) | (gold ? kStateGold : 0));
    len = 1;
    return true;
}

// CLIENT: the host's state onto this copy. A live open runs the game's own `open()`, its sound and lid timeline; a joiner's open
// chest IS open (the load's model): `opened` written and upd breaks the lid's constraint, with no transition played.
bool Write(void* prop, const uint8_t* buf, uint8_t len, bool join) {
    if (len != 1) return false;
    const uint8_t flags = buf[0];
    WriteFlag(prop, s_hasKey, (flags & kStateKey) != 0);
    WriteFlag(prop, s_hasGold, (flags & kStateGold) != 0);
    const bool open = (flags & kStateOpen) != 0;
    if (join) WriteFlag(prop, s_opened, open);
    else if (open && !ReadFlag(prop, s_opened)) CallNamed(prop, L"open");
    CallNamed(prop, L"upd");
    return true;
}

bool Valid(const uint8_t* buf, uint8_t len) { return len == 1 && buf[0] <= (kStateKey | kStateOpen | kStateGold); }

// ---- the client's half ----

sg::Verdict PreAction(const sg::Call& c) {
    N::Session* const s = RQ::internal::LinkedSession();
    if (!s || s->role() != N::Role::Client || !c.object) return sg::Verdict::Run;
    EL::ElementId eid = EL::kInvalidId;
    if (!PF::SharedTarget(c.object, EL::ElementType::Prop, eid)) return sg::Verdict::Run;   // a copy the host does not own is the game's
    const uint8_t action = ActionOf(c);
    uint8_t op = 0;
    if (action == kActOpen && ReadFlag(c.object, s_hasKey) && !ReadFlag(c.object, s_opened)) op = kOpOpen;
    else if (action == kActGold && ReadFlag(c.object, s_hasGold)) op = kOpGold;
    if (op == 0 || PreOff()) return sg::Verdict::Run;   // the game's own refusal runs; the red lets the verb run here, unasked
    RQ::Pending p;
    p.eid = eid;
    p.row = RQ::kFamily;
    p.target.Set(c.object);
    p.verb[0] = static_cast<char>(op);
    RQ::Ask(p, N::PropActFamily::Chest);
    return sg::Verdict::Cancel;
}

// The key's touch is the host's alone: a client's copy would destroy the host's key prop and set its own `hasKey`.
sg::Verdict PreKey(const sg::Call&) {
    N::Session* const s = RQ::internal::LinkedSession();
    return s && s->role() == N::Role::Client ? sg::Verdict::Cancel : sg::Verdict::Run;
}

// HOST: the body ran, whoever pressed (a press, a key's touch, the lid timeline's end): the state is told when it moved.
void PostChanged(const sg::Call& c) {
    N::Session* const s = RQ::internal::LinkedSession();
    if (s && s->role() == N::Role::Host && c.object) coop::prop_act_state::Changed(c.object);
}

// ---- the host's half ----

std::optional<Tally> Judge(N::Session&, uint8_t, const N::PropActRequestPayload& req, void* chest) {
    const uint8_t op = static_cast<uint8_t>(req.verb[0]);
    if ((op != kOpOpen && op != kOpGold) || !VerbOnlyOp(req.verb)) return Tally::FitFamilyArg;
    bool key = false, open = false, gold = false;
    if (!FlagOf(chest, s_hasKey, key) || !FlagOf(chest, s_opened, open) || !FlagOf(chest, s_hasGold, gold))
        return Tally::FitFamilyUnread;
    if (op == kOpOpen ? !(key && !open) : !gold) return Tally::FitFamilyRule;
    return std::nullopt;
}

// The verb on the host's copy, as the asker's press would have run it. The game's own open runs as an action of the asker's
// puppet; the gold is the BP's action 7 written out: the flag cleared, upd, the points of the shared balance (the host's) and the
// hint (the asker's, through the scope the caller holds).
bool ApplyHostRun(N::Session&, uint8_t slot, const N::PropActRequestPayload& req, void* chest) {
    const uint8_t op = static_cast<uint8_t>(req.verb[0]);
    if (op == kOpOpen) {
        if (!RunAction(chest, kActOpen, BodyOf(slot)) || !ReadFlag(chest, s_opened)) return false;
    } else {
        if (!ue_wrap::economy::AddPoints(kGoldPoints)) return false;
        WriteFlag(chest, s_hasGold, false);
        CallNamed(chest, L"upd");
        ue_wrap::votv_lib::AddHint(L"+5000 points", 0, chest);
    }
    UE_LOGI("prop_act: slot %u's %s of a treasure chest ran on the host", static_cast<unsigned>(slot), op == kOpOpen ? "open" : "gold");
    coop::prop_act_state::Changed(chest);
    return true;
}

// The fields the chest's state owns of its save record, on every peer: its own record level (1) holds hasGold, hasKey and opened
// at bools[1][0..2]. The state kind is the only writer of them (a record that births a copy leaves the class default).
void Install() {
    using ue_wrap::save_record::RecordGroup;
    coop::prop_record_claims::DeclareFieldsOwnedElsewhere(kChest, {{RecordGroup::Bools, 1, 0, 3}},
                                                          coop::prop_record_claims::KeepScope::EveryPeer);
}

// ---- the registry's entry ----

const PF::WatchDef kWatches[] = {{kRowAction, kTagAction, &PreAction, "open or gold", kDead, &PostChanged},
                                 {kRowKey, kTagKey, &PreKey, "key touch", kKeyDead, &PostChanged},
                                 {kRowFinished, kTagFinished, nullptr, "lid end", kFinishedDead, &PostChanged}};

const PF::Family kFamily = {
    .id = static_cast<uint8_t>(N::PropActFamily::Chest),
    .name = "treasure chest",
    .target = EL::ElementType::Prop,
    .apply = PF::Apply::HostRun,
    .watches = kWatches,
    .watchCount = 3,
    .judge = &Judge,
    .applyHostRun = &ApplyHostRun,
    .stateKind = 1,
    .stateClasses = kClasses,
    .read = &Read,
    .write = &Write,
    .valid = &Valid,
    .install = &Install,
};
const PF::Registrar kRegister(kFamily);

}  // namespace
}  // namespace coop::prop_act_chest
