// ui/skins_screen/skins_entry.cpp -- the Skins line of the game's menu, in the main menu and in the pause menu: a
// button of ui_menu_C's column at Help & Info's place, so that it stands right above it, in a steady yellow. See
// ui/skins_screen/skins_parts.h.

#include "ui/skins_screen/skins_parts.h"

#include "coop/dev/skins_screen_red.h"
#include "coop/session/join_progress.h"
#include "l10n/l10n.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"

#include <cstdint>

namespace ui::skins_screen::detail {
namespace {

namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace NS = ui::native_screen;
namespace WC = ue_wrap::widget_click;

using ue_wrap::FLinearColor;

constexpr const char* kTag = "skins_screen";

ue_wrap::CachedObjRef g_button;        // the line's button
void*                 g_builtIn = nullptr;   // the menu it was injected into (compared, never dereferenced)
void*                 g_boundIn = nullptr;   // ... and in which its click is bound
PressedFn             g_pressed = nullptr;

std::wstring Words() { return Wide(l10n::T("Skins")); }

// The label's own yellow, steady. Help & Info's colour is no donor: the game's menus blink that one between yellow and red.
void Colour(void* label) { E::SetTextBlockColorDispatch(label, FLinearColor{1.f, 1.f, 0.f, 1.f}, 0); }

void OnPressed(void* widget, void*) {
    // The main menu is hidden while a join is in progress; a click then is refused.
    if (coop::join_progress::Active() || !g_button.Is(widget)) return;
    if (g_pressed) g_pressed(g_boundIn);
}

// Injects the button into `menu` at Help's place. False when the menu is not whole yet.
void* Inject(void* menu) {
    void* const help = NS::DonorField(menu, L"button_Help");
    if (!help) return nullptr;
    void* const parent = NS::ReadPtr(NS::ReadPtr(help, static_cast<int32_t>(P::off::UWidget_Slot)),
                                     static_cast<int32_t>(P::off::UPanelSlot_Parent));
    int index = parent ? U::IndexOfChild(parent, help) : -1;
    if (index >= 0 && coop::dev::skins_screen_red::Is(coop::dev::skins_screen_red::Arm::EntryLast))
        index = 127;   // [dev] the drill's red: past the column's end, so the line is put last
    void* button = nullptr;
    if (index < 0 || !E::InjectCanvasButton(help, Words().c_str(), &button, index)) return nullptr;
    if (void* const label = U::ChildAt(button, 0)) Colour(label);
    return button;
}

}  // namespace

bool EntryPlaced(void* menu) { return menu == g_boundIn && g_button.Alive(); }

// Once per menu instance; a bind that was refused leaves the button collapsed, and the next try binds again.
void PlaceEntry(void* menu, PressedFn pressed) {
    g_pressed = pressed;
    if (!menu || EntryPlaced(menu)) return;
    void* button = (menu == g_builtIn) ? g_button.Get() : nullptr;
    if (!button) {
        if (void* old = g_button.Get()) WC::UnbindClicked(old);
        g_button.Reset();
        g_builtIn = g_boundIn = nullptr;
        button = Inject(menu);
        if (!button) return;
        g_button.Set(button);
        g_builtIn = menu;
    }
    if (!WC::BindClicked(button, &OnPressed)) {
        UE_LOGE("%s: the menu line's click could not be bound -- the line stays collapsed", kTag);
        E::SetWidgetVisibility(button, 1);
        return;
    }
    E::SetWidgetVisibility(button, 0);
    g_boundIn = menu;
    UE_LOGI("%s: menu line injected into menu=%p (button=%p)", kTag, menu, button);
}

void* EntryButton() { return g_button.Get(); }

void RelabelEntry() {
    void* const button = g_button.Get();
    if (void* const text = button ? U::ChildAt(button, 0) : nullptr) E::SetWidgetText(text, Words().c_str());
}

}  // namespace ui::skins_screen::detail
