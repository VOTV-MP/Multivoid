// ui/host_tools/spawn_menu_guest.cpp -- see ui/host_tools/spawn_menu_guest.h.

#include "ui/host_tools/spawn_menu_guest.h"

#include "coop/cheats/cheat_run.h"
#include "coop/dev/dev_gate.h"
#include "coop/player/players_registry.h"
#include "coop/text/utf8_codec.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/spawn_menu.h"
#include "ue_wrap/facts/function_row.h"

#include <string>
#include <vector>

namespace ui::host_tools::spawn_menu_guest {
namespace {

namespace SM = ue_wrap::spawn_menu;
namespace sg = ue_wrap::script_gate;

// A catalog slot's click (uicomp_spawnmenuSlot.cpp: with Alt held it sets the toolgun's spawner and hints it, else it
// calls the menu's spawn()), and the page's layout, which shows every slot of the page again.
UE_FACT_FN(kRowSlotClick, "spawn_menu_guest", L"uicomp_spawnmenuSlot_C",
           L"BndEvt__Button_41_K2Node_ComponentBoundEvent_0_OnButtonClickedEvent__DelegateSignature", Declared);
UE_FACT_FN(kRowPageList, "spawn_menu_guest", L"ui_spawnmenu_C", L"setPageList", Declared);
constexpr int kTagSlotClick = 0x534D4743;  // 'SMGC'
constexpr int kTagPageList = 0x534D4750;   // 'SMGP'

bool g_armed = false;
ue_wrap::CachedObjRef g_trimmed;                   // the menu widget the refused slots were collected from
std::vector<ue_wrap::CachedObjRef> g_refused;      // its slots of the rows a player is not offered

bool Guest() { return !coop::dev_gate::Allowed(); }
bool RowRefused(const wchar_t* row) { return !coop::cheats::ItemOpenToPlayers(coop::text::ToUtf8(row)); }

void HideRefused() {
    for (const ue_wrap::CachedObjRef& slot : g_refused)
        if (void* const w = slot.Get()) ue_wrap::engine::SetWidgetVisibility(w, 1);
}

sg::Verdict OnSlotClick(const sg::Call&) {
    if (!SM::IsOpen() || !Guest() || !SM::AltHeld(coop::players::Registry::Get().Local())) return sg::Verdict::Run;
    UE_LOGI("spawn_menu_guest: an Alt-click in the menu is dropped -- the toolgun's spawner is not this player's to set");
    return sg::Verdict::Cancel;
}

void OnPageListRan(const sg::Call& c) {
    if (Guest() && c.object == g_trimmed.Get()) HideRefused();
}

}  // namespace

void Arm(bool on) {
    if (on == g_armed) return;
    g_armed = on;
    if (on) {
        if (!sg::WatchName(kRowSlotClick, kTagSlotClick, &OnSlotClick, nullptr) ||
            !sg::WatchName(kRowPageList, kTagPageList, nullptr, &OnPageListRan))
            UE_LOGE("spawn_menu_guest: a watch in the spawn menu was refused -- a guest's menu is not held as trimmed");
    } else {
        sg::UnwatchName(kRowSlotClick, kTagSlotClick, &OnSlotClick, nullptr);
        sg::UnwatchName(kRowPageList, kTagPageList, nullptr, &OnPageListRan);
    }
}

void OnOpened() {
    if (!Guest()) return;
    void* const menu = SM::Widget();
    if (!menu) return;
    if (!SM::HideToolHalf(menu)) UE_LOGW("spawn_menu_guest: the menu's toolgun half was not found to collapse");
    if (g_trimmed.Get() != menu) {
        std::vector<void*> slots;
        SM::CollectSlots(menu, &RowRefused, slots);
        g_refused.clear();
        for (void* s : slots) {
            ue_wrap::CachedObjRef ref;
            ref.Set(s);
            g_refused.push_back(ref);
        }
        g_trimmed.Set(menu);
        UE_LOGI("spawn_menu_guest: %zu slots of rows a player is not offered are collapsed", g_refused.size());
    }
    HideRefused();
}

}  // namespace ui::host_tools::spawn_menu_guest
