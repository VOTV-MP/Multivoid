// coop/props/prop_act_kitchen.cpp -- the kitchen machines (family 24 of prop_act's registry, state kind 13): a microwave's timer
// and start, a mini oven's dial and switch, a grill's fire put out and lit, a client's press asked as the state it wants and set by
// the host; the grill's lid and coals, which come and go through a player's hand, are the Consume family's (prop_act_consume).
//
// 0.9.0n. A microwave's action 4 steps `timeMode` (0..4) and its `timer` from its table; its action 8 runs Wave, which starts it
// while it is `powered` and not `opened` and counts `time` down to its ding; its door is a prop_swinger_C whose own sync opens and
// closes it on every copy, and whose doorOpened stops a running one there. A mini oven's action 4 steps `mode` (0..4) when the
// player looks at its dial (`input_temp`) and flips `active` when at its switch (`input_switch`), then runs `upd`. A grill's action
// 4 puts its fire out while it has `coals`; its attemptIgnite (a lighter's, a fire's) lights them; its tick burns them, one a while,
// and puts the fire out with the last, through `upd`. A client's press is cancelled at its PRE and asked as the WANTED state
// (Family::wanted): the host sets its copy through the game's own functions and tells every peer (coop/props/prop_act_state); a
// joiner takes it in the snapshot, a running microwave with the seconds it has left. A coal's burn is told with the next change of
// the grill's fire, lid or count, as each copy's own tick burns its coals alike. Replaces Ghezra/Multivoid's kitchen lane, where every peer polled the machines and any applied a
// change.

#include "prop_act_kit.h"  // co-located private header

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_kitchen.h"
#include "coop/props/prop_act_request.h"
#include "coop/props/prop_act_state.h"

#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/devices/kitchen.h"
#include "ue_wrap/facts/function_row.h"

#include <cstdint>
#include <cstring>
#include <optional>
#include <unordered_map>

namespace coop::prop_act_kitchen {
namespace {

namespace N  = coop::net;
namespace EL = coop::element;
namespace sg = ue_wrap::script_gate;
namespace RQ = coop::prop_act_request;
namespace PF = coop::prop_act_families;
namespace K  = coop::prop_act_kit;
namespace KM = ue_wrap::kitchen;
namespace CC = ue_wrap::component_calls;
using coop::prop_act_host::Tally;

UE_FACT_FN(kRowWaveAction, "prop_act_kitchen", L"prop_microwave_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowWave, "prop_act_kitchen", L"prop_microwave_C", L"Wave", Declared);
UE_FACT_FN(kRowWaveStop, "prop_act_kitchen", L"prop_microwave_C", L"forceOpenDoor", Declared);
UE_FACT_FN(kRowOvenAction, "prop_act_kitchen", L"prop_minioven_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowGrillAction, "prop_act_kitchen", L"prop_bbq_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowGrillIgnite, "prop_act_kitchen", L"prop_bbq_C", L"attemptIgnite", Declared);
UE_FACT_FN(kRowGrillUpd, "prop_act_kitchen", L"prop_bbq_C", L"upd", Declared);
UE_FACT_FN(kRowOvenUpd, "prop_act_kitchen", L"prop_minioven_C", L"upd", Declared);
constexpr int kTagBase = 0x504D4B00;   // "PMK" + the watch's place

// The machine's place in kClasses is its state's kind byte.
enum Kind : uint8_t { kMicrowave, kOven, kGrill, kKinds };
constexpr const wchar_t* kClasses[] = {KM::kMicrowaveClass, KM::kMiniOvenClass, KM::kGrillClass, nullptr};
// The one op (verb[0]) asks a wanted state: verb[1] the mode (kKeep for the grill, whose coals no press sets), verb[2] on or off.
constexpr uint8_t kOpSet = 1, kKeep = 0xFF;
constexpr uint8_t kActUse = 4, kActStart = 8;
// The state's flags.
constexpr uint8_t kOn = 1, kLid = 2, kDoor = 4, kFlagsAll = 7;
constexpr const char* kDead = "a client's press of a microwave, a mini oven or a grill runs on its own copy alone, unasked";
constexpr const char* kTellDead = "the host's own press or burn of a kitchen machine is never told to the clients";

bool AskOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_act_port_ask_off);
    return s;
}
bool TellOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_act_port_tell_off);
    return s;
}

int KindOf(void* o) { return K::KindIndex(o, kClasses); }
void* g_applying = nullptr;   // the copy a state is being set on (the host's run, a client's write): its own body runs
uint8_t g_applySlot = 0;      // HOST: the slot whose run is applying it
std::unordered_map<void*, uint8_t> g_starter;  // HOST: each microwave's last start, by slot (0 the host)

