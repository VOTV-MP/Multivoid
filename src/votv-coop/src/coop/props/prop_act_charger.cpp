// coop/props/prop_act_charger.cpp -- the battery charger's slots (family 45 of prop_act's registry); see coop/props/prop_act_charger.h.
//
// 0.9.0n prop_batteryCharger_C: lookAt keeps the slot under the player's eye in `lookingAt`; actionOptionIndex with action 4 runs
// putIn(player). A slot at 0 or more: a prop_batts_acc_C is spawned with that `energy`, handed to putObjectInventory2 (its answer
// unread), the slot set to -1 and `plugged` lowered. An empty one: the player's `holding_actor`, when a prop_batts_acc_C, gives its
// `energy` to the slot and is destroyed and `plugged` raised; anything else gets a hint. upd shows the batteries and the lamps.
// ReceiveTick, on while the mains cord is in, adds dt / 3 / `plugged` to each filled slot below 100. The shape is the butter
// churn's (coop/props/prop_act_churn): the client's word at the commit is MTA's vehicle notify (CGame.cpp:3373-3448).

#include "coop/props/prop_act_charger.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/hand_spend.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_request.h"
#include "coop/props/prop_act_run.h"
#include "coop/props/prop_act_state.h"

#include "ue_wrap/actors/miner.h"   // ReadHold: the player's holding_name and holding_actor
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>

namespace coop::prop_act_charger {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace EL = coop::element;
namespace sg = ue_wrap::script_gate;
namespace RQ = coop::prop_act_request;
namespace PF = coop::prop_act_families;
using coop::prop_act_host::Tally;

UE_FACT_FN(kRowAction, "prop_act_charger", L"prop_batteryCharger_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowTick, "prop_act_charger", L"prop_batteryCharger_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowPocket, "prop_act_charger", L"mainPlayer_C", L"putObjectInventory2", Declared);
constexpr int kTagAction = 0x50424301, kTagTick = 0x50424302, kTagPocket = 0x50424303;   // "PBC" 1..3

constexpr const wchar_t* kClasses[] = {L"prop_batteryCharger_C", nullptr};
constexpr const wchar_t* kAccumulator = L"prop_batts_acc_C";
constexpr uint8_t kActUse = 4;                  // the game's interaction action
constexpr uint8_t kOpPut = 1, kOpTake = 2;      // verb[0]; verb[1] the slot, verb[2..5] a put's charge
constexpr uint8_t kStateKind = 23;
constexpr uint8_t kStateLen = kSlots * sizeof(float);
constexpr float kEmpty = -1.f, kFull = 100.f;
constexpr float kChargeStep = 5.f;              // the charge the change test tells apart; a state carries the exact one
constexpr const char* kActionDead = "a client's use of a battery charger runs on its own copy only, unasked, and the copies diverge";
constexpr const char* kTickDead = "a battery charger's charge is told at its next use, not as it charges";
constexpr const char* kPocketDead = "a granted take cannot tell whether its battery fit the client's inventory";

R::InstanceOffset s_slot[kSlots] = {R::InstanceOffset(L"b1"), R::InstanceOffset(L"b2"), R::InstanceOffset(L"b3"), R::InstanceOffset(L"b4")};
R::InstanceOffset s_plugged(L"plugged");
R::InstanceOffset s_lookingAt(L"lookingAt");
R::InstanceOffset s_energy(L"energy");

bool InRoster(uint8_t slot) { return slot >= 1 && slot < N::kMaxPeers; }

template <class T>
T* FieldOf(void* obj, R::InstanceOffset& offset) {
    const int32_t off = obj ? offset.Of(obj) : -1;
    return off >= 0 ? reinterpret_cast<T*>(static_cast<char*>(obj) + off) : nullptr;
}

bool IsAccumulator(void* actor) {
    void* base = ue_wrap::object_index::ClassByName(kAccumulator);
    void* const cls = actor ? R::ClassOf(actor) : nullptr;
    return base && cls && R::IsDescendantOfAny(cls, &base, 1);
}

float Bounded(float charge) {
    if (!(charge >= 0.f)) return kEmpty;
    return charge < kFull ? charge : kFull;
}

// The slots as given, `plugged` as their count (the tick divides by it), and the batteries and lamps shown by the BP's own upd.
bool WriteSlots(void* charger, const float (&charges)[kSlots]) {
    int32_t* const plugged = FieldOf<int32_t>(charger, s_plugged);
    float* at[kSlots] = {};
    for (int i = 0; i < kSlots; ++i)
        if (!(at[i] = FieldOf<float>(charger, s_slot[i]))) return false;
    if (!plugged) return false;
    int32_t filled = 0;
    for (int i = 0; i < kSlots; ++i) {
        *at[i] = charges[i];
        filled += charges[i] >= 0.f ? 1 : 0;
    }
    *plugged = filled;
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(charger), L"upd"));
    return f.valid() && ue_wrap::Call(charger, f);
}

