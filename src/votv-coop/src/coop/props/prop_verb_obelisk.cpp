// coop/props/prop_verb_obelisk.cpp -- the prop verb lane's obelisk (prop_obelisk_C), vaccine (prop_vaccine_C), sky piece
// (prop_skypiece_C), water toy (prop_watoy_C) and sauce (prop_sauce_C), and their subclasses.
//
// Each of these ran on the machine that touched it, or rolled on every copy. 0.9.0n prop_obelisk_C: a step into its walk
// box wakes it for 10 s (the box shuts, its hum `obelisk_loop` and `obelisk_on`, its glow `billboard`); its hookTension,
// a hook's pull past 350 (the hook's `tensionLinear`), frees it (setPropProps: a loose prop, its hum and glow put out).
// prop_vaccine_C: its shot (action 4, or its right use) is its user's, its effect and its hurt, and leaves it `used`
// (its Init redraws it empty). prop_skypiece_C: action 4 captures (Capture: its picture taken again). prop_watoy_C:
// action 4 starts it (Activate: its zero-g flight, `a` while it flies, its whirr `audio`). prop_sauce_C: its tick, upside
// down, pours a drop at a time (`drops` counting down, its pour's sound `audio`) and lights what is under it.

#include "prop_verb_internal.h"  // co-located private header

#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <cstdint>
#include <iterator>
#include <unordered_map>
#include <unordered_set>

// A client refuses an obelisk's walk box touch and its hookTension: its own player's step is told to the host, whose copy
// wakes as that player's body, and a hook's pull past 350 asks the host to free it, once. A vaccine's shot runs here and
// its `used` is told to the host. A sky piece's capture and a water toy's start are asked of the host, which runs them; the
// host counts its sky pieces' captures. A client refuses a sauce's tick: only the host's copy pours. The core's sweep names
// each to every client: an obelisk hums, glows and lets go with the host, a vaccine is empty everywhere, a sky piece takes
// its picture again when the count moves, a toy whirrs while it flies (its flight crosses as the prop's motion), and a
// sauce's drops count down with a pour's sound for each (not its pour effect).

namespace coop::prop_verb_sync::internal {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowObeliskWalk, "prop_verb_sync", L"prop_obelisk_C",
           L"BndEvt__obelisk_walk_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature", Declared);
