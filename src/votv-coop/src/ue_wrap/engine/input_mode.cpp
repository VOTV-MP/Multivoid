// ue_wrap/engine/input_mode.cpp -- see ue_wrap/engine/input_mode.h.

#include "ue_wrap/engine/input_mode.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <cstdint>

namespace ue_wrap::input_mode {
namespace {

namespace R = reflection;

// The Blueprint libraries' static functions dispatch on the library's default object, which never moves; held once found
// (a miss is asked again).
void* Cdo(void*& slot, const wchar_t* cls) {
    if (!slot) slot = R::FindClassDefaultObject(cls);
    return slot;
}

void* LibraryFn(void* cdo, const wchar_t* name) {
    return cdo ? R::FindDispatchFunctionCached(R::ClassOf(cdo), name) : nullptr;
}

void* g_widgetLib = nullptr;
void* g_statics = nullptr;

// The bit's byte and mask on the controller's class, from the reflected bool property; held per class, since a cover reads
// the cursor each tick.
R::BoolOffset g_cursor{L"bShowMouseCursor"};

bool CursorBit(void* pc, int32_t& byteOff, uint8_t& mask) {
    if (!pc || !R::IsLive(pc)) return false;
    return g_cursor.Of(pc, byteOff, mask);
}

}  // namespace

void* LocalPlayerController() {
    void* const cdo = Cdo(g_statics, L"GameplayStatics");
    void* const fn = LibraryFn(cdo, L"GetPlayerController");
    void* const ctx = ue_wrap::engine::GetWorldContext();
    if (!fn || !ctx) return nullptr;
    ParamFrame f(fn);
    if (!f.Set<void*>(L"WorldContextObject", ctx) || !f.Set<int32_t>(L"PlayerIndex", 0)) return nullptr;
    return Call(cdo, f) ? f.Get<void*>(L"ReturnValue") : nullptr;
}

bool SetUiOnly(void* playerController, void* focusWidget) {
    void* const cdo = Cdo(g_widgetLib, L"WidgetBlueprintLibrary");
    void* const fn = LibraryFn(cdo, L"SetInputMode_UIOnlyEx");
    if (!playerController || !fn) return false;
    ParamFrame f(fn);
    f.Set<void*>(L"PlayerController", playerController);
    f.Set<void*>(L"InWidgetToFocus", focusWidget);
    f.Set<uint8_t>(L"InMouseLockMode", 0);   // EMouseLockMode::DoNotLock
    return Call(cdo, f);
}

bool SetGameOnly(void* playerController) {
    void* const cdo = Cdo(g_widgetLib, L"WidgetBlueprintLibrary");
    void* const fn = LibraryFn(cdo, L"SetInputMode_GameOnly");
    if (!playerController || !fn) return false;
    ParamFrame f(fn);
    f.Set<void*>(L"PlayerController", playerController);
    return Call(cdo, f);
}

bool SetCursorShown(void* playerController, bool shown) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!CursorBit(playerController, off, mask)) return false;
    auto* b = reinterpret_cast<uint8_t*>(playerController) + off;
    *b = shown ? static_cast<uint8_t>(*b | mask) : static_cast<uint8_t>(*b & ~mask);
    return true;
}

bool CursorShown(void* playerController, bool& shown) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!CursorBit(playerController, off, mask)) return false;
    shown = (*(reinterpret_cast<const uint8_t*>(playerController) + off) & mask) != 0;
    return true;
}

}  // namespace ue_wrap::input_mode