// ---- the state ----

// The state is the six-byte Kv (the machine's kind, its flags, its mode or coals) and, after it, a running microwave's seconds left as
// a float (0 for any other machine, and for a microwave that is off). The seconds count down on every copy by its own tick, so the
// change test leaves them out: they are told with the next change of the flags or the mode, and to a joiner as they stand.
constexpr uint8_t kStateLen = K::kKvLen + sizeof(float);
constexpr float kMaxRemaining = 60.f;   // the longest time its timer sets

bool Read(void* prop, uint8_t* buf, uint8_t& len) {
    const int kind = KindOf(prop);
    KM::State s;
    if (kind < 0 || !KM::Read(prop, s)) return false;
    K::Kv kv{static_cast<uint8_t>(kind), 0, s.mode};
    kv.flags = static_cast<uint8_t>((s.active ? kOn : 0) | (s.lid ? kLid : 0) | (s.doorOpen ? kDoor : 0));
    K::Pack(kv, buf, len);
    const float remaining = kind == kMicrowave && s.active && s.remaining > 0.f ? s.remaining : 0.f;
    std::memcpy(buf + K::kKvLen, &remaining, sizeof(remaining));
    len = kStateLen;
    return true;
}

int32_t MaxMode(int kind) { return kind == kGrill ? KM::kMaxCoals : KM::kModes - 1; }

// The seconds of a state's bytes; they ride after the Kv.
float RemainingOf(const uint8_t* buf) {
    float remaining = 0.f;
    std::memcpy(&remaining, buf + K::kKvLen, sizeof(remaining));
    return remaining;
}

bool Valid(const uint8_t* buf, uint8_t len) {
    K::Kv kv;
    if (len != kStateLen || !K::Unpack(buf, K::kKvLen, kv) || kv.kind >= kKinds || (kv.flags & ~kFlagsAll) != 0) return false;
    if (kv.kind != kGrill && (kv.flags & kLid)) return false;
    if (kv.kind != kMicrowave && (kv.flags & kDoor)) return false;
    const float remaining = RemainingOf(buf);
    if (!(remaining >= 0.f && remaining <= kMaxRemaining) || (remaining > 0.f && (kv.kind != kMicrowave || (kv.flags & kOn) == 0)))
        return false;
    return kv.value >= 0 && kv.value <= MaxMode(kv.kind);
}

// The change told: the Kv alone, the seconds left out.
uint64_t Signature(const uint8_t* buf, uint8_t len) { return len == kStateLen ? K::Signature(buf, K::kKvLen, false) : 0; }

// The microwave's start is its own Wave, which a copy whose cord has not been told yet would refuse: the host's run stands, so the
// copy is powered for the call. Its time is the host's, whatever it is (a joiner caught in the last tick has 0, which the copy's
// tick ends with the ding as the host's did, never a full timer).
void StartMicrowave(void* prop, float remaining) {
    const bool powered = K::GetBool(prop, L"powered");
    if (!powered) K::SetBool(prop, L"powered", true);
    KM::ApplyActive(prop, true, 0.f);
    KM::State started;
    if (KM::Read(prop, started) && started.active) KM::SetRemaining(prop, remaining);   // its own Wave may have refused
    if (!powered) K::SetBool(prop, L"powered", false);
}

bool Write(void* prop, const uint8_t* buf, uint8_t len, bool /*join: each machine's start is its look either way*/) {
    K::Kv kv;
    KM::State now;
    if (len != kStateLen || !K::Unpack(buf, K::kKvLen, kv) || static_cast<int>(kv.kind) != KindOf(prop) || !KM::Read(prop, now))
        return false;
    const bool on = (kv.flags & kOn) != 0;
    g_applying = prop;
    if (now.mode != kv.value) KM::ApplyMode(prop, kv.value);
    if (kv.kind == kMicrowave) {
        if (on && !now.active) StartMicrowave(prop, RemainingOf(buf));
        else if (!on && now.active) KM::ApplyActive(prop, false, 0.f);
    } else {
        if (kv.kind == kGrill && now.lid != ((kv.flags & kLid) != 0)) KM::ApplyLid(prop, (kv.flags & kLid) != 0);
        if (on != now.active) KM::ApplyActive(prop, on, now.remaining);
    }
    g_applying = nullptr;
    return true;
}

// ---- the client's half ----

