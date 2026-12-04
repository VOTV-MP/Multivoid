// coop/props/prop_verb_banana_food_box.cpp -- the prop verb lane's leftover of an eaten banana (prop_food_banana_C) or food
// box (prop_foodBox_C).
//
// 0.9.0n: a banana's `eaten` spawns its husk (prop_bananaHusk_C, a slip hazard) where it was; a food box's spawns the empty
// box (prop_C, `g_foodbox`). Neither calls its parent's. It runs on the eater's machine: a client's leftover is the host's to
// make. A client's `eaten` of either is refused there and asked of the host, ahead of the eat's commit on the one lane; the
// host spawns the leftover where the world food stands, or at the eater for a food eaten from the hand (its hand item is no
// world prop, so the ask names no prop). The host's own eats leave theirs as before. No state.

#include "prop_verb_internal.h"  // co-located private header

#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/world_singleton.h"

#include <cstdint>
#include <iterator>
#include <string>

namespace coop::prop_verb_sync::internal {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowBananaEaten, "prop_verb_sync", L"prop_food_banana_C", L"eaten", Declared);
UE_FACT_FN(kRowFoodBoxEaten, "prop_verb_sync", L"prop_foodBox_C", L"eaten", Declared);
constexpr int kTagBananaEaten = 0x5056532F, kTagFoodBoxEaten = 0x50565330;

constexpr const wchar_t* kBanana = L"prop_food_banana_C";
constexpr const wchar_t* kFoodBox = L"prop_foodBox_C";
constexpr uint8_t kOpLeftover = 26;
constexpr uint8_t kLeftBanana = 1, kLeftFoodBox = 2;  // arg[0]
constexpr float kReachCm = 400.f;

bool g_settled = false;

bool OwnsVerb(uint8_t op) { return op == kOpLeftover; }
bool Targetless(uint8_t op) { return op == kOpLeftover; }

// HOST: a client's eaten banana or food box: its leftover spawned where the food is (its world copy, still standing ahead of
// the eat's commit) or, eaten from the hand, at the eater (its hand holding that food).
bool Judge(N::Session& s, uint8_t slot, void*, const N::PropVerbAskPayload& p) {
    const uint8_t kind = p.arg[0];
    if ((kind != kLeftBanana && kind != kLeftFoodBox) || p.arg[1] || p.arg[2]) {
        Refuse(s, slot, p.eid, Why::BadOp, nullptr);  // an unknown leftover
        return true;
    }
    const wchar_t* const foodCls = kind == kLeftBanana ? kBanana : kFoodBox;
    const bool world = p.eid != 0;
    void* const food = world ? EL::LiveActorOfType(static_cast<EL::ElementId>(p.eid), EL::ElementType::Prop) : nullptr;
    void* const body = BodyOf(slot);
    ue_wrap::FVector at{}, by{};
    const bool ok = body && E::TryGetActorLocation(body, by) &&               // a body
                    (!world || IsKind(food, foodCls)) &&                       // such a food
                    (world || coop::hand_item::HeldClassIsA(slot, foodCls));  // or it in its hand
    bool reach = ok;
    if (ok && world) {
        E::TryGetActorLocation(food, at);
        const float dx = at.X - by.X, dy = at.Y - by.Y, dz = at.Z - by.Z;
        reach = dx * dx + dy * dy + dz * dz <= kReachCm * kReachCm;
    }
    if (!ok || !reach) {
        Refuse(s, slot, p.eid, Why::NotNow, nullptr);
        return true;
    }
    if (!world) at = by;
    void* const gamemode = ue_wrap::world_singleton::Gamemode();
    void* const fn = gamemode ? R::FindFunction(R::ClassOf(gamemode), L"spawnPropThroughGamemode") : nullptr;
    ue_wrap::ParamFrame f(fn);
    const R::FName row = ue_wrap::fname_utils::StringToFName(kind == kLeftBanana ? L"banana_p" : L"g_foodbox");
    const ue_wrap::FTransform xform = ue_wrap::MakeTransform(at);
    const bool made = f.valid() && f.SetRaw(L"prop", &row, sizeof(row)) && f.SetRaw(L"InputPin", &xform, sizeof(xform)) &&
                      f.Set<int32_t>(L"Amount", 1) && ue_wrap::Call(gamemode, f);
    ++CountsRef().ran;
    UE_LOGI("prop_verb: HOST slot %u's eaten %hs left its %hs (ok=%d)", static_cast<unsigned>(slot),
            kind == kLeftBanana ? "banana" : "food box", kind == kLeftBanana ? "husk" : "empty box", made ? 1 : 0);
    return true;
}

// ---- the watches ----

// CLIENT: a banana or food box eaten here leaves its leftover on the host; the ask goes ahead of the eat's commit on the one
// lane. A food eaten from the hand has no element id: its ask names no prop.
sg::Verdict OnEatenPre(const sg::Call& c) {
    if (!Live()) return sg::Verdict::Run;
    const uint8_t kind = c.tag == kTagBananaEaten ? kLeftBanana : kLeftFoodBox;
    const uint32_t eid = EidOf(c.object);
    if (Ask(eid ? c.object : nullptr, kOpLeftover, kind))
        UE_LOGI("prop_verb: CLIENT a %hs eaten (eid %u) -- its leftover asked of the host",
                kind == kLeftBanana ? "banana" : "food box", eid);
    return sg::Verdict::Cancel;
}

const Watch kWatches[] = {
    {&kRowBananaEaten, kTagBananaEaten, &OnEatenPre, nullptr},
    {&kRowFoodBoxEaten, kTagFoodBoxEaten, &OnEatenPre, nullptr},
};

void Install() {
    static bool s_installed = false;
    if (s_installed) return;
    s_installed = true;
    InstallWatches(kWatches, std::size(kWatches), L"the banana and the food box");
}

bool Settle() {
    if (g_settled) return true;
    g_settled = SettleWatches(kWatches, std::size(kWatches), L"the banana and the food box");
    return g_settled;
}

}  // namespace

const Family kBananaFoodBox{.name = L"the banana and the food box",
                            .judge = &Judge,
                            .ownsVerb = &OwnsVerb,
                            .targetless = &Targetless,
                            .install = &Install,
                            .settle = &Settle};

}  // namespace coop::prop_verb_sync::internal
