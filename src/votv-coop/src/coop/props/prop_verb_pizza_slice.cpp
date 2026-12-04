// coop/props/prop_verb_pizza_slice.cpp -- the prop verb lane's pizza and a food's slice.
//
// 0.9.0n prop_pizza_C: actionOptionIndex action 10 or 11 flips `open` and plays its box's lid (whose notify sets
// `opened`); action 4, while `opened`, feeds the player, takes one from `health` (its slices), runs updSlices and, at none
// left, pizzaEaten. The save keeps `open` and `health`; loadData replays openAnim. A food's `slice` (the kitchen knife's
// left use calls it through int_objects) spawns what it cuts into (a raw steak's four patties, a carrot's piece and seed)
// and destroys the food: declared by prop_cookingFood_C, the raw steak, the carrot, the fish, the cheese wedge, both
// cooked potatoes and the blood gib.
//
// Pizza: a client's lid and bite run on its copy (the bite feeds its own player) and are told to the host, which plays the
// lid or takes the slice on its own copy and names the pizza (its lid and slices) to every player. Slice: a client's slice
// of a keyed food is refused on its copy and asked of the host, which runs `slice` on its own copy: the pieces are
// host-born and reach every player, and the food's end is the host's destroy. Cut on the client, the pieces stood on that
// client alone while the food went for everyone. A food is of no family: the slice names it as a target.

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

UE_FACT_FN(kRowPizzaAction, "prop_verb_sync", L"prop_pizza_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowSliceFood, "prop_verb_sync", L"prop_cookingFood_C", L"slice", Declared);
UE_FACT_FN(kRowSliceSteak, "prop_verb_sync", L"prop_cookingFood_rawSteak_C", L"slice", Declared);
UE_FACT_FN(kRowSliceCarrot, "prop_verb_sync", L"prop_carrot_C", L"slice", Declared);
UE_FACT_FN(kRowSliceFish, "prop_verb_sync", L"prop_fish_C", L"slice", Declared);
UE_FACT_FN(kRowSliceCheese, "prop_verb_sync", L"prop_food_cheese_c_C", L"slice", Declared);
UE_FACT_FN(kRowSlicePotato, "prop_verb_sync", L"prop_food_potatoCooked_C", L"slice", Declared);
UE_FACT_FN(kRowSlicePotatoH, "prop_verb_sync", L"prop_food_potatoCooked_h_C", L"slice", Declared);
UE_FACT_FN(kRowSliceGib, "prop_verb_sync", L"prop_bloodGib_C", L"slice", Declared);
constexpr int kTagPizzaAction = 0x50565323;
// One tag per class whose `slice` is watched, kTagSlice up to kTagSlice + 7.
constexpr int kTagSlice = 0x50565324;

constexpr const wchar_t* kPizza = L"prop_pizza_C";
constexpr const wchar_t* kClasses[] = {kPizza, nullptr};
// The classes that declare a `slice` of their own; a class beneath one runs its parent's.
constexpr const wchar_t* kSliceable[] = {L"prop_cookingFood_C", L"prop_carrot_C", L"prop_fish_C", L"prop_food_cheese_c_C",
                                         L"prop_food_potatoCooked_C", L"prop_bloodGib_C"};
constexpr uint8_t kKindPizza = 23;
constexpr uint8_t kOpLid = 21, kOpBite = 22, kOpSlice = 23;
constexpr uint8_t kActLid = 10;    // the box's lid verb (10 or 11 flip `open`)
constexpr int32_t kMaxHealth = 0x7F;  // the slices left ride in the flags' upper seven bits
constexpr float kReachCm = 400.f;

void* g_pizza = nullptr;    // CLIENT: the pizza whose action is running, and its lid and slices before it
bool g_pizzaOpen = false;
int32_t g_pizzaHealth = 0;
bool g_installed = false;
bool g_settled = false;

bool Sliceable(void* o) {
    for (const wchar_t* cls : kSliceable)
        if (IsKind(o, cls)) return true;
    return false;
}

// ---- the family's table entries ----

uint8_t KindOf(void* prop) { return IsKind(prop, kPizza) ? kKindPizza : 0; }
bool OwnsKind(uint8_t kind) { return kind == kKindPizza; }

// Its lid, as `open` names it, and its slices left.
bool Read(void* prop, N::PropVerbStatePayload& p) {
    if (!IsKind(prop, kPizza)) return false;
    const int32_t* const h = IntAt(prop, L"health");
    p.value = h ? *h : 0;
    p.flags = static_cast<uint8_t>((GetBool(prop, L"open") ? 1 : 0) | ((p.value & kMaxHealth) << 1));
    return true;
}

void Write(void* prop, const N::PropVerbStatePayload& p, bool /*join: the lid and slices are its look either way*/) {
    const bool open = (p.flags & 1) != 0;
    if (bool* const o = BoolAt(prop, L"open"); o && *o != open) {
        *o = open;
        Run0(prop, L"openAnim");
    }
    if (int32_t* const h = IntAt(prop, L"health"); h && *h != p.value) {
        *h = p.value;
        Run0(prop, L"updSlices");
    }
}

// The lid bit and the slices left, which the flags' upper bits repeat.
bool Valid(const N::PropVerbStatePayload& p) {
    return p.granted == 0 && p.value >= 0 && p.value <= kMaxHealth && (p.flags >> 1) == p.value;
}

bool OwnsVerb(uint8_t op) { return op >= kOpLid && op <= kOpSlice; }
bool Targets(void* prop, uint8_t op) { return op == kOpSlice && Sliceable(prop); }
float ReachOf(uint8_t) { return kReachCm; }

// HOST: a pizza's lid or bite, or a food's slice, its sender in reach of it. None takes an argument.
bool Judge(N::Session& s, uint8_t slot, void* prop, const N::PropVerbAskPayload& p) {
    const uint32_t eid = EidOf(prop);
    const bool pizza = IsKind(prop, kPizza);
    const bool bad = p.arg[0] || p.arg[1] || p.arg[2] || (p.op == kOpSlice ? !Sliceable(prop) : !pizza);
    if (bad) {
        Refuse(s, slot, eid, Why::BadOp, prop);
        return true;
    }
    if (p.op == kOpSlice) {
        Run0(prop, L"slice");  // its pieces are host-born and its end the host's destroy, both of which reach every peer
        ++CountsRef().ran;
        UE_LOGI("prop_verb: HOST slot %u's slice of food eid %u ran", static_cast<unsigned>(slot), eid);
        return true;
    }
    if (p.op == kOpLid) {
        // The box's own lid verb, as that player's press: `open` flips and the lid plays.
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(prop), L"actionOptionIndex"));
        if (f.valid() && f.Set<void*>(L"player", BodyOf(slot)) && f.Set<uint8_t>(L"action", kActLid)) ue_wrap::Call(prop, f);
    } else {
        // The slice the client ate: its food was its own player's, the pizza is the host's.
        int32_t* const h = IntAt(prop, L"health");
        if (!h || *h <= 0) {
            Refuse(s, slot, eid, Why::NotNow, prop);  // eaten
            return true;
        }
        *h -= 1;
        Run0(prop, L"updSlices");
        if (*h <= 0) Run0(prop, L"pizzaEaten");
    }
    ++CountsRef().ran;
    UE_LOGI("prop_verb: HOST slot %u's %hs of pizza eid %u ran", static_cast<unsigned>(slot), p.op == kOpLid ? "lid" : "bite",
            eid);
    Changed(prop);
    return true;
}