// The base of a press: the newest state asked and not answered yet, else the copy's own.
void Base(void* prop, uint8_t& mode, bool& on) {
    KM::State s;
    KM::Read(prop, s);
    mode = static_cast<uint8_t>(s.mode);
    on = s.active;
    EL::ElementId eid = EL::kInvalidId;
    PF::SharedTarget(prop, EL::ElementType::Prop, eid);
    const RQ::Pending* const p = RQ::NewestWanted(static_cast<uint8_t>(N::PropActFamily::Kitchen), static_cast<uint32_t>(eid));
    if (!p) return;
    if (static_cast<uint8_t>(p->verb[1]) != kKeep) mode = static_cast<uint8_t>(p->verb[1]);
    on = p->verb[2] != 0;
}

// CLIENT: the state this copy's own press would leave, asked as a wanted state and cancelled here.
sg::Verdict Ask(void* prop, uint8_t mode, bool on) {
    EL::ElementId eid = EL::kInvalidId;
    if (AskOff() || !PF::SharedTarget(prop, EL::ElementType::Prop, eid)) return sg::Verdict::Run;
    const uint8_t arg[2] = {mode, static_cast<uint8_t>(on ? 1 : 0)};
    const bool ok = K::Ask(prop, EL::ElementType::Prop, N::PropActFamily::Kitchen, kOpSet, arg, sizeof(arg));
    UE_LOGI("prop_act_kitchen: CLIENT eid %u asked to mode %u, %s (ok=%d)", static_cast<unsigned>(eid), static_cast<unsigned>(mode),
            on ? "on" : "off", ok ? 1 : 0);
    return sg::Verdict::Cancel;
}

bool Pressable(const sg::Call& c) { return K::IsClient() && c.object && c.object != g_applying && !K::InHostRun(); }

// A microwave's timer steps its mode; its start runs it. A start its own body would refuse (no power, the door open) is left to
// run and show it; one on a copy that shows it running is cancelled, never run.
sg::Verdict PreMicrowave(const sg::Call& c) {
    if (!Pressable(c)) return sg::Verdict::Run;
    const uint8_t a = K::ActionOf(c);
    if (a != kActUse && a != kActStart) return sg::Verdict::Run;
    uint8_t mode = 0;
    bool on = false;
    Base(c.object, mode, on);
    if (a == kActUse) return Ask(c.object, static_cast<uint8_t>((mode + 1) % KM::kModes), on);
    if (on) {
        // Running already, or a start asked and not answered: the host's machine is the one that runs, so the copy's own Wave
        // never does (no ask: the state wanted is the one pending or told).
        EL::ElementId eid = EL::kInvalidId;
        return AskOff() || !PF::SharedTarget(c.object, EL::ElementType::Prop, eid) ? sg::Verdict::Run : sg::Verdict::Cancel;
    }
    if (!K::GetBool(c.object, L"powered") || K::GetBool(c.object, L"opened")) return sg::Verdict::Run;
    return Ask(c.object, mode, true);
}

// A mini oven's action 4 steps its dial or flips its switch, by which of them the player looks at.
sg::Verdict PreOven(const sg::Call& c) {
    if (!Pressable(c) || K::ActionOf(c) != kActUse) return sg::Verdict::Run;
    const bool dial = K::GetBool(c.object, L"input_temp");
    if (!dial && !K::GetBool(c.object, L"input_switch")) return sg::Verdict::Run;
    uint8_t mode = 0;
    bool on = false;
    Base(c.object, mode, on);
    return dial ? Ask(c.object, static_cast<uint8_t>((mode + 1) % KM::kModes), on) : Ask(c.object, mode, !on);
}

int32_t Coals(void* grill) {
    KM::State s;
    return KM::Read(grill, s) ? s.mode : 0;
}

// A grill's action 4 puts its fire out, and an ignite lights it, while it has coals (with none its own body says so).
sg::Verdict PreGrillOut(const sg::Call& c) {
    if (!Pressable(c) || K::ActionOf(c) != kActUse || Coals(c.object) <= 0) return sg::Verdict::Run;
    return Ask(c.object, kKeep, false);
}
sg::Verdict PreGrillIgnite(const sg::Call& c) {
    KM::State s;
    if (!Pressable(c) || !KM::Read(c.object, s) || s.mode <= 0 || s.active) return sg::Verdict::Run;
    return Ask(c.object, kKeep, true);
}

// ---- the host's half ----

// HOST: its own press, its grill's burn or its microwave's stop ended: the state is told when it moved.
void PostTell(const sg::Call& c) {
    if (K::IsHost() && c.object && !TellOff()) coop::prop_act_state::Changed(c.object);
}

// HOST: a microwave's start is the press of the slot whose run is applying it, or the host's own.
void PostWave(const sg::Call& c) {
    if (K::IsHost() && c.object) g_starter[c.object] = c.object == g_applying ? g_applySlot : 0;
    PostTell(c);
}

