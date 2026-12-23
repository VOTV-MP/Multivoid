// ue_wrap/actors/toolgun.cpp -- see ue_wrap/actors/toolgun.h.

#include "ue_wrap/actors/toolgun.h"

#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"

#include <cstdint>

namespace ue_wrap::toolgun {

namespace R = ue_wrap::reflection;

namespace {

// The gun's menu and, in it, where the picked tool class sits. The class is in a Blueprint struct, whose member names
// carry a GUID tail. Asked at each press, a person's act.
struct Menu {
    uint8_t* menu = nullptr;
    int32_t classOff = -1;  // the picked class, from the menu's start
};
bool MenuOf(void* toolgun, Menu& out) {
    static R::InstanceOffset s_menu{L"spawnmenu"};
    if (!toolgun) return false;
    const int32_t menuOff = s_menu.Of(toolgun);
    if (menuOff < 0) return false;
    void* const menu = *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(toolgun) + menuOff);
    if (!menu || !R::IsLive(menu)) return false;
    void* const menuClass = R::ClassOf(menu);
    const int32_t dataOff = R::FindPropertyOffset(menuClass, L"toolData");
    void* const dataType = R::PropertyInnerStruct(menuClass, L"toolData");
    const int32_t classOff = dataType ? R::FindPropertyOffsetByPrefix(dataType, L"object_") : -1;
    if (dataOff < 0 || classOff < 0) return false;
    out.menu = static_cast<uint8_t*>(menu);
    out.classOff = dataOff + classOff;
    return true;
}

}  // namespace

bool ReadPressTools(void* toolgun, PressTools& out) {
    static R::InstanceOffset s_pending{L"toolObject"};
    Menu menu;
    if (!MenuOf(toolgun, menu)) return false;
    const int32_t pendingOff = s_pending.Of(toolgun);
    if (pendingOff < 0) return false;
    void* const pending = *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(toolgun) + pendingOff);
    out.picked = *reinterpret_cast<void* const*>(menu.menu + menu.classOff);
    out.pending = pending && R::IsLive(pending) ? R::ClassOf(pending) : nullptr;
    return true;
}

bool WritePick(void* toolgun, void* toolClass, const wchar_t* spawnName) {
    Menu menu;
    if (!toolClass || !MenuOf(toolgun, menu)) return false;
    const int32_t nameOff = R::FindPropertyOffset(R::ClassOf(menu.menu), L"toolgunSpawn");
    if (nameOff < 0) return false;
    const R::FName name = ue_wrap::fname_utils::StringToFName(spawnName);
    *reinterpret_cast<void**>(menu.menu + menu.classOff) = toolClass;
    *reinterpret_cast<R::FName*>(menu.menu + nameOff) = name;
    return true;
}

}  // namespace ue_wrap::toolgun