// ---- the verb's bytes ----

struct Ask {
    uint8_t op = 0;
    uint8_t slot = 0;
    float charge = 0.f;   // a put's
};

void Encode(const Ask& a, PF::Verb& verb) {
    std::memset(verb, 0, sizeof(verb));
    verb[0] = static_cast<char>(a.op);
    verb[1] = static_cast<char>(a.slot);
    if (a.op == kOpPut) std::memcpy(verb + 2, &a.charge, sizeof(a.charge));
}

bool Decode(const PF::Verb& verb, Ask& a) {
    a.op = static_cast<uint8_t>(verb[0]);
    a.slot = static_cast<uint8_t>(verb[1]);
    std::memcpy(&a.charge, verb + 2, sizeof(a.charge));
    if ((a.op != kOpPut && a.op != kOpTake) || a.slot >= kSlots) return false;
    if (!std::isfinite(a.charge) || a.charge < 0.f || a.charge > kFull || (a.op == kOpTake && a.charge != 0.f)) return false;
    for (size_t i = 2 + sizeof(a.charge); i < sizeof(verb); ++i)
        if (verb[i] != 0) return false;
    return true;
}

// ---- the state ----

bool Read(void* charger, uint8_t* buf, uint8_t& len) {
    float charges[kSlots];
    if (!ReadSlots(charger, charges)) return false;
    std::memcpy(buf, charges, kStateLen);
    len = kStateLen;
    return true;
}

bool Valid(const uint8_t* buf, uint8_t len) {
    if (len != kStateLen) return false;
    float charges[kSlots];
    std::memcpy(charges, buf, kStateLen);
    for (const float c : charges)
        if (!std::isfinite(c) || (c != kEmpty && (c < 0.f || c > kFull))) return false;
    return true;
}

bool Write(void* charger, const uint8_t* buf, uint8_t len, bool /*join: the same either way*/) {
    if (len != kStateLen) return false;
    float charges[kSlots];
    std::memcpy(charges, buf, kStateLen);
    return WriteSlots(charger, charges);
}

// An empty slot is 0, a filled one its step of charge above it, so a put, a take, each step and the full mark differ.
uint64_t Signature(const uint8_t* buf, uint8_t) {
    float charges[kSlots];
    std::memcpy(charges, buf, kStateLen);
    uint64_t sig = 0;
    for (const float c : charges) sig = (sig << 8) | (c < 0.f ? 0u : 1u + static_cast<uint32_t>(c / kChargeStep));
    return sig;
}

// ---- the client's half ----

ue_wrap::CachedObjRef g_heldRef;     // the put's accumulator, from its replay to the commit word
bool g_takeRunning = false;
ue_wrap::CachedObjRef g_takeActor;   // the take's accumulator, which the pocket's input names
bool g_takeFit = false;              // whether the pocket took it
uint8_t g_word = 0;

uint8_t ActionOf(const sg::Call& c) {
    static R::ParamOffset s_action(L"action");
    const int32_t off = c.function && c.locals ? s_action.Of(c.function) : -1;
    return off >= 0 ? c.locals[off] : 0xFF;
}

// CLIENT: a press on a slot is cancelled and asked. A press with no accumulator on an empty slot is left to the game, whose hint is
// all it gives. HOST: its own press on a charger reserved for a client is cancelled for the round trip.
sg::Verdict PreAction(const sg::Call& c) {
    N::Session* const s = RQ::internal::LinkedSession();
    if (!s || !c.object || ActionOf(c) != kActUse) return sg::Verdict::Run;
    if (s->role() == N::Role::Host) return RQ::internal::HostPre(c.object);
    if (RQ::internal::ReplayingTarget(c.object)) return sg::Verdict::Run;
    EL::ElementId eid = EL::kInvalidId;
    if (GateOff() || !PF::SharedTarget(c.object, EL::ElementType::Prop, eid)) return sg::Verdict::Run;
    float charges[kSlots];
    const int32_t* const at = FieldOf<int32_t>(c.object, s_lookingAt);
    void* const player = coop::players::Registry::Get().Local();
    // The game's body with no slot under the eye would make an accumulator of nothing.
    if (!player || !at || *at < 0 || *at >= kSlots || !ReadSlots(c.object, charges)) return sg::Verdict::Cancel;
    Ask a;
    a.slot = static_cast<uint8_t>(*at);
    a.op = charges[a.slot] >= 0.f ? kOpTake : kOpPut;
    if (a.op == kOpPut) {
        std::wstring name;
        void* held = nullptr;
        if (!ue_wrap::miner::ReadHold(player, name, held) || !IsAccumulator(held)) return sg::Verdict::Run;
        const float* const energy = FieldOf<float>(held, s_energy);
        if (!energy) return sg::Verdict::Cancel;
        a.charge = std::fmax(Bounded(*energy), 0.f);
        // The hold goes on the one ordered lane ahead of the ask, so the host's record of the hand is the item asked about.
        if (coop::hand_item::IsLocalHandViewActor(held)) coop::hand_item::AnnounceHeldNow(*s, player, held);
    }
    RQ::Pending p;
    p.eid = eid;
    p.row = RQ::kFamily;
    p.target.Set(c.object);
    Encode(a, p.verb);
    RQ::Ask(p, N::PropActFamily::Charger);
    return sg::Verdict::Cancel;
}

