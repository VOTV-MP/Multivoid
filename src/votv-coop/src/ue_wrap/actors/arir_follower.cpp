// ue_wrap/actors/arir_follower.cpp -- see ue_wrap/actors/arir_follower.h.

#include "ue_wrap/actors/arir_follower.h"

#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/creature_presenter.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_anim.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/facts/function_row.h"

#include <cstring>

namespace ue_wrap::arir_follower {
namespace {

namespace R = ue_wrap::reflection;
namespace P = ue_wrap::profile;
namespace E = ue_wrap::engine;

UE_FACT_FN(kRowGraph, "follower_host", L"npc_arirFollower_C", L"ExecuteUbergraph_npc_arirFollower", Declared);
UE_FACT_FN(kRowPickup, "follower_host", L"npc_arirFollower_C", L"pickup", Declared);
UE_FACT_FN(kRowPickupAnim, "follower_host", L"npc_arirFollower_C", L"pickupAnimm", Declared);

constexpr float   kReachCm = 100.f;      // both overlaps of the graph
constexpr float   kTraceRadiusCm = 5.f;
constexpr int32_t kMaxTypes = 8;         // the class's object-type arrays hold a few each
constexpr int32_t kMaxOverlap = 128;

constexpr const wchar_t* kHandsMontagePath =
    L"/Game/meshes/viewmodel/FP_crowbarNoSound_Skeleton_Montage.FP_crowbarNoSound_Skeleton_Montage";

// Where one class's bodies keep what is read here. An offset is held for one class at a time, and three classes run the
// graph at once, so each has its own.
struct Fields {
    void*             cls = nullptr;
    R::InstanceOffset throwHands{L"throwHands"};
    R::InstanceOffset throwingProp{L"throwingProp"};
    R::InstanceOffset target{L"specificTarget"};
    R::InstanceOffset subPawn{L"subPawn"};
    R::InstanceOffset stolenThing{L"stolenThing"};  // the slapper's alone
    R::InstanceOffset objectTypes{L"obj"};  // what the rob pass overlaps
    R::InstanceOffset shoveTypes{L"objD"};  // what the shove overlaps
    R::BoolOffset     slapped{L"slapped"};
};
constexpr size_t kClasses = 3;
Fields g_fields[kClasses];

// A class loaded anew takes the place of one of the three; the offsets check their class themselves.
Fields& FieldsOf(void* follower) {
    static size_t s_next = 0;
    void* const cls = R::ClassOf(follower);
    for (Fields& f : g_fields)
        if (f.cls == cls) return f;
    Fields& f = g_fields[s_next];
    s_next = (s_next + 1) % kClasses;
    f.cls = cls;
    return f;
}

bool Same(const R::FName& a, const R::FName& b) {
    return a.ComparisonIndex == b.ComparisonIndex && a.Number == b.Number;
}

// The actors the follower's own overlap answers about its place, over the object types its array `types` holds.
int32_t Overlap(void* follower, R::InstanceOffset& types, void** out, int32_t maxOut) {
    const int32_t off = types.Of(follower);
    if (off < 0) return 0;
    ue_wrap::field_io::TArrayView view{};
    std::memcpy(&view, static_cast<const uint8_t*>(follower) + off, sizeof(view));
    if (!view.data || view.num <= 0 || view.num > kMaxTypes) return 0;
    FVector at{};
    int32_t count = 0;
    if (!E::TryGetActorLocation(follower, at)) return 0;
    const bool asked = ue_wrap::trace::SphereOverlapActors(follower, at, kReachCm, view.data, view.num, nullptr, 0,
                                                           out, maxOut, &count);
    return asked ? count : 0;
}

}  // namespace

const ue_wrap::facts::Function& GraphRow() { return kRowGraph; }
const ue_wrap::facts::Function& PickupRow() { return kRowPickup; }

bool IsFollowerOrPigBeater(void* actor) {
    static const R::FName s_follower = ue_wrap::fname_utils::StringToFName(P::name::NpcClass_ArirFollower);
    static const R::FName s_pigBeater = ue_wrap::fname_utils::StringToFName(P::name::NpcClass_AriralPigBeater);
    void* const cls = actor ? R::ClassOf(actor) : nullptr;
    return cls && (Same(R::NameOf(cls), s_follower) || Same(R::NameOf(cls), s_pigBeater));
}

bool RunsGraph(void* actor) {
    static const R::FName s_slapper = ue_wrap::fname_utils::StringToFName(P::name::NpcClass_ArirSlapper);
    void* const cls = actor ? R::ClassOf(actor) : nullptr;
    return cls && (IsFollowerOrPigBeater(actor) || Same(R::NameOf(cls), s_slapper));
}

bool ReadThrowingProp(void* follower, void*& prop) {
    const int32_t off = follower ? FieldsOf(follower).throwingProp.Of(follower) : -1;
    if (off < 0) return false;
    std::memcpy(&prop, static_cast<const uint8_t*>(follower) + off, sizeof(prop));
    return true;
}

void* SpecificTarget(void* follower) {
    const int32_t off = follower ? FieldsOf(follower).target.Of(follower) : -1;
    void* target = nullptr;
    if (off >= 0) std::memcpy(&target, static_cast<const uint8_t*>(follower) + off, sizeof(target));
    return target && R::IsLive(target) ? target : nullptr;
}

void* SubPawn(void* follower) {
    const int32_t off = follower ? FieldsOf(follower).subPawn.Of(follower) : -1;
    void* body = nullptr;
    if (off >= 0) std::memcpy(&body, static_cast<const uint8_t*>(follower) + off, sizeof(body));
    return body && R::IsLive(body) ? body : nullptr;
}

void* StolenThing(void* slapper) {
    const int32_t off = slapper ? FieldsOf(slapper).stolenThing.Of(slapper) : -1;
    void* thing = nullptr;
    if (off >= 0) std::memcpy(&thing, static_cast<const uint8_t*>(slapper) + off, sizeof(thing));
    return thing && R::IsLive(thing) ? thing : nullptr;
}

bool ReadSlapped(void* follower, bool& slapped) {
    int32_t byte = 0;
    uint8_t mask = 0;
    if (!follower || !FieldsOf(follower).slapped.Of(follower, byte, mask)) return false;
    slapped = (static_cast<const uint8_t*>(follower)[byte] & mask) != 0;
    return true;
}

int32_t PlayersWithinReach(void* follower, void** out, int32_t maxOut) {
    static const R::FName s_player = ue_wrap::fname_utils::StringToFName(P::name::MainPlayerClass);
    if (!follower) return 0;
    void* near[kMaxOverlap];
    const int32_t n = Overlap(follower, FieldsOf(follower).objectTypes, near, kMaxOverlap);
    int32_t found = 0;
    for (int32_t i = 0; i < n && found < maxOut; ++i) {
        void* const cls = near[i] ? R::ClassOf(near[i]) : nullptr;
        if (cls && Same(R::NameOf(cls), s_player)) out[found++] = near[i];
    }
    return found;
}

bool MeetPlayer(void* graph, uint8_t* locals, void* player) {
    static R::LocalOffset s_met{L"K2Node_DynamicCast_AsMain_Player"};
    const int32_t off = locals ? s_met.Of(graph) : -1;
    if (off < 0) return false;
    std::memcpy(locals + off, &player, sizeof(player));
    return true;
}

bool RunGraph(void* follower, int32_t entry) {
    const ue_wrap::facts::Resolved fn = ue_wrap::facts::Resolve(kRowGraph);
    if (!fn) return false;
    ParamFrame f(fn.Fn());
    return f.valid() && f.Set<int32_t>(L"EntryPoint", entry) && Call(follower, f);
}

bool IsHidden(void* follower) {
    static R::BoolOffset s_hidden{L"bHidden"};
    int32_t byte = 0;
    uint8_t mask = 0;
    if (follower && s_hidden.Of(follower, byte, mask) && (static_cast<const uint8_t*>(follower)[byte] & mask)) return true;
    void* const mesh = ue_wrap::anim::CharacterMesh(follower);
    bool visible = true, hidden = false;
    E::ReadComponentVisible(mesh, visible);
    E::ReadComponentHiddenInGame(mesh, hidden);
    return !mesh || !visible || hidden;
}

std::wstring WornMaterial(void* follower) {
    void* const mesh = ue_wrap::anim::CharacterMesh(follower);
    void* const fn = mesh ? R::FindDispatchFunctionCached(R::ClassOf(mesh), L"GetMaterial") : nullptr;
    if (!fn) return L"?";
    ParamFrame f(fn);
    if (!f.valid() || !f.Set<int32_t>(L"ElementIndex", 0) || !Call(mesh, f)) return L"?";
    void* const worn = f.Get<void*>(L"ReturnValue");
    return worn ? R::ToString(R::NameOf(worn)) : L"none";
}

int32_t ListAll(void** out, int32_t maxOut) {
    struct Found {
        void**  out;
        int32_t max;
        int32_t n = 0;
    } found{out, maxOut};
    for (const wchar_t* name : {P::name::NpcClass_ArirFollower, P::name::NpcClass_AriralPigBeater, P::name::NpcClass_ArirSlapper}) {
        void* const cls = ue_wrap::object_index::ClassByName(name);
        if (!cls) continue;
        ue_wrap::object_index::ForEachInstance(cls, [](void* ctx, void* obj, int32_t) {
            auto* const f = static_cast<Found*>(ctx);
            if (f->n >= f->max || !obj || !R::IsLive(obj) || R::IsDefaultObject(obj)) return;
            for (int32_t i = 0; i < f->n; ++i)
                if (f->out[i] == obj) return;
            f->out[f->n++] = obj;
        }, &found);
    }
    return found.n;
}

bool SeesPlayer(void* follower, void* player) {
    static constexpr uint8_t kStatDyn[] = {0, 1};  // the game's obj_statDyn: WorldStatic, WorldDynamic
    FVector from{}, to{};
    ue_wrap::trace::Hit hit{};
    return E::TryGetActorLocation(follower, from) && E::TryGetActorLocation(player, to) &&
           ue_wrap::trace::SphereHitForObjects(follower, from, to, kTraceRadiusCm, kStatDyn, 2, nullptr, 0, &hit) &&
           !hit.blocked;
}

int32_t ThingsWithinShove(void* follower, void** out, int32_t maxOut) {
    return follower ? Overlap(follower, FieldsOf(follower).shoveTypes, out, maxOut) : 0;
}

bool Pickup(void* follower, void* prop, bool& taken) {
    taken = false;
    const ue_wrap::facts::Resolved fn = ue_wrap::facts::Resolve(kRowPickup);
    if (!fn) return false;
    ParamFrame f(fn.Fn());
    if (!f.valid()) return false;
    f.Set<void*>(L"InputPin", prop);
    if (!Call(follower, f)) return false;
    taken = f.Get<uint8_t>(L"NewParam") != 0;
    return true;
}

bool PickupAnim(void* follower) {
    const ue_wrap::facts::Resolved fn = ue_wrap::facts::Resolve(kRowPickupAnim);
    if (!fn) return false;
    ParamFrame f(fn.Fn());  // no params
    if (!f.valid()) return false;
    return Call(follower, f);
}

bool HearSwing(void* follower) {
    ParamFrame f(follower ? R::FindDispatchFunctionCached(R::ClassOf(follower), L"playerSwing") : nullptr);  // no params
    return f.valid() && Call(follower, f);
}

bool PlayHandsIdle(void* follower) {
    const int32_t off = follower ? FieldsOf(follower).throwHands.Of(follower) : -1;
    if (off < 0) return false;
    void* hands = nullptr;
    std::memcpy(&hands, static_cast<const uint8_t*>(follower) + off, sizeof(hands));
    return ue_wrap::creature_presenter::PlayMontage(hands, ue_wrap::asset_load::LoadObjectByPath(kHandsMontagePath),
                                                    0.5f, 0.f, ue_wrap::fname_utils::StringToFName(L"idle"));
}

}  // namespace ue_wrap::arir_follower
