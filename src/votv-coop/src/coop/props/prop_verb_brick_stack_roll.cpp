// coop/props/prop_verb_brick_stack_roll.cpp -- the prop verb lane's brick stack (prop_container_brickstack_C) and toilet roll
// (prop_toiletPaperRoll_C), and their subclasses.
//
// A brick stack's `bricks` and a toilet roll's `sheets`, which the host action family (coop/props/prop_act_hostact) counts:
// a client's action 4 on either is the host's to run, and the core's sweep names the count to every player, whose copy takes
// it. The count's low byte is the state's flags, so a change of the count is a change.
//
// 0.9.0n prop_toiletPaperRoll_C: a poo striking it (its own hit event) destroys both and spawns an explosion; each copy struck
// its own poo, and a client's explosion is dissolved. Only the host's strike runs: its explosion and both ends reach every
// player. No verb.

#include "prop_verb_internal.h"  // co-located private header

#include "coop/net/protocol.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <cstdint>
#include <iterator>

namespace coop::prop_verb_sync::internal {
namespace {

namespace N  = coop::net;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowRollHit, "prop_verb_sync", L"prop_toiletPaperRoll_C",
           L"BndEvt__prop_poo_physicsImpact_K2Node_ComponentBoundEvent_1_hitEvent__DelegateSignature", Declared);
constexpr int kTagRollHit = 0x5056532E;

constexpr const wchar_t* kStack = L"prop_container_brickstack_C";
constexpr const wchar_t* kRoll = L"prop_toiletPaperRoll_C";
constexpr const wchar_t* kClasses[] = {kStack, kRoll, nullptr};
constexpr uint8_t kKindStack = 26, kKindRoll = 27;
constexpr int32_t kCountMax = 65535;  // a bound on a stack's bricks or a roll's sheets

bool g_settled = false;

const wchar_t* CountOf(uint8_t kind) { return kind == kKindStack ? L"bricks" : L"sheets"; }

// ---- the family's table entries ----

uint8_t KindOf(void* prop) { return IsKind(prop, kStack) ? kKindStack : IsKind(prop, kRoll) ? kKindRoll : 0; }
bool OwnsKind(uint8_t kind) { return kind == kKindStack || kind == kKindRoll; }

bool Read(void* prop, N::PropVerbStatePayload& p) {
    // Its count, the low byte its state.
    const int32_t* const n = IntAt(prop, CountOf(p.kind));
    p.value = n ? *n : 0;
    p.flags = static_cast<uint8_t>(p.value & 0xFF);
    return true;
}

void Write(void* prop, const N::PropVerbStatePayload& p, bool /*join: a count is its look either way*/) {
    if (int32_t* const n = IntAt(prop, CountOf(p.kind))) *n = p.value;
}

bool Valid(const N::PropVerbStatePayload& p) {
    return p.granted == 0 && p.value >= 0 && p.value <= kCountMax && p.flags == static_cast<uint8_t>(p.value & 0xFF);
}

// ---- the watch ----

// CLIENT: a poo's strike of a toilet roll is the host's alone.
sg::Verdict OnRollHitPre(const sg::Call&) {
    if (!Live()) return sg::Verdict::Run;
    ++CountsRef().refusedHere;
    return sg::Verdict::Cancel;
}

const Watch kWatches[] = {
    {&kRowRollHit, kTagRollHit, &OnRollHitPre, nullptr},
};

void Install() {
    static bool s_installed = false;
    if (s_installed) return;
    s_installed = true;
    InstallWatches(kWatches, std::size(kWatches), L"the brick stack and the toilet roll");
}

bool Settle() {
    if (g_settled) return true;
    g_settled = SettleWatches(kWatches, std::size(kWatches), L"the brick stack and the toilet roll");
    return g_settled;
}

}  // namespace

const Family kBrickStackRoll{.name = L"the brick stack and the toilet roll",
                             .classes = kClasses,
                             .kindOf = &KindOf,
                             .ownsKind = &OwnsKind,
                             .read = &Read,
                             .write = &Write,
                             .valid = &Valid,
                             .swept = true,
                             .flagsOnly = true,
                             .install = &Install,
                             .settle = &Settle};

}  // namespace coop::prop_verb_sync::internal
