// ue_wrap/actors/toolgun.cpp -- see ue_wrap/actors/toolgun.h.

#include "ue_wrap/actors/toolgun.h"

#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"

#include <cstdint>

namespace ue_wrap::toolgun {

namespace R = ue_wrap::reflection;

bool ReadPressTools(void* toolgun, PressTools& out) {
    static R::InstanceOffset s_menu{L"spawnmenu"};
    static R::InstanceOffset s_pending{L"toolObject"};
    if (!toolgun) return false;
    const int32_t menuOff = s_menu.Of(toolgun);
    const int32_t pendingOff = s_pending.Of(toolgun);
    if (menuOff < 0 || pendingOff < 0) return false;
    const uint8_t* const gun = static_cast<const uint8_t*>(toolgun);
    void* const menu = *reinterpret_cast<void* const*>(gun + menuOff);
    if (!menu || !R::IsLive(menu)) return false;
    // The class sits in a Blueprint struct, whose member names carry a GUID tail. Asked at each press, a person's act.
    void* const menuClass = R::ClassOf(menu);
    const int32_t dataOff = R::FindPropertyOffset(menuClass, L"toolData");
    void* const dataType = R::PropertyInnerStruct(menuClass, L"toolData");
    const int32_t classOff = dataType ? R::FindPropertyOffsetByPrefix(dataType, L"object_") : -1;
    if (dataOff < 0 || classOff < 0) return false;
    void* const pending = *reinterpret_cast<void* const*>(gun + pendingOff);
    out.picked = *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(menu) + dataOff + classOff);
    out.pending = pending && R::IsLive(pending) ? R::ClassOf(pending) : nullptr;
    return true;
}

}  // namespace ue_wrap::toolgun
