// coop/props/prop_verb_duck_llama.cpp -- the prop verb lane's duck (prop_duc_C), llama (prop_llama_C), dream plush
// (prop_dreamplush_C) and motion light (prop_motionLight_C), and their subclasses.
//
// 0.9.0n prop_duc_C: its begin play loops a 60-300 s delay that hops it, unseen, to a random point and quacks (`qwak`),
// and its tick does the same when it falls out of the world; action 4 quacks. prop_llama_C: its scare timer (checkJump)
// rolls a scare that launches it, its `h` set while its cry (`audio`) plays and its light (`pointlight`) shows.
// prop_dreamplush_C: its sphere (`dreamrad`) sets the dream odds of the machine it runs on for any main player entering
// or leaving; fire (fireDamage) and water (enteredTheWater) set or clear `isevil`, its upd redrawing it.
// prop_motionLight_C: its sensor (Overlap) shows its light (`pointlight`) for any body that moves past it.

#include "prop_verb_internal.h"  // co-located private header

#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <cstdint>
#include <iterator>
#include <unordered_map>

// A client refuses a duck's loop comebacks and its tick, so only the host's copy hops (the hop crosses as the prop's
// motion); a client's quack is asked of the host. The host counts each quack its copy plays and every client quacks as
// the count moves; a joiner's snapshot takes the count without a quack. A client refuses a llama's scare timer, a dream
// plush's fire and water and a motion light's sensor: the host's copy rolls and sees them, and the core's sweep names the
// llama's `h` (every client plays its cry and shows its light while it is set), the plush's `isevil` (every client runs
// upd) and the light's being shown. Every peer runs a dream plush's sphere for its own player alone.

