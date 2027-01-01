// coop/dev/atv_eject_acts.cpp -- see coop/dev/atv_eject_acts.h.

#include "atv_eject_acts.h"

#include "coop/player/hand_item.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"

namespace coop::dev::atv_eject_acts {
namespace {

namespace R = ue_wrap::reflection;

constexpr float          kDamage = 200.f;        // above any durability: FMax(x,0) = 0 -> ejectWheel
constexpr uint8_t        kTakeSpareAction = 7;   // the radial option that hands out the spare
constexpr const wchar_t* kWheelClass = L"prop_atvWheel_C";

}  // namespace

bool KnockOff(void* actor, int32_t wheel, std::string* why) {
    void* cls = R::FindClass(L"ATV_C");
    void* fnGetTire = cls ? R::FindFunction(cls, L"getTire") : nullptr;
    void* fnDamage = cls ? R::FindFunction(cls, L"damageWheel") : nullptr;
    if (!fnGetTire || !fnDamage) {
        *why = "getTire or damageWheel did not resolve";
        return false;
    }
    ue_wrap::ParamFrame tireFrame(fnGetTire);
    tireFrame.Set(L"index", wheel);
    if (!ue_wrap::Call(actor, tireFrame)) {
        *why = "the getTire call failed";
        return false;
    }
    void* component = tireFrame.Get<void*>(L"ReturnValue");
    if (!component) {
        *why = "getTire returned no wheel";
        return false;
    }
    ue_wrap::ParamFrame dmgFrame(fnDamage);
    dmgFrame.Set(L"index", wheel);
    dmgFrame.Set(L"damage", kDamage);
    dmgFrame.Set(L"component", component);
    if (!ue_wrap::Call(actor, dmgFrame)) {
        *why = "the damageWheel call failed";
        return false;
    }
    return true;
}

bool TakeSpare(void* player, void* actor) {
    void* fn = R::FindFunction(R::ClassOf(actor), L"actionOptionIndex");
    if (!fn) return false;
    ue_wrap::ParamFrame f(fn);
    return f.valid() && f.Set<void*>(L"player", player) && f.Set<uint8_t>(L"action", kTakeSpareAction) &&
           ue_wrap::Call(actor, f);
}

bool FitHeld(void* actor, void* held, int32_t wheel, float durability) {
    void* fn = R::FindFunction(R::ClassOf(actor), L"putTire");
    const int32_t dur = R::FindPropertyOffset(R::ClassOf(held), L"durability");
    if (!fn || dur < 0) return false;
    *reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(held) + dur) = durability;
    ue_wrap::ParamFrame f(fn);
    return f.valid() && f.Set<int32_t>(L"index", wheel) && f.Set<void*>(L"wheelObject", held) &&
           ue_wrap::Call(actor, f);
}

int WheelProps() {
    int n = 0;
    for (void* a : R::FindObjectsByClass(kWheelClass))
        if (a && R::IsLive(a) && !R::NameStartsWith(R::NameOf(a), L"Default__") && !coop::hand_item::IsHandAxisActor(a))
            ++n;
    return n;
}

}  // namespace coop::dev::atv_eject_acts