// HOST: the host player's own press ran on its copy, or its tick charged it: every client hears the slots when they differ by a step.
void PostAction(const sg::Call& c) {
    N::Session* const s = RQ::internal::LinkedSession();
    if (s && s->role() == N::Role::Host && c.object && ActionOf(c) == kActUse) coop::prop_act_state::Changed(c.object);
}

void PostTick(const sg::Call& c) {
    N::Session* const s = RQ::internal::LinkedSession();
    if (s && s->role() == N::Role::Host && c.object) coop::prop_act_state::Changed(c.object);
}

sg::Verdict PrePocket(const sg::Call& c) {
    if (!g_takeRunning || !c.locals) return sg::Verdict::Run;
    static R::ParamOffset s_pin(L"InputPin");
    const int32_t off = s_pin.Of(c.function);
    g_takeActor.Set(off >= 0 ? *reinterpret_cast<void**>(c.locals + off) : nullptr);
    return sg::Verdict::Run;
}

void PostPocket(const sg::Call& c) {
    if (!g_takeRunning || !c.locals) return;
    static R::ParamOffset s_ret(L"return");
    const int32_t off = s_ret.Of(c.function);
    if (off < 0) return;
    const uint8_t* const out = sg::OutParamPtr(c, off);
    g_takeFit = (out ? *out : c.locals[off]) != 0;
}

// CLIENT, granted: the game's own body on this copy, on the slot asked about whatever the player looks at by now.
bool RunVerb(void* charger, void* local, const PF::Verb& verb) {
    g_word = 0;
    Ask a;
    float charges[kSlots];
    int32_t* const at = FieldOf<int32_t>(charger, s_lookingAt);
    if (!Decode(verb, a) || !at || !ReadSlots(charger, charges)) return false;
    // The host judged its own slot, so a copy that shows another is behind it: the body would do the other verb.
    if ((charges[a.slot] >= 0.f) != (a.op == kOpTake)) return false;
    if (a.op == kOpPut) {
        // The hold may have changed in the round trip: only the accumulator asked about is spent.
        std::wstring name;
        void* held = nullptr;
        if (!ue_wrap::miner::ReadHold(local, name, held) || !IsAccumulator(held)) return false;
        const float* const energy = FieldOf<float>(held, s_energy);
        if (!energy || std::fabs(std::fmax(Bounded(*energy), 0.f) - a.charge) > 0.5f) return false;
        g_heldRef.Set(held);
        *at = a.slot;
        const bool ran = coop::prop_act_run::RunAction(charger, kActUse, local);
        g_word = ran && !g_heldRef.Alive() ? 1 : 0;
        g_heldRef.Reset();
        return ran;
    }
    g_takeActor.Reset();
    g_takeFit = false;
    g_takeRunning = true;
    *at = a.slot;
    const bool ran = coop::prop_act_run::RunAction(charger, kActUse, local);
    g_takeRunning = false;
    g_word = ran && g_takeFit ? 1 : 0;
    // An accumulator that did not fit the inventory goes: the host keeps the charger's.
    if (void* const battery = g_word ? nullptr : g_takeActor.Get()) ue_wrap::engine::DestroyActor(battery);
    g_takeActor.Reset();
    return ran;
}

uint8_t CommitWord(void*, const PF::Verb&) { return g_word; }

// ---- the host's half ----

struct Judged {
    bool valid = false;
    Ask ask;
    std::wstring held;   // a put's class, which the spend is counted against
};
Judged g_judged[N::kMaxPeers];