UE_FACT_FN(kRowObeliskHook, "prop_verb_sync", L"prop_obelisk_C", L"hookTension", Declared);
UE_FACT_FN(kRowVaccineUse, "prop_verb_sync", L"prop_vaccine_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowVaccineRmb, "prop_verb_sync", L"prop_vaccine_C", L"playerHandUse_RMB", Declared);
UE_FACT_FN(kRowSkyUse, "prop_verb_sync", L"prop_skypiece_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowToyUse, "prop_verb_sync", L"prop_watoy_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowSauceTick, "prop_verb_sync", L"prop_sauce_C", L"ReceiveTick", Declared);
constexpr int kTagObeliskWalk = 0x50565308, kTagObeliskHook = 0x50565309, kTagVaccineUse = 0x5056530A,
              kTagVaccineRmb = 0x5056530B, kTagSkyUse = 0x5056530C, kTagToyUse = 0x5056530D,
              kTagSauceTick = 0x5056530E;  // 'PVS'

constexpr const wchar_t* kObeliskCls = L"prop_obelisk_C";
constexpr const wchar_t* kVaccine = L"prop_vaccine_C";
constexpr const wchar_t* kSky = L"prop_skypiece_C";
constexpr const wchar_t* kToy = L"prop_watoy_C";
constexpr const wchar_t* kSauce = L"prop_sauce_C";
constexpr const wchar_t* kClasses[] = {kObeliskCls, kVaccine, kSky, kToy, kSauce, nullptr};
constexpr uint8_t kKindObelisk = 8, kKindVaccine = 9, kKindSky = 10, kKindToy = 11, kKindSauce = 12;
constexpr uint8_t kOpWake = 12, kOpPull = 13, kOpVaccine = 14, kOpSky = 15, kOpToy = 16;
constexpr uint8_t kActUse = 4;
constexpr uint8_t kObeliskAwake = 1, kObeliskLoose = 2;
constexpr uint8_t kOn = 1;               // a vaccine's `used`, a toy in flight
constexpr float kPullTension = 350.f;    // a hook's pull past this frees an obelisk
constexpr float kObeliskReachCm = 1500.f;
constexpr float kReachCm = 400.f;
constexpr int32_t kMaxDrops = 0xFFFF;    // a sauce's drops (64 in a full one), bounded for the form check
constexpr uint32_t kPoursSaid = 3;       // a pour's drops are many: only its first few are logged

bool g_installed = false;
bool g_settled = false;
std::unordered_set<uint32_t> g_loose;              // HOST: obelisks a hook freed; CLIENT: the ones it let go
std::unordered_set<uint32_t> g_pullAsked;          // CLIENT: obelisks whose pull it asked of the host
std::unordered_map<uint32_t, uint8_t> g_captures;  // HOST: each sky piece's captures; CLIENT: the count it last showed
uint32_t g_pours = 0;                              // CLIENT: a sauce's drops shown, for the log

uint8_t KindOf(void* prop) {
    return IsKind(prop, kObeliskCls) ? kKindObelisk
           : IsKind(prop, kVaccine)  ? kKindVaccine
           : IsKind(prop, kSky)      ? kKindSky
           : IsKind(prop, kToy)      ? kKindToy
           : IsKind(prop, kSauce)    ? kKindSauce
                                     : 0;
}
bool OwnsKind(uint8_t kind) { return kind >= kKindObelisk && kind <= kKindSauce; }

bool Read(void* prop, N::PropVerbStatePayload& p) {
    p.value = 0;
    switch (KindOf(prop)) {
    case kKindObelisk:
        p.flags = static_cast<uint8_t>((CompActive(prop, L"obelisk_loop") ? kObeliskAwake : 0) |
                                       (g_loose.count(EidOf(prop)) ? kObeliskLoose : 0));
        return true;
    case kKindVaccine: p.flags = GetBool(prop, L"used") ? kOn : 0; return true;
    case kKindSky: {
        const auto it = g_captures.find(EidOf(prop));
        p.flags = it == g_captures.end() ? 0 : it->second;
        return true;
    }
    case kKindToy: p.flags = Comp(prop, L"a") ? kOn : 0; return true;
    case kKindSauce: {
        // Each drop is named as it goes: the count's low byte is the state, the count itself its value.
        const int32_t* const d = IntAt(prop, L"drops");
        p.value = d ? *d : 0;
        p.flags = static_cast<uint8_t>(p.value & 0xFF);
        return true;
    }
    default: return false;
    }
}

// An obelisk freed: a loose prop, its hum and its glow put out.
void Loosen(void* o) {
    Run0(o, L"setPropProps");
    Sound(o, L"obelisk_loop", false);
    Sound(o, L"obelisk_on", false);
    SetVisible(o, L"billboard", false);
}

// A component's activation set: on (from its start) or off.
void SetActiveComp(void* c, bool on) {
    ue_wrap::ParamFrame f(c ? R::FindDispatchFunctionCached(R::ClassOf(c), on ? L"SetActive" : L"Deactivate") : nullptr);
    if (!f.valid()) return;
    if (on) {
        f.Set<bool>(L"bNewActive", true);
        f.Set<bool>(L"bReset", true);
    }
    ue_wrap::Call(c, f);
}

void Write(void* prop, const N::PropVerbStatePayload& p, bool join) {
    switch (p.kind) {
    case kKindObelisk:
        // The host's waking (its hum, its glow, its walk box shut) and its freeing (a loose prop, put out).
        if ((p.flags & kObeliskLoose) && g_loose.insert(p.eid).second) {
            Loosen(prop);
        } else if ((p.flags & kObeliskAwake) && !(p.flags & kObeliskLoose) && !CompActive(prop, L"obelisk_loop")) {
            void* const w = Comp(prop, L"walk");
            ue_wrap::ParamFrame f(w ? R::FindDispatchFunctionCached(R::ClassOf(w), L"SetCollisionEnabled") : nullptr);
            if (f.valid() && f.Set<uint8_t>(L"NewType", 0)) ue_wrap::Call(w, f);
            Sound(prop, L"obelisk_loop", true);
            Sound(prop, L"obelisk_on", true);
            SetVisible(prop, L"billboard", true);
        }
        return;
    case kKindVaccine:
        if ((p.flags & kOn) && !GetBool(prop, L"used")) {
            if (bool* const b = BoolAt(prop, L"used")) *b = true;
            Run0(prop, L"Init");
        }
        return;
    case kKindSky: {
        // A capture of the host's count; a joiner's snapshot only takes the count.
        const auto it = g_captures.find(p.eid);
        const bool fresh = !join && (it == g_captures.end() ? p.flags != 0 : it->second != p.flags);
        g_captures[p.eid] = p.flags;
        if (fresh) Run0(prop, L"Capture");
        return;
    }
    case kKindToy:
        // The host's toy flies: its whirr here (its flight is the prop's motion).
        SetActiveComp(Comp(prop, L"audio"), (p.flags & kOn) != 0);
        return;
    case kKindSauce: {
        // The host's pour: its count, and its pour's sound for each drop gone.
        int32_t* const d = IntAt(prop, L"drops");
        if (!d || p.value > *d) return;  // drops only go: a count above this copy's is an older word
        const bool poured = p.value < *d;
        *d = p.value;
        if (!poured || join) return;
        Run0(Comp(prop, L"audio"), L"Play");
        if (++g_pours <= kPoursSaid)
            UE_LOGI("prop_verb: CLIENT sauce eid %u poured a drop of the host's -- %d left", p.eid, p.value);
        return;
    }
    default: return;
    }
}

bool Valid(const N::PropVerbStatePayload& p) {
    if (p.granted != 0) return false;
    switch (p.kind) {
    case kKindObelisk: return p.flags <= (kObeliskAwake | kObeliskLoose) && p.value == 0;
    case kKindVaccine:
    case kKindToy: return p.flags <= kOn && p.value == 0;
    case kKindSky: return p.value == 0;  // its captures, as a byte counts them
    case kKindSauce: return p.value >= 0 && p.value <= kMaxDrops && p.flags == static_cast<uint8_t>(p.value & 0xFF);
    default: return false;
    }
}

bool OwnsVerb(uint8_t op) { return op >= kOpWake && op <= kOpToy; }
float ReachOf(uint8_t op) {
    return op == kOpWake || op == kOpPull ? kObeliskReachCm : OwnsVerb(op) ? kReachCm : 0.f;
}

// HOST: a client's obelisk waking or pull, vaccine use, sky piece capture or water toy start, its sender in reach of the
// prop (an obelisk's 15 m: its box is wide and a hook's line long). None takes an argument.
bool Judge(N::Session& s, uint8_t slot, void* prop, const N::PropVerbAskPayload& p) {
    const uint32_t eid = EidOf(prop);
    const uint8_t kind = KindOf(prop);
    const uint8_t want = p.op == kOpWake || p.op == kOpPull ? kKindObelisk
                         : p.op == kOpVaccine               ? kKindVaccine
                         : p.op == kOpSky                   ? kKindSky
                                                            : kKindToy;
    if (p.arg[0] || p.arg[1] || p.arg[2] || kind != want) {
        Refuse(s, slot, eid, Why::BadOp, prop);
        return true;
    }
    const bool now = p.op == kOpWake      ? !CompActive(prop, L"obelisk_loop")  // awake already
                     : p.op == kOpPull    ? !g_loose.count(eid)                  // loose already
                     : p.op == kOpVaccine ? !GetBool(prop, L"used")              // used already
                     : p.op == kOpToy     ? !Comp(prop, L"a")                    // flying already
                                          : true;
    if (!now) {
        Refuse(s, slot, eid, Why::NotNow, prop);
        return true;
    }
    if (p.op == kOpWake) {
        // Its walk box's touch, as that player's body: the box shuts and the 10 s wake runs here.
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(prop), kRowObeliskWalk.Name()));
        if (f.valid()) {
            f.Set<void*>(L"OtherActor", BodyOf(slot));
            ue_wrap::Call(prop, f);
        }
    } else if (p.op == kOpPull) {
        // An obelisk freed by a client's hook, as its own hookTension frees it.
        g_loose.insert(eid);
        Loosen(prop);
    } else if (p.op == kOpVaccine) {
        if (bool* const b = BoolAt(prop, L"used")) *b = true;
        Run0(prop, L"Init");
    } else if (p.op == kOpSky) {
        Run0(prop, L"Capture");
        ++g_captures[eid];
    } else {
        Run0(prop, L"Activate");
    }
    ++CountsRef().ran;
    UE_LOGI("prop_verb: HOST slot %u's %hs of eid %u ran", static_cast<unsigned>(slot),
            p.op == kOpWake      ? "obelisk waking"
            : p.op == kOpPull    ? "obelisk pull"
            : p.op == kOpVaccine ? "vaccine use"
            : p.op == kOpSky     ? "sky piece capture"
                                 : "water toy start",
            eid);
    Changed(prop);
    return true;
}