// ---- the watches ----

// CLIENT: its own lid and bite run here (the bite feeds its own player); what they changed is told to the host, which
// does it on its copy and names the pizza to every player.
sg::Verdict OnPizzaActionPre(const sg::Call& c) {
    if (Live() && IsKind(c.object, kPizza)) {
        g_pizza = c.object;
        g_pizzaOpen = GetBool(c.object, L"open");
        const int32_t* const h = IntAt(c.object, L"health");
        g_pizzaHealth = h ? *h : 0;
    }
    return sg::Verdict::Run;
}
void OnPizzaActionPost(const sg::Call& c) {
    if (!Live() || !c.object || c.object != g_pizza || !IsKind(c.object, kPizza)) return;
    g_pizza = nullptr;
    if (GetBool(c.object, L"open") != g_pizzaOpen) Ask(c.object, kOpLid);
    const int32_t* const h = IntAt(c.object, L"health");
    if (h && *h < g_pizzaHealth) Ask(c.object, kOpBite);
}

// CLIENT: a food's slice is the host's: what it cuts into is born on the host and reaches every player, and the food's
// end is the host's destroy. A food with no element id yet is cut here.
sg::Verdict OnSlicePre(const sg::Call& c) {
    if (!Live() || !c.object) return sg::Verdict::Run;
    return AskOrRun(c.object, kOpSlice) ? sg::Verdict::Cancel : sg::Verdict::Run;
}

const Watch kWatches[] = {
    {&kRowPizzaAction, kTagPizzaAction, &OnPizzaActionPre, &OnPizzaActionPost},
    {&kRowSliceFood, kTagSlice, &OnSlicePre, nullptr},
    {&kRowSliceSteak, kTagSlice + 1, &OnSlicePre, nullptr},
    {&kRowSliceCarrot, kTagSlice + 2, &OnSlicePre, nullptr},
    {&kRowSliceFish, kTagSlice + 3, &OnSlicePre, nullptr},
    {&kRowSliceCheese, kTagSlice + 4, &OnSlicePre, nullptr},
    {&kRowSlicePotato, kTagSlice + 5, &OnSlicePre, nullptr},
    {&kRowSlicePotatoH, kTagSlice + 6, &OnSlicePre, nullptr},
    {&kRowSliceGib, kTagSlice + 7, &OnSlicePre, nullptr},
};
constexpr const wchar_t* kName = L"the pizza and a food's slice";

void Install() {
    if (g_installed) return;
    g_installed = true;
    InstallWatches(kWatches, std::size(kWatches), kName);
}

bool Settle() {
    if (!g_settled) g_settled = SettleWatches(kWatches, std::size(kWatches), kName);
    return g_settled;
}

void Reset() {
    g_pizza = nullptr;
    g_pizzaOpen = false;
    g_pizzaHealth = 0;
}

}  // namespace

const Family kPizzaSlice{.name = kName,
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
                         .targets = &Targets,
                         .reachOf = &ReachOf,
                         .install = &Install,
                         .settle = &Settle,
                         .reset = &Reset};

}  // namespace coop::prop_verb_sync::internal