std::optional<Tally> Judge(N::Session& session, uint8_t slot, const N::PropActRequestPayload& req, void* charger) {
    if (!InRoster(slot)) return Tally::FitFamilyArg;
    g_judged[slot] = Judged{};
    Judged j;
    if (!Decode(req.verb, j.ask)) return Tally::FitFamilyArg;
    float charges[kSlots];
    if (!ReadSlots(charger, charges)) return Tally::FitFamilyUnread;
    if (j.ask.op == kOpPut) {
        coop::hand_item::ApplyOwedNow(session, slot);
        if (!coop::hand_item::HeldClassIsA(slot, kAccumulator)) return Tally::FitFamilyHand;
        j.held = coop::hand_item::HeldClass(slot);
    }
    if ((charges[j.ask.slot] >= 0.f) != (j.ask.op == kOpTake)) return Tally::FitFamilyRule;
    j.valid = true;
    g_judged[slot] = j;
    return std::nullopt;
}

std::optional<Tally> FailedApply(uint8_t slot, void* charger, Tally term) {
    coop::prop_act_state::SendStateTo(slot, charger);
    UE_LOGI("prop_act_charger: slot %u's commit found the charger changed -- not applied, the asker's copy is put back",
            static_cast<unsigned>(slot));
    return term;
}

std::optional<Tally> ApplyAtCommit(uint8_t slot, void* charger) {
    if (!InRoster(slot) || !g_judged[slot].valid) return Tally::FitFamilyArg;
    const Judged j = g_judged[slot];
    const bool put = j.ask.op == kOpPut;
    float charges[kSlots];
    if (!ReadSlots(charger, charges)) return FailedApply(slot, charger, Tally::FitFamilyUnread);
    if ((charges[j.ask.slot] >= 0.f) == put) return FailedApply(slot, charger, Tally::FitFamilyRule);
    if (put && !coop::hand_spend::Spend(slot, j.held.c_str(), 1)) return FailedApply(slot, charger, Tally::FitFamilyHand);
    charges[j.ask.slot] = put ? j.ask.charge : kEmpty;
    if (!WriteSlots(charger, charges)) return FailedApply(slot, charger, Tally::FitFamilyUnread);
    UE_LOGI("prop_act_charger: HOST slot %u %s slot %u of a battery charger", static_cast<unsigned>(slot),
            put ? "put a battery in" : "took the battery of", static_cast<unsigned>(j.ask.slot) + 1u);
    coop::prop_act_state::Changed(charger);
    return std::nullopt;
}

void Aborted(uint8_t slot, void* charger) {
    if (InRoster(slot) && charger) coop::prop_act_state::SendStateTo(slot, charger);
}

void OnRelease(uint8_t slot) {
    if (InRoster(slot)) g_judged[slot] = Judged{};
}

void OnDisconnect() {
    for (Judged& j : g_judged) j = Judged{};
    g_heldRef.Reset();
    g_takeActor.Reset();
    g_takeRunning = false;
    g_takeFit = false;
    g_word = 0;
}

// ---- the registry's entry ----

const PF::WatchDef kWatches[] = {
    {kRowAction, kTagAction, &PreAction, "use of a slot", kActionDead, &PostAction},
    {kRowTick, kTagTick, nullptr, "tick", kTickDead, &PostTick},
    {kRowPocket, kTagPocket, &PrePocket, "pocket", kPocketDead, &PostPocket},
};

const PF::Family kFamily = {
    .id = static_cast<uint8_t>(N::PropActFamily::Charger),
    .name = "battery charger",
    .target = EL::ElementType::Prop,
    .apply = PF::Apply::AtCommit,
    .watches = kWatches,
    .watchCount = sizeof(kWatches) / sizeof(kWatches[0]),
    .runVerb = &RunVerb,
    .commitWord = &CommitWord,
    .judge = &Judge,
    .applyAtCommit = &ApplyAtCommit,
    .aborted = &Aborted,
    .onRelease = &OnRelease,
    .onPeerGone = &OnRelease,
    .onDisconnect = &OnDisconnect,
    .stateKind = kStateKind,
    .stateClasses = kClasses,
    .read = &Read,
    .write = &Write,
    .valid = &Valid,
    .signature = &Signature,
};
const PF::Registrar kRegister(kFamily);

}  // namespace

bool ReadSlots(void* charger, float (&out)[kSlots]) {
    for (int i = 0; i < kSlots; ++i) {
        const float* const at = FieldOf<float>(charger, s_slot[i]);
        if (!at) return false;
        out[i] = Bounded(*at);
    }
    return true;
}

bool GateOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::charger_gate_off);
    return off;
}

}  // namespace coop::prop_act_charger