// CLIENT: an obelisk's waking and its freeing are the host's. Its own player's step into `walk` is told to the host,
// whose copy wakes as that player's body; a hook's pull past 350 asks the host to free it, once.
sg::Verdict OnObeliskWalkPre(const sg::Call& c) {
    if (!Live() || !c.object || !IsKind(c.object, kObeliskCls)) return sg::Verdict::Run;
    ++CountsRef().refusedHere;
    void* const other = ObjectParam(c, L"OtherActor");
    if (other && other == coop::players::Registry::Get().Local() && !CompActive(c.object, L"obelisk_loop"))
        Ask(c.object, kOpWake);
    return sg::Verdict::Cancel;
}
float TensionOf(const sg::Call& c) {
    void* const hook = ObjectParam(c, L"hook");
    const float* const t = hook && R::IsLive(hook) ? FloatAt(hook, L"tensionLinear") : nullptr;
    return t ? *t : 0.f;
}
sg::Verdict OnObeliskHookPre(const sg::Call& c) {
    if (!c.object || !IsKind(c.object, kObeliskCls)) return sg::Verdict::Run;
    const uint32_t eid = EidOf(c.object);
    if (IsHost()) {
        if (eid && TensionOf(c) > kPullTension) g_loose.insert(eid);
        return sg::Verdict::Run;
    }
    if (!Live()) return sg::Verdict::Run;
    if (eid && TensionOf(c) > kPullTension && g_pullAsked.insert(eid).second) Ask(c.object, kOpPull);
    return sg::Verdict::Cancel;
}

