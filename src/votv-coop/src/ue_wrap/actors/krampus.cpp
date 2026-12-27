// ue_wrap/actors/krampus.cpp -- see ue_wrap/actors/krampus.h.

#include "ue_wrap/actors/krampus.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/world/votv_lib.h"

#include <cstdint>

namespace ue_wrap::krampus {
namespace {

namespace R = ue_wrap::reflection;

constexpr uint8_t kHintKind = 1;  // the enum_notifyType the class passes

R::InstanceOffset g_stabPlayer{L"stabPlayer"};

}  // namespace

bool ShowArrivalHint(void* krampus) { return ue_wrap::votv_lib::AddHint(L"Krampus is here", kHintKind, krampus); }

bool ShowTo(void* krampus, void* player) {
    if (!krampus || !player) return false;
    ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(krampus), L"SetOwner"));
    return f.valid() && f.Set<void*>(L"NewOwner", player) && Call(krampus, f);
}

bool ReadStabPlayer(void* krampus, void*& player) {
    const int32_t off = krampus ? g_stabPlayer.Of(krampus) : -1;
    if (off < 0) return false;
    player = *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(krampus) + off);
    return true;
}

bool WriteStabPlayer(void* krampus, void* player) {
    return krampus && ue_wrap::field_io::WriteObjectProperty(krampus, L"stabPlayer", player);
}

}  // namespace ue_wrap::krampus
