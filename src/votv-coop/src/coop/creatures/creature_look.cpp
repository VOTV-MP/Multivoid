// coop/creatures/creature_look.cpp -- see creature_look.h.

#include "creature_look.h"

#include "coop/element/mirror_defer.h"  // the host's words about a copy

#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine_anim.h"
#include "ue_wrap/engine/engine_component.h"  // SetSkeletalMesh

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace coop::creature_look {
namespace {

namespace B = coop::npc_mirror_brain;
namespace R = ue_wrap::reflection;
namespace T = coop::creature_show_table;

// Where a look's property sits, once per class and look.
struct LookAt {
    void* cls;
    const B::Look* look;
    int32_t offset;
    uint8_t mask;  // of a bool; 0 for another kind
};
std::vector<LookAt> g_lookAt;

// The object that holds the look's property: the creature, its mesh component, or that mesh's animation instance.
void* HolderOf(void* creature, const B::Look& look) {
    if (look.where == B::Look::Where::Actor) return creature;
    void* const mesh = ue_wrap::anim::CharacterMesh(creature);
    return look.where == B::Look::Where::Mesh ? mesh : ue_wrap::anim::RunningAnimInstance(mesh);
}

// Whether the look is one of the actor's own flags, which every actor has and the copy's join hide holds too.
bool ActorFlag(const B::Look& look) {
    return look.kind == B::Look::Kind::ActorHidden || look.kind == B::Look::Kind::ActorSolid;
}

// The look's property on `target`'s class; null when the class does not have it.
const LookAt* PlaceOf(void* target, const B::Look& look) {
    void* const cls = R::ClassOf(target);
    if (!cls) return nullptr;
    for (const LookAt& at : g_lookAt)
        if (at.cls == cls && at.look == &look) return at.offset < 0 ? nullptr : &at;
    LookAt at{cls, &look, -1, 0};
    if (look.kind == B::Look::Kind::Int || look.kind == B::Look::Kind::Float || look.kind == B::Look::Kind::Asset) {
        at.offset = R::FindPropertyOffset(cls, look.property);
    } else {
        const wchar_t* const name = look.kind == B::Look::Kind::ActorHidden  ? L"bHidden"
                                    : look.kind == B::Look::Kind::ActorSolid ? L"bActorEnableCollision"
                                                                             : look.property;
        if (!R::FindBoolProperty(cls, name, at.offset, at.mask)) at.offset = -1;
    }
    g_lookAt.push_back(at);
    return at.offset < 0 ? nullptr : &g_lookAt.back();
}

void* ObjectAt(void* target, int32_t offset) {
    return *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(target) + offset);
}

// The asset `value` put on the copy: nothing when it is there already. A mesh is worn through the engine, and the
// family's presentation is set up again for it, as a BeginPlay would not be: nothing it starts is started again.
bool WriteAsset(void* mirror, const B::Family& family, const B::Look& look, void* asset) {
    void* const target = HolderOf(mirror, look);
    const LookAt* const at = target && asset ? PlaceOf(target, look) : nullptr;
    if (!at) return false;
    if (ObjectAt(target, at->offset) == asset) return true;
    if (look.where != B::Look::Where::Mesh)
        return ue_wrap::field_io::WriteObjectProperty(target, look.property, asset);
    if (!ue_wrap::engine::SetSkeletalMesh(target, asset)) return false;
    return !family.setUp || family.setUp(mirror, /*adopted=*/true);
}

}  // namespace

bool Read(void* creature, const B::Look& look, const T::Lists* lists, int32_t& out) {
    void* const target = ActorFlag(look) ? creature : HolderOf(creature, look);
    const LookAt* const at = target ? PlaceOf(target, look) : nullptr;
    if (!at) return false;
    const uint8_t* const value = static_cast<uint8_t*>(target) + at->offset;
    if (look.kind == B::Look::Kind::Int) {
        std::memcpy(&out, value, sizeof(out));
    } else if (look.kind == B::Look::Kind::Float) {
        float number = 0.f;
        std::memcpy(&number, value, sizeof(number));
        if (!std::isfinite(number)) return false;
        // Held inside the row's range and not refused: a hit can take an armour below zero, and that says it is gone.
        out = static_cast<int32_t>(
            std::clamp(std::ceil(number), static_cast<float>(look.min), static_cast<float>(look.max)));
    } else if (look.kind == B::Look::Kind::Asset) {
        const int index = lists ? T::AssetIndex(*lists, ObjectAt(target, at->offset)) : -1;
        if (index < 0 || lists->assets[index].kind != look.asset) return false;
        out = index;
    } else {
        out = (*value & at->mask) != 0 ? 1 : 0;
    }
    return true;
}

bool Write(void* mirror, uint32_t eid, const B::Family& family, const B::Look& look, int32_t value, void* asset) {
    if (look.kind == B::Look::Kind::ActorHidden) {
        coop::mirror_defer::SetHostHidden(eid, mirror, value != 0);
    } else if (look.kind == B::Look::Kind::ActorSolid) {
        coop::mirror_defer::SetHostSolid(eid, mirror, value != 0);
    } else if (look.kind == B::Look::Kind::Asset) {
        if (!WriteAsset(mirror, family, look, asset)) return false;
    } else {
        void* const target = HolderOf(mirror, look);
        namespace F = ue_wrap::field_io;
        const bool written =
            target && (look.kind == B::Look::Kind::Bool    ? F::WriteBoolProperty(target, look.property, value != 0)
                       : look.kind == B::Look::Kind::Float ? F::WriteFloatProperty(target, look.property,
                                                                                   static_cast<float>(value))
                                                           : F::WriteIntProperty(target, look.property, value));
        if (!written) return false;
    }
    return !look.after || ue_wrap::component_calls::CallParamlessNamed(mirror, look.after);
}

void Forget() { g_lookAt.clear(); }

}  // namespace coop::creature_look
