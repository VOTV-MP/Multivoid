// ue_wrap/engine/engine_player_verbs.cpp -- see ue_wrap/engine/engine_player_verbs.h.

#include "ue_wrap/engine/engine_player_verbs.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/hit_result.h"
#include "ue_wrap/facts/function_row.h"

#include <cstdint>
#include <vector>

namespace ue_wrap::engine {
namespace {

namespace R = reflection;

UE_FACT_FN(kRowForceDrop, "follower_host", L"mainPlayer_C", L"forceDrop", Declared);
UE_FACT_FN(kRowSimulateDrop, "roll_act", L"mainPlayer_C", L"simulateDrop", Declared);

// The verb as `player`'s class dispatches it, memoised per class by the reflection layer.
void* VerbOf(void* player, const wchar_t* name) {
    if (!player || !R::IsLive(player)) return nullptr;
    void* cls = R::ClassOf(player);
    return cls ? R::FindDispatchFunctionCached(cls, name) : nullptr;
}

}  // namespace

bool InvokeAddDamage(void* player, void* actor, float damage, const FVector& impact) {
    void* fn = VerbOf(player, L"addDamage");
    if (!fn) return false;
    ParamFrame f(fn);
    if (!f.valid()) return false;
    f.Set<void*>(L"actor", actor);
    f.Set<float>(L"damage", damage);
    f.Set<FVector>(L"impact", impact);
    return Call(player, f);
}

bool InvokePunch(void* player, const FVector& fullBody, const FVector& boneImp, const wchar_t* boneName,
                 float damage, const FVector& damageLocation) {
    void* fn = VerbOf(player, L"punch");
    if (!fn) return false;
    ParamFrame f(fn);
    if (!f.valid()) return false;
    const R::FName bone = boneName ? fname_utils::StringToFName(boneName) : R::FName{};
    f.Set<FVector>(L"fullBody", fullBody);
    f.Set<FVector>(L"boneImp", boneImp);
    f.SetRaw(L"bn1", &bone, sizeof(bone));
    f.Set<float>(L"damage", damage);
    f.Set<FVector>(L"damageLocation", damageLocation);
    return Call(player, f);
}

bool InvokeMainPlayerAttack(void* player, bool* hitOut, hit_result::Hit* struckOut) {
    void* fn = VerbOf(player, L"attack");
    if (!fn) return false;
    ParamFrame f(fn);  // the out parameters start zeroed
    if (!f.valid()) return false;
    if (!Call(player, f)) return false;
    if (hitOut) *hitOut = f.Get<uint8_t>(L"hit") != 0;
    if (struckOut) {
        *struckOut = hit_result::Hit{};
        const int32_t bytes = R::FindParamSize(fn, L"OutputPin");
        std::vector<uint8_t> raw(bytes > 0 ? static_cast<size_t>(bytes) : 0);
        if (!raw.empty() && f.GetRaw(L"OutputPin", raw.data(), bytes)) hit_result::Parse(raw.data(), bytes, struckOut);
    }
    return true;
}

bool InvokeMainPlayerAttack(void* player) { return InvokeMainPlayerAttack(player, nullptr, nullptr); }

bool InvokeMainPlayerIgnite(void* player, float fuel) {
    void* fn = VerbOf(player, L"ignite");
    if (!fn) return false;
    ParamFrame f(fn);
    if (!f.valid()) return false;
    f.Set<float>(L"fuel", fuel);
    return Call(player, f);
}

bool InvokeMainPlayerExtinguishFire(void* player) {
    void* fn = VerbOf(player, L"extinguishFire");
    if (!fn) return false;
    ParamFrame f(fn);  // no params
    if (!f.valid()) return false;
    return Call(player, f);
}

bool InvokeMainPlayerForceDrop(void* player) {
    if (!player || !R::IsLive(player)) return false;
    const facts::Resolved fn = facts::ResolveOn(kRowForceDrop, R::ClassOf(player));
    if (!fn) return false;
    ParamFrame f(fn.Fn());  // no params
    if (!f.valid()) return false;
    return Call(player, f);
}

bool InvokeMainPlayerSimulateDrop(void* player, bool dontWakeup, bool place, bool dontCollect) {
    if (!player || !R::IsLive(player)) return false;
    const facts::Resolved fn = facts::ResolveOn(kRowSimulateDrop, R::ClassOf(player));
    if (!fn) return false;
    ParamFrame f(fn.Fn());
    return f.valid() && f.Set<bool>(L"dontWakeup", dontWakeup) && f.Set<bool>(L"place", place) &&
           f.Set<bool>(L"dontCollect", dontCollect) && Call(player, f);
}

bool InvokeMainPlayerKill(void* player) {
    void* fn = VerbOf(player, L"kill");
    if (!fn) return false;
    ParamFrame f(fn);  // no params
    if (!f.valid()) return false;
    return Call(player, f);
}

}  // namespace ue_wrap::engine
