// coop/creatures/creature_look.cpp -- see creature_look.h.

#include "creature_look.h"

#include "coop/element/mirror_defer.h"  // SetHostHidden

#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine_anim.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace coop::creature_look {
namespace {

namespace B = coop::npc_mirror_brain;
namespace R = ue_wrap::reflection;

// Where a look's property sits, once per class and look.
struct LookAt {
    void* cls;
    const B::Look* look;
    int32_t offset;
    uint8_t mask;  // of a bool; 0 for a number
};
std::vector<LookAt> g_lookAt;

// The object that holds the look's property: the creature, or its mesh's animation instance.
void* HolderOf(void* creature, const B::Look& look) {
    if (look.where != B::Look::Where::Anim) return creature;
    static R::InstanceOffset s_mesh{L"Mesh"};
    const int32_t mesh = s_mesh.Of(creature);
    return mesh < 0 ? nullptr
                    : ue_wrap::anim::AnimInstanceOf(
                          *reinterpret_cast<void**>(static_cast<uint8_t*>(creature) + mesh));
}

}  // namespace

bool Read(void* creature, const B::Look& look, int32_t& out) {
    void* const target = look.kind == B::Look::Kind::ActorHidden ? creature : HolderOf(creature, look);
    void* const cls = target ? R::ClassOf(target) : nullptr;
    if (!cls) return false;
    const LookAt* found = nullptr;
    for (const LookAt& at : g_lookAt)
        if (at.cls == cls && at.look == &look) found = &at;
    if (!found) {
        LookAt at{cls, &look, -1, 0};
        if (look.kind == B::Look::Kind::Int || look.kind == B::Look::Kind::Float) {
            at.offset = R::FindPropertyOffset(cls, look.property);
        } else {
            const wchar_t* const name = look.kind == B::Look::Kind::ActorHidden ? L"bHidden" : look.property;
            if (!R::FindBoolProperty(cls, name, at.offset, at.mask)) at.offset = -1;
        }
        g_lookAt.push_back(at);
        found = &g_lookAt.back();
    }
    if (found->offset < 0) return false;
    const uint8_t* const value = static_cast<uint8_t*>(target) + found->offset;
    if (look.kind == B::Look::Kind::Int) {
        std::memcpy(&out, value, sizeof(out));
    } else if (look.kind == B::Look::Kind::Float) {
        float number = 0.f;
        std::memcpy(&number, value, sizeof(number));
        if (!std::isfinite(number)) return false;
        // Held inside the row's range and not refused: a hit can take an armour below zero, and that says it is gone.
        out = static_cast<int32_t>(
            std::clamp(std::ceil(number), static_cast<float>(look.min), static_cast<float>(look.max)));
    } else {
        out = (*value & found->mask) != 0 ? 1 : 0;
    }
    return true;
}

bool Write(void* mirror, uint32_t eid, const B::Look& look, int32_t value) {
    if (look.kind == B::Look::Kind::ActorHidden) {
        coop::mirror_defer::SetHostHidden(eid, mirror, value != 0);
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
