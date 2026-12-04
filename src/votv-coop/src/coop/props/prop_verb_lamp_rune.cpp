// coop/props/prop_verb_lamp_rune.cpp -- the prop verb lane's arir lamp (prop_arirLamp_C), rune (prop_rune_C) and
// dodecahedron (prop_dodec_C), and their subclasses.
//
// Each of these changed on the machine that worked it alone. 0.9.0n prop_arirLamp_C: actionOptionIndex action 4 switches
// it, its own `open` playing its timeline toward `opened` (it slides open or shut). prop_rune_C: its use is its grab,
// which its altar listens for (`grabbed`); `active` is its lights. prop_dodec_C: its anger is fire damage, which only the
// host decides, so the host's wakes (`isactive`, its glow `eff_doohickey`); its lift and its shots are the host's.
//
// A client's lamp switch and rune grab are asked of the host, which runs action 4 on its own copy for the asker's body, so
// the host's rune (and the altar that listens to it) is the only one that answers. The core's sweep names the lamp's
// `opened`, the rune's `active` and the dodecahedron's `isactive` to every client: the lamp slides, the rune's lights go
// out, the dodecahedron glows.

#include "prop_verb_internal.h"  // co-located private header

#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <cstdint>
#include <iterator>

namespace coop::prop_verb_sync::internal {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowLampUse, "prop_verb_sync", L"prop_arirLamp_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowRuneUse, "prop_verb_sync", L"prop_rune_C", L"actionOptionIndex", Declared);
constexpr int kTagLampUse = 0x50565306, kTagRuneUse = 0x50565307;  // 'PVS'

constexpr const wchar_t* kLamp = L"prop_arirLamp_C";
constexpr const wchar_t* kRune = L"prop_rune_C";
constexpr const wchar_t* kDodec = L"prop_dodec_C";
constexpr const wchar_t* kClasses[] = {kLamp, kRune, kDodec, nullptr};
constexpr uint8_t kKindLamp = 5, kKindRune = 6, kKindDodec = 7;
constexpr uint8_t kOpLamp = 10, kOpRune = 11;
constexpr uint8_t kActUse = 4;
constexpr uint8_t kOn = 1;  // the lamp's `opened`, the rune's `active`, the dodecahedron's `isactive`
constexpr float kReachCm = 400.f;

bool g_installed = false;
bool g_settled = false;

const wchar_t* FlagOf(uint8_t kind) {
    return kind == kKindLamp ? L"opened" : kind == kKindRune ? L"active" : kind == kKindDodec ? L"isactive" : nullptr;
}

uint8_t KindOf(void* prop) {
    return IsKind(prop, kLamp) ? kKindLamp : IsKind(prop, kRune) ? kKindRune : IsKind(prop, kDodec) ? kKindDodec : 0;
}
bool OwnsKind(uint8_t kind) { return kind >= kKindLamp && kind <= kKindDodec; }

bool Read(void* prop, N::PropVerbStatePayload& p) {
    const wchar_t* const flag = FlagOf(KindOf(prop));
    if (!flag) return false;
    p.flags = GetBool(prop, flag) ? kOn : 0;
    p.value = 0;
    return true;
}

void Write(void* prop, const N::PropVerbStatePayload& p, bool /*join: each is its look either way*/) {
    const bool on = (p.flags & kOn) != 0;
    if (p.kind == kKindLamp) {
        // The lamp slides open or shut (its own `open` plays its timeline toward `opened`).
        if (GetBool(prop, L"opened") == on) return;
        if (bool* const b = BoolAt(prop, L"opened")) *b = on;
        Run0(prop, L"open");
    } else if (p.kind == kKindRune) {
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(prop), L"SetActive"));
        if (f.valid() && f.Set<bool>(L"active", on)) ue_wrap::Call(prop, f);
    } else {
        // The host's woken dodecahedron's glow; its lift and its shots are the host's.
        if (bool* const b = BoolAt(prop, L"isactive")) *b = on;
        void* const c = Comp(prop, L"eff_doohickey");
        ue_wrap::ParamFrame f(c ? R::FindDispatchFunctionCached(R::ClassOf(c), L"SetActive") : nullptr);
        if (f.valid() && f.Set<bool>(L"bNewActive", on)) ue_wrap::Call(c, f);
    }
}

bool Valid(const N::PropVerbStatePayload& p) { return p.flags <= kOn && p.granted == 0 && p.value == 0; }

bool OwnsVerb(uint8_t op) { return op == kOpLamp || op == kOpRune; }
float ReachOf(uint8_t op) { return OwnsVerb(op) ? kReachCm : 0.f; }

// HOST: a client's lamp switch or rune grab, its sender in reach of it: action 4 runs on the host's copy for the asker's
// body. Neither takes an argument.
bool Judge(N::Session& s, uint8_t slot, void* prop, const N::PropVerbAskPayload& p) {
    const uint32_t eid = EidOf(prop);
    const uint8_t kind = KindOf(prop);
    if (p.arg[0] || p.arg[1] || p.arg[2] || (p.op == kOpLamp && kind != kKindLamp) || (p.op == kOpRune && kind != kKindRune)) {
        Refuse(s, slot, eid, Why::BadOp, prop);
        return true;
    }
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(prop), L"actionOptionIndex"));
    if (f.valid() && f.Set<void*>(L"player", BodyOf(slot)) && f.Set<uint8_t>(L"action", kActUse)) ue_wrap::Call(prop, f);
    ++CountsRef().ran;
    UE_LOGI("prop_verb: HOST slot %u's %hs of eid %u ran", static_cast<unsigned>(slot),
            p.op == kOpLamp ? "arir lamp switch" : "rune grab", eid);
    Changed(prop);
    return true;
}

// CLIENT: an arir lamp's switch and a rune's grab are the host's (the rune's grab is what its altar listens for).
sg::Verdict OnLampUsePre(const sg::Call& c) {
    if (!Live() || !c.object || c.object == Applying() || !IsKind(c.object, kLamp) || ActionOf(c) != kActUse)
        return sg::Verdict::Run;
    return AskOrRun(c.object, kOpLamp) ? sg::Verdict::Cancel : sg::Verdict::Run;
}
sg::Verdict OnRuneUsePre(const sg::Call& c) {
    if (!Live() || !c.object || c.object == Applying() || !IsKind(c.object, kRune)) return sg::Verdict::Run;
    return AskOrRun(c.object, kOpRune) ? sg::Verdict::Cancel : sg::Verdict::Run;
}

const Watch kWatches[] = {{&kRowLampUse, kTagLampUse, &OnLampUsePre, nullptr},
                          {&kRowRuneUse, kTagRuneUse, &OnRuneUsePre, nullptr}};

void Install() {
    if (g_installed) return;
    g_installed = true;
    InstallWatches(kWatches, std::size(kWatches), L"the arir lamp and the rune");
}

bool Settle() {
    if (!g_settled) g_settled = SettleWatches(kWatches, std::size(kWatches), L"the arir lamp and the rune");
    return g_settled;
}

}  // namespace

const Family kLampRune{.name = L"the arir lamp, the rune and the dodecahedron",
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
                       .settle = &Settle};

}  // namespace coop::prop_verb_sync::internal
