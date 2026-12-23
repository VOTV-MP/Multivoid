// ue_wrap/actors/funguy.cpp -- see ue_wrap/actors/funguy.h.

#include "ue_wrap/actors/funguy.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/sdk_profile.h"

#include <cstddef>
#include <cstdint>

namespace ue_wrap::funguy {
namespace {

namespace P = profile;
namespace R = reflection;

void* LiveAt(void* base, size_t off) {
    void* const v = *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(base) + off);
    return v && R::IsLive(v) ? v : nullptr;
}

void* Mesh(void* funguy) { return funguy && R::IsLive(funguy) ? LiveAt(funguy, P::off::ACharacter_Mesh) : nullptr; }
void* Anim(void* funguy) {
    void* const mesh = Mesh(funguy);
    return mesh ? LiveAt(mesh, P::off::USkeletalMesh_AnimScriptInstance) : nullptr;
}

// The byte holding `obj`'s bool `name`, with its bit in `mask`; null when it has none.
uint8_t* BoolByte(void* obj, const wchar_t* name, uint8_t& mask) {
    int32_t off = -1;
    if (!obj || !R::IsLive(obj) || !R::FindBoolProperty(R::ClassOf(obj), name, off, mask) || off < 0) return nullptr;
    return static_cast<uint8_t*>(obj) + off;
}
bool ReadBool(void* obj, const wchar_t* name) {
    uint8_t mask = 0;
    const uint8_t* const b = BoolByte(obj, name, mask);
    return b && (*b & mask) != 0;
}

int32_t* VoiceSlot(void* funguy) {
    const int32_t off = funguy && R::IsLive(funguy) ? R::FindPropertyOffset(R::ClassOf(funguy), L"voicemode") : -1;
    return off >= 0 ? reinterpret_cast<int32_t*>(static_cast<uint8_t*>(funguy) + off) : nullptr;
}

}  // namespace

bool Is(void* actor) {
    return actor && R::IsLive(actor) && R::NameEquals(R::NameOf(R::ClassOf(actor)), P::name::NpcClass_Funguy);
}

bool Landed(void* funguy) { return ReadBool(funguy, L"landed"); }
bool Awoken(void* funguy) { return ReadBool(funguy, L"awoken"); }
bool InGround(void* funguy) { return ReadBool(Anim(funguy), L"inground"); }

int VoiceMode(void* funguy) {
    const int32_t* const v = VoiceSlot(funguy);
    return v ? *v : -1;
}

bool ApplyBeginPlayPresentation(void* funguy) {
    static R::InstanceOffset s_arm(L"springarm");
    void* const mesh = Mesh(funguy);
    const int32_t off = mesh ? s_arm.Of(funguy) : -1;
    void* const arm = off >= 0 ? LiveAt(funguy, static_cast<size_t>(off)) : nullptr;
    if (arm) {
        ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(mesh), L"K2_AttachToComponent"));
        if (f.valid() && f.Set<void*>(L"Parent", arm) && f.Set<uint8_t>(L"LocationRule", 0) &&
            f.Set<uint8_t>(L"RotationRule", 0) && f.Set<uint8_t>(L"ScaleRule", 0) &&
            f.Set<bool>(L"bWeldSimulatedBodies", true) && Call(mesh, f))
            return true;
    }
    static bool said = false;
    if (!said) UE_LOGW("funguy: a copy's mesh was not attached to its spring arm (arm=%d) -- said once", arm ? 1 : 0);
    said = true;
    return false;
}

bool LeaveGround(void* funguy) {
    uint8_t mask = 0;
    uint8_t* const b = BoolByte(Anim(funguy), L"inground", mask);
    if (!b) return false;
    *b = static_cast<uint8_t>(*b & ~mask);
    return true;
}

bool PlayVoice(void* funguy, int mode) {
    int32_t* const v = VoiceSlot(funguy);
    if (!v || mode < 0 || mode >= kVoiceModes) return false;
    *v = mode;
    ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(funguy), L"setVoice"));
    return f.valid() && Call(funguy, f);
}

}  // namespace ue_wrap::funguy