// CLIENT: a vaccine's shot is its user's (the effect and the hurt run here); its being used up is told to the host.
sg::Verdict OnVaccinePre(const sg::Call& c) {
    if (!Live() || !c.object || !IsKind(c.object, kVaccine)) return sg::Verdict::Run;
    if (c.tag == kTagVaccineUse && ActionOf(c) != kActUse) return sg::Verdict::Run;
    if (!GetBool(c.object, L"used")) Ask(c.object, kOpVaccine);
    return sg::Verdict::Run;
}

// A sky piece's capture: the host counts each of its own; a client's is an ask the host runs. Every peer captures its
// copy when the count it was told moves.
sg::Verdict OnSkyPre(const sg::Call& c) {
    if (!c.object || !IsKind(c.object, kSky) || ActionOf(c) != kActUse) return sg::Verdict::Run;
    if (IsHost()) {
        if (const uint32_t eid = EidOf(c.object)) ++g_captures[eid];
        return sg::Verdict::Run;
    }
    if (!Live() || c.object == Applying()) return sg::Verdict::Run;
    return AskOrRun(c.object, kOpSky) ? sg::Verdict::Cancel : sg::Verdict::Run;
}

// CLIENT: a water toy's start is the host's (its flight then crosses as the prop's motion).
sg::Verdict OnToyPre(const sg::Call& c) {
    if (!Live() || !c.object || c.object == Applying() || !IsKind(c.object, kToy) || ActionOf(c) != kActUse)
        return sg::Verdict::Run;
    return AskOrRun(c.object, kOpToy) ? sg::Verdict::Cancel : sg::Verdict::Run;
}

// CLIENT: a sauce's pour is the host's (its drops, and the ignite under it); a client's copy pours none of its own.
sg::Verdict OnSauceTickPre(const sg::Call&) { return Live() ? sg::Verdict::Cancel : sg::Verdict::Run; }

const Watch kWatches[] = {
    {&kRowObeliskWalk, kTagObeliskWalk, &OnObeliskWalkPre, nullptr},
    {&kRowObeliskHook, kTagObeliskHook, &OnObeliskHookPre, nullptr},
    {&kRowVaccineUse, kTagVaccineUse, &OnVaccinePre, nullptr},
    {&kRowVaccineRmb, kTagVaccineRmb, &OnVaccinePre, nullptr},
    {&kRowSkyUse, kTagSkyUse, &OnSkyPre, nullptr},
    {&kRowToyUse, kTagToyUse, &OnToyPre, nullptr},
    {&kRowSauceTick, kTagSauceTick, &OnSauceTickPre, nullptr},
};
constexpr const wchar_t* kWatchName = L"the obelisk, the vaccine, the sky piece, the water toy and the sauce";

void Install() {
    if (g_installed) return;
    g_installed = true;
    InstallWatches(kWatches, std::size(kWatches), kWatchName);
}

bool Settle() {
    if (!g_settled) g_settled = SettleWatches(kWatches, std::size(kWatches), kWatchName);
    return g_settled;
}

void Reset() {
    g_loose.clear();
    g_pullAsked.clear();
    g_captures.clear();
    g_pours = 0;
}

}  // namespace

const Family kObelisk{.name = L"the obelisk, the vaccine, the sky piece, the water toy and the sauce",
                      .classes = kClasses,
                      .kindOf = &KindOf,
                      .ownsKind = &OwnsKind,
                      .read = &Read,
                      .write = &Write,
                      .valid = &Valid,
                      .swept = true,
                      .flagsOnly = true,
                      .judge = &Judge,
                      .ownsVerb = &OwnsVerb,
                      .reachOf = &ReachOf,
                      .install = &Install,
                      .settle = &Settle,
                      .reset = &Reset};

}  // namespace coop::prop_verb_sync::internal