std::optional<Tally> Judge(N::Session&, uint8_t, const N::PropActRequestPayload& req, void* prop) {
    const int kind = KindOf(prop);
    const uint8_t mode = static_cast<uint8_t>(req.verb[1]);
    const uint8_t on = static_cast<uint8_t>(req.verb[2]);
    if (static_cast<uint8_t>(req.verb[0]) != kOpSet || !K::ZeroFrom(req.verb, 3) || kind < 0 || on > 1) return Tally::FitFamilyArg;
    if (kind == kGrill ? mode != kKeep : mode >= KM::kModes) return Tally::FitFamilyArg;
    KM::State s;
    if (!KM::Read(prop, s)) return Tally::FitFamilyUnread;
    if (kind == kMicrowave && on != (s.active ? 1 : 0)) {
        // A microwave has no stop button; its start needs its power and its door shut.
        if (!on || !K::GetBool(prop, L"powered") || s.doorOpen) return Tally::FitFamilyRule;
    }
    if (kind == kGrill && on != (s.active ? 1 : 0) && s.mode <= 0) return Tally::FitFamilyRule;   // no coals: no fire to light or put out
    return std::nullopt;
}

bool ApplyHostRun(N::Session&, uint8_t slot, const N::PropActRequestPayload& req, void* prop) {
    const K::HostRunScope running;
    g_applySlot = slot;
    const int kind = KindOf(prop);
    const uint8_t mode = static_cast<uint8_t>(req.verb[1]);
    const bool on = req.verb[2] != 0;
    KM::State s;
    if (!KM::Read(prop, s)) return false;
    g_applying = prop;
    if (kind != kGrill && s.mode != mode) KM::ApplyMode(prop, mode);
    if (on != s.active) {
        if (kind == kMicrowave) KM::ApplyActive(prop, true, 0.f);            // its own Wave, its power and door judged above
        else if (kind == kGrill && on) CC::CallParamlessNamed(prop, L"attemptIgnite");       // its own ignite, with its sound
        else KM::ApplyActive(prop, on, s.remaining);
    }
    g_applying = nullptr;
    g_applySlot = 0;
    UE_LOGI("prop_act_kitchen: HOST slot %u's press of eid %u ran (mode %u, %s)", static_cast<unsigned>(slot),
            static_cast<unsigned>(EL::Registry::Get().EidForActor(prop)), static_cast<unsigned>(mode), on ? "on" : "off");
    coop::prop_act_state::Changed(prop);
    return true;
}

void OnDisconnect() {
    g_applying = nullptr;
    g_starter.clear();
}

// ---- the registry's entry ----

const PF::WatchDef kWatches[] = {
    {kRowWaveAction, kTagBase + 0, &PreMicrowave, "microwave press", kDead, &PostTell},
    {kRowWave, kTagBase + 1, nullptr, "microwave start", kTellDead, &PostWave},
    {kRowWaveStop, kTagBase + 2, nullptr, "microwave stop", kTellDead, &PostTell},
    {kRowOvenAction, kTagBase + 3, &PreOven, "mini oven press", kDead, &PostTell},
    {kRowOvenUpd, kTagBase + 4, nullptr, "mini oven repaint", kTellDead, &PostTell},
    {kRowGrillAction, kTagBase + 5, &PreGrillOut, "grill put out", kDead, &PostTell},
    {kRowGrillIgnite, kTagBase + 6, &PreGrillIgnite, "grill ignite", kDead, &PostTell},
    {kRowGrillUpd, kTagBase + 7, nullptr, "grill repaint", kTellDead, &PostTell},
};

const PF::Family kFamily = {
    .id = static_cast<uint8_t>(N::PropActFamily::Kitchen),
    .name = "kitchen",
    .target = EL::ElementType::Prop,
    .apply = PF::Apply::HostRun,
    .watches = kWatches,
    .watchCount = sizeof(kWatches) / sizeof(kWatches[0]),
    .judge = &Judge,
    .onDisconnect = &OnDisconnect,
    .serveBudget = {6.0f, 6.0f},   // a dial steps a few a second; each newer press supersedes the one pending
    .queueDepth = 8,
    .applyHostRun = &ApplyHostRun,
    .reachUU = 400.0f,
    .wanted = true,
    .ignoresReservation = true,   // a press holds nothing and moves nothing of another's
    .ignoresHold = true,
    .onReply = &K::OnReply,
    .stateKind = 13,
    .stateClasses = kClasses,
    .read = &Read,
    .write = &Write,
    .valid = &Valid,
    .signature = &Signature,
};
const PF::Registrar kRegister(kFamily);

}  // namespace

uint8_t MicrowaveStarter(void* microwave) {
    auto it = g_starter.find(microwave);
    return it == g_starter.end() ? 0xFF : it->second;
}

}  // namespace coop::prop_act_kitchen