namespace coop::prop_verb_sync::internal {
namespace {

namespace N  = coop::net;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowDucGraph, "prop_verb_sync", L"prop_duc_C", L"ExecuteUbergraph_prop_duc", Declared);
UE_FACT_FN(kRowDucTick, "prop_verb_sync", L"prop_duc_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowDucUse, "prop_verb_sync", L"prop_duc_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowLlamaCheck, "prop_verb_sync", L"prop_llama_C", L"checkJump", Declared);
UE_FACT_FN(kRowDreamIn, "prop_verb_sync", L"prop_dreamplush_C",
           L"BndEvt__prop_dreamplush_dreamrad_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowDreamOut, "prop_verb_sync", L"prop_dreamplush_C",
           L"BndEvt__prop_dreamplush_dreamrad_K2Node_ComponentBoundEvent_1_ComponentEndOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowDreamFire, "prop_verb_sync", L"prop_dreamplush_C", L"fireDamage", Declared);
UE_FACT_FN(kRowDreamWater, "prop_verb_sync", L"prop_dreamplush_C", L"enteredTheWater", Declared);
UE_FACT_FN(kRowMotionSense, "prop_verb_sync", L"prop_motionLight_C", L"Overlap", Declared);
constexpr int kTagDucGraph = 0x5056530F, kTagDucTick = 0x50565310, kTagDucUse = 0x50565311, kTagLlamaCheck = 0x50565312,
              kTagDreamIn = 0x50565313, kTagDreamOut = 0x50565314, kTagDreamFire = 0x50565315, kTagDreamWater = 0x50565316,
              kTagMotionSense = 0x50565317;  // 'PVS'

constexpr const wchar_t* kDuc = L"prop_duc_C";
constexpr const wchar_t* kLlama = L"prop_llama_C";
constexpr const wchar_t* kDream = L"prop_dreamplush_C";
constexpr const wchar_t* kMotion = L"prop_motionLight_C";
constexpr const wchar_t* kClasses[] = {kDuc, kLlama, kDream, kMotion, nullptr};
constexpr uint8_t kKindDuc = 13, kKindLlama = 14, kKindDream = 15, kKindMotion = 16;
constexpr uint8_t kOpQuack = 17;
constexpr uint8_t kActUse = 4;
constexpr uint8_t kOn = 1;  // a llama's `h`, a plush's `isevil`, a motion light's light shown
constexpr float kReachCm = 400.f;

bool g_installed = false;
bool g_settled = false;
std::unordered_map<uint32_t, uint8_t> g_quacks;   // HOST: each duck's quacks; CLIENT: the count it last played
std::unordered_map<uint32_t, bool> g_quacking;    // HOST: each duck's quack as the last read saw it

uint8_t KindOf(void* prop) {
    return IsKind(prop, kDuc)      ? kKindDuc
           : IsKind(prop, kLlama)  ? kKindLlama
           : IsKind(prop, kDream)  ? kKindDream
           : IsKind(prop, kMotion) ? kKindMotion
                                   : 0;
}
bool OwnsKind(uint8_t kind) { return kind >= kKindDuc && kind <= kKindMotion; }

bool Read(void* prop, N::PropVerbStatePayload& p) {
    p.value = 0;
    switch (KindOf(prop)) {
    case kKindDuc: {
        // Each quack the host's copy plays (its own, a use, a hop) is a count every peer follows.
        const uint32_t eid = EidOf(prop);
        const bool on = CompActive(prop, L"qwak");
        bool& was = g_quacking[eid];
        if (on && !was) ++g_quacks[eid];
        was = on;
        p.flags = g_quacks[eid];
        return true;
    }
    case kKindLlama: p.flags = GetBool(prop, L"h") ? kOn : 0; return true;
    case kKindDream: p.flags = GetBool(prop, L"isevil") ? kOn : 0; return true;
    case kKindMotion: p.flags = CompVisible(prop, L"pointlight") ? kOn : 0; return true;
    default: return false;
    }
}

void Write(void* prop, const N::PropVerbStatePayload& p, bool join) {
    const bool on = (p.flags & kOn) != 0;
    switch (p.kind) {
    case kKindDuc: {
        // A quack of the host's count; a joiner's snapshot only takes the count.
        const auto it = g_quacks.find(p.eid);
        const bool fresh = !join && (it == g_quacks.end() ? p.flags != 0 : it->second != p.flags);
        g_quacks[p.eid] = p.flags;
        if (fresh) Sound(prop, L"qwak", true);
        return;
    }
    case kKindLlama:
        // The host's scare: its cry and its light while `h`.
        if (GetBool(prop, L"h") == on) return;
        if (bool* const b = BoolAt(prop, L"h")) *b = on;
        if (on) Sound(prop, L"audio", true);
        SetVisible(prop, L"pointlight", on);
        return;
    case kKindDream:
        if (GetBool(prop, L"isevil") == on) return;
        if (bool* const b = BoolAt(prop, L"isevil")) *b = on;
        Run0(prop, L"upd");
        return;
    case kKindMotion:
        // Its own timer clicks as the light it is shown turns.
        if (CompVisible(prop, L"pointlight") != on) SetVisible(prop, L"pointlight", on);
        return;
    default: return;
    }
}

bool Valid(const N::PropVerbStatePayload& p) {
    if (p.granted != 0 || p.value != 0) return false;
    return p.kind == kKindDuc || p.flags <= kOn;  // a duck's flags are its quacks, as a byte counts them
}

bool OwnsVerb(uint8_t op) { return op == kOpQuack; }
float ReachOf(uint8_t op) { return op == kOpQuack ? kReachCm : 0.f; }

// HOST: a client's quack of a duck, its sender in reach of it: the host's copy quacks, and its count moves. No argument.
bool Judge(N::Session& s, uint8_t slot, void* prop, const N::PropVerbAskPayload& p) {
    const uint32_t eid = EidOf(prop);
    if (p.op != kOpQuack || p.arg[0] || p.arg[1] || p.arg[2] || KindOf(prop) != kKindDuc) {
        Refuse(s, slot, eid, Why::BadOp, prop);
        return true;
    }
    Sound(prop, L"qwak", true);
    ++CountsRef().ran;
    UE_LOGI("prop_verb: HOST slot %u's quack of duck eid %u ran", static_cast<unsigned>(slot), eid);
    Changed(prop);
    return true;
}

// CLIENT: a duck's hops are the host's. Its begin play's loop comes back from each delay with no Blueprint frame calling
// (the latent resume), and its tick's fall-out teleport runs per frame: both refused, so only the host's copy hops (and
// crosses as the prop's motion). A use's quack is asked of the host, whose quacks every peer plays.
sg::Verdict OnDucGraphPre(const sg::Call& c) {
    if (!Live() || c.callerObject) return sg::Verdict::Run;
    ++CountsRef().refusedHere;
    return sg::Verdict::Cancel;
}
sg::Verdict OnDucUsePre(const sg::Call& c) {
    if (!Live() || !c.object || c.object == Applying() || !IsKind(c.object, kDuc) || ActionOf(c) != kActUse)
        return sg::Verdict::Run;
    return AskOrRun(c.object, kOpQuack) ? sg::Verdict::Cancel : sg::Verdict::Run;
}

// CLIENT: a duck's tick, a llama's scare (the host's roll: its launch crosses as the prop's motion, its cry and light as
// its `h`), a dream plush's evil and a motion light's light are the host's.
sg::Verdict OnRefusePre(const sg::Call&) { return Live() ? sg::Verdict::Cancel : sg::Verdict::Run; }

// EVERY PEER: a dream plush's sphere sets this machine's dream odds for whoever enters it; only this machine's own
// player's entry and leaving count (another player's body sets its own machine's).
sg::Verdict OnDreamPre(const sg::Call& c) {
    if (!IsHost() && !IsClient()) return sg::Verdict::Run;
    void* const other = ObjectParam(c, L"OtherActor");
    if (!other || other == coop::players::Registry::Get().Local()) return sg::Verdict::Run;
    ++CountsRef().refusedHere;
    return sg::Verdict::Cancel;
}

const Watch kWatches[] = {
    {&kRowDucGraph, kTagDucGraph, &OnDucGraphPre, nullptr},
    {&kRowDucTick, kTagDucTick, &OnRefusePre, nullptr},
    {&kRowDucUse, kTagDucUse, &OnDucUsePre, nullptr},
    {&kRowLlamaCheck, kTagLlamaCheck, &OnRefusePre, nullptr},
    {&kRowDreamIn, kTagDreamIn, &OnDreamPre, nullptr},
    {&kRowDreamOut, kTagDreamOut, &OnDreamPre, nullptr},
    {&kRowDreamFire, kTagDreamFire, &OnRefusePre, nullptr},
    {&kRowDreamWater, kTagDreamWater, &OnRefusePre, nullptr},
    {&kRowMotionSense, kTagMotionSense, &OnRefusePre, nullptr},
};
constexpr const wchar_t* kWatchName = L"the duck, the llama, the dream plush and the motion light";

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
    g_quacks.clear();
    g_quacking.clear();
}

}  // namespace

const Family kDuckLlama{.name = L"the duck, the llama, the dream plush and the motion light",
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
