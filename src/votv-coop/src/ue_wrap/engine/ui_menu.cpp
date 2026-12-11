// ue_wrap/engine/ui_menu.cpp -- see ue_wrap/engine/ui_menu.h.

#include "ue_wrap/engine/ui_menu.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/world_singleton.h"

namespace ue_wrap::ui_menu {

namespace R = ue_wrap::reflection;
namespace prof = ue_wrap::profile;

// ui_menu_C::Tick(FGeometry, float): ProcessEvent-dispatched while the menu is visible.
UE_FACT_FN(kRowTick, "ui_menu", L"ui_menu_C", L"Tick", Declared);

namespace {

void*   g_tickFn = nullptr;
// isPause is a packed bool: the byte offset and the bit mask, resolved once on the menu class (a miss is
// latched, not repeated). Game thread.
int32_t g_isPauseOff = -1;
uint8_t g_isPauseMask = 0;
bool    g_isPauseTried = false;

inline bool IsPauseBit(void* menu) {
    return (*(reinterpret_cast<uint8_t*>(menu) + g_isPauseOff) & g_isPauseMask) != 0;
}

}  // namespace

const facts::Function& TickRow() { return kRowTick; }

void* TickFn() {
    if (g_tickFn) return g_tickFn;
    void* cls = ue_wrap::object_index::ClassByName(prof::name::UiMenuClass);
    if (!cls) return nullptr;
    g_tickFn = facts::ResolveOn(kRowTick, cls).Fn();
    return g_tickFn;
}

bool ResolveIsPause(void* menuCls) {
    if (g_isPauseOff >= 0) return true;
    if (g_isPauseTried) return false;
    g_isPauseTried = true;
    int32_t off = -1;
    uint8_t mask = 0;
    if (!R::FindBoolProperty(menuCls, prof::name::UiMenuIsPauseProp, off, mask)) return false;
    g_isPauseMask = mask;
    g_isPauseOff = off;
    return true;
}

int32_t IsPauseOffset() { return g_isPauseOff; }

void* GamemodeMenu() {
    // mainGamemode_C creates the widget once at BeginPlay and assigns the field
    // (mainGamemode.cpp:4620-4624), the field the game itself reads to open the pause menu
    // (mainPlayer.cpp:2316, gamemode->pause_mainMenu).
    // One class, one layout: the lookup is made once and a miss is latched with it.
    static int32_t s_off = -1;
    static bool s_tried = false;
    void* gm = ue_wrap::world_singleton::Gamemode();
    if (!gm) return nullptr;
    if (!s_tried) {
        s_tried = true;
        s_off = R::FindPropertyOffset(R::ClassOf(gm), L"pause_mainMenu");
        if (s_off < 0)
            UE_LOGW("ui_menu: mainGamemode_C has no pause_mainMenu field -- no menu reference");
    }
    if (s_off < 0) return nullptr;
    // A fresh read off the live gamemode: bare IsLive is the contract.
    void* menu = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(gm) + s_off);
    return (menu && R::IsLive(menu)) ? menu : nullptr;
}

bool IsPauseInstance(void* menu) {
    if (!menu) return false;
    // Once the offset is resolved the class is not asked for again: the menu's own tick calls this per frame.
    if (g_isPauseOff < 0 && !ResolveIsPause(R::ClassOf(menu))) return false;
    return IsPauseBit(menu);
}

void* PauseMenu() {
    // The gamemode's menu is the pause menu only in a game level, where the menu widget sets
    // isPause at construction (ui_menu.cpp:301); in the "menu" level it is the main menu (:326).
    void* menu = GamemodeMenu();
    return IsPauseInstance(menu) ? menu : nullptr;
}

}  // namespace ue_wrap::ui_menu
