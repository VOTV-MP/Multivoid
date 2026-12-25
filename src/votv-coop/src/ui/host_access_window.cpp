// ui/host_access_window.cpp -- see ui/host_access_window.h. The dialogs' frame (ui/native_window_frame) on
// ui/native_surface as a modal. The password is read from the running game at the open; while the window is up it is
// in the box and in the record of what the box was filled with, and both go with the window. Nothing is polled.

#include "ui/host_access_window.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/lobby_password.h"
#include "coop/session/host_access.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/native_keys.h"
#include "ui/native_screen.h"
#include "ui/native_screen_rows.h"
#include "ui/native_surface.h"
#include "ui/native_text_field.h"
#include "ui/native_window_frame.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/widget_click.h"

#include <windows.h>

#include <optional>

namespace ui::host_access_window {
namespace {

namespace NR = ui::native_screen_rows;
namespace NS = ui::native_screen;
namespace P  = ue_wrap::profile;
namespace SF = ui::native_surface;
namespace TF = ui::native_text_field;
namespace WC = ue_wrap::widget_click;
namespace WF = ui::native_window_frame;

constexpr const char* kTag = "host_access_window";

constexpr int     kWindowW = 800;
constexpr float   kShowW = 120.f;       // holds Show and Hide in any of our languages
constexpr float   kShowGapPx = 8.f;     // between the box and that button
constexpr float   kFieldW = kWindowW - 2.f * (WF::kFrameInsetPx + WF::kBodyMarginPx) - kShowGapPx - kShowW;
constexpr float   kNotesGapPx = 10.f;   // above the lines under the box
constexpr int32_t kMaxChars = 64;       // as the Host window's box and the join prompt's
constexpr int     kZOrder = 1000;       // beside the other windows of ours

// ---- state (game thread) ----

SF::Handle            g_surface;
bool                  g_open = false;
ue_wrap::CachedObjRef g_root;
void*                 g_back = nullptr;
void*                 g_save = nullptr;
void*                 g_show = nullptr;          // Show or Hide, beside the box
TF::Field*            g_field = nullptr;
bool                  g_masked = true;           // what the box does now
std::string           g_filled;                  // what the box held right after its fill; empty while closed
SavedFn               g_saved = nullptr;         // the opener's
uint32_t              g_shownMs = 0;             // GetTickCount() right after the surface showed the window
bool                  g_warnedEarly = false;     // the early-click line was said for this opening

std::wstring Wide(const char* utf8) { return coop::text::FromUtf8Lossy(utf8); }

// ---- the buttons and the keys ----

void ToggleMask() {
    if (!TF::SetMasked(g_field, !g_masked)) return;
    g_masked = !g_masked;
    NR::SetValueText(g_show, Wide(g_masked ? l10n::T("Show") : l10n::T("Hide")).c_str());
}

// A box left as it was filled changes nothing and says nothing. It is judged against the fill and not against the live
// value: a password longer than the box takes, out of the settings file, is shown cut, and Save must not write the cut
// one. Otherwise the running game takes the change first: a hosting that has ended takes nothing, and nothing is written.
void Save() {
    const std::string typed = TF::Text(g_field);   // a copy: the close releases the box
    const std::string text = coop::net::lobby_password::FromBox(typed);
    // Against the fill as it stood: a password of blanks out of the settings file is removed by an emptied box.
    if (typed == g_filled || text == g_filled) {
        Close("save, unchanged");
        return;
    }
    if (!coop::host_access::Change(text)) {
        UE_LOGW("%s: no running game took the password -- nothing is saved", kTag);
        Close("no running game");
        return;
    }
    const bool kept = coop::config::SetValue(::coop::config_registry::rows::net_lobby_password, text.c_str()) ==
                      coop::config::SetResult::Saved;
    if (!kept) UE_LOGW("%s: the running game took the password, the settings file did not", kTag);
    const SavedFn saved = g_saved;   // the close forgets it
    Close("save");
    if (saved) saved(text.empty(), kept);
}

void OnClicked(void* widget, void*) {
    if (!g_open) return;
    // The second press of a double click on what opened the window must not answer it.
    if (ui::native_keys::LeftClickTooSoon(g_shownMs, static_cast<int32_t>(::GetDoubleClickTime()))) {
        if (!g_warnedEarly) {
            g_warnedEarly = true;
            UE_LOGI("%s: a click on a button came within the double-click time of the window's appearance -- ignored",
                    kTag);
        }
        return;
    }
    if (widget == g_back) Close("back");
    else if (widget == g_save) Save();
    else if (widget == g_show) ToggleMask();
}

// A key that finds the box holding the keyboard only leaves it: its text stays, and Enter saves nothing. With the box
// not holding it, Escape is Back and Enter answers nothing.
void OnKey(SF::Key key) {
    if (!g_open) return;
    const bool typing = TF::Focused(g_field);
    TF::Blur(g_field);
    if (typing) return;
    if (key == SF::Key::Back) Close("escape");
}

// ---- closing ----

// What every way down shares; safe when the widgets are gone.
void Forget() {
    if (g_back) WC::Unbind(g_back);
    if (g_save) WC::Unbind(g_save);
    if (g_show) WC::Unbind(g_show);
    TF::Release(g_field);
    g_field = nullptr;
    g_back = g_save = g_show = nullptr;
    g_root.Reset();
    g_saved = nullptr;
    g_masked = true;
    g_filled.clear();
    g_open = false;
}

// A level travel or the menu going took the surface, and our widgets with it.
void OnReleased() {
    g_surface = SF::Handle{};
    Forget();
}

// ---- the build ----

// The box, masked, with its Show button beside it.
bool BuildBoxRow(void* column) {
    void* const row = NS::Spawn(L"HorizontalBox", column);
    if (!row) return false;
    NS::SetSlotPadding(NS::AddVFill(column, row, 0.f, NS::kFill, NS::kTop), P::off::UVerticalBoxSlot_Padding,
                       WF::kBodyMarginPx, WF::kBodyMarginPx, WF::kBodyMarginPx, 0.f);
    WF::Passive(row);
    // The hint is drawn from the foreground, so an empty box says it in grey, as the Host window's does.
    const ue_wrap::FLinearColor quiet = NS::Srgb(0xA0, 0xA0, 0xA0);
    g_field = TF::Create(row, Wide(l10n::Tc("field hint", "(none)")).c_str(), kMaxChars, kFieldW,
                         /*password=*/true, &quiet);
    if (!g_field) return false;
    NS::SetSlotPadding(NS::SlotOf(TF::Box(g_field)), P::off::UHorizontalBoxSlot_Padding, 0.f, 0.f, kShowGapPx, 0.f);
    NR::Row controls;
    controls.controls = row;
    g_show = NR::BuildValueButton(controls, Wide(l10n::T("Show")).c_str(), kShowW);
    return g_show && WC::BindClicked(g_show, &OnClicked);
}

void* Build() {
    WF::Spec spec;
    spec.title = l10n::T("Password");
    spec.width = kWindowW;
    spec.tag = kTag;
    WF::Frame frame;
    if (!WF::Build(spec, frame)) return nullptr;
    void* const column = NS::Spawn(L"VerticalBox", frame.column);
    if (!column) return nullptr;
    NS::AddVFill(frame.column, column, 0.f, NS::kFill, NS::kTop);
    WF::Passive(column);

    if (!BuildBoxRow(column) ||
        !WF::AddTextLine(column, l10n::T("Empty: nobody is asked for a password."), NS::Dim(), WF::kBodyMarginPx,
                         kNotesGapPx))
        return nullptr;
    void* const stay = WF::AddTextLine(column, l10n::T("Players already in the game stay."), NS::Dim(), WF::kBodyMarginPx, 0.f);
    if (!stay) return nullptr;
    // The last line of the window keeps off its frame.
    NS::SetSlotPadding(NS::SlotOf(stay), P::off::UVerticalBoxSlot_Padding, WF::kBodyMarginPx, 0.f, WF::kBodyMarginPx,
                       WF::kBodyMarginPx);

    g_back = WF::AddButton(frame, l10n::T("Back"), WF::kButtonGapPx);
    g_save = WF::AddButton(frame, l10n::Tc("button", "Save"), 0.f);
    if (!g_back || !g_save) return nullptr;
    if (!WC::BindClicked(g_back, &OnClicked) || !WC::BindClicked(g_save, &OnClicked)) return nullptr;
    return frame.root;
}

}  // namespace

void Open(SavedFn saved) {
    if (g_open) return;
    const auto live = coop::host_access::Now();
    if (!live) {
        UE_LOGW("%s: this machine hosts no running game -- the window does not open", kTag);
        return;
    }
    void* const root = Build();
    if (!root) {
        UE_LOGE("%s: the window did not build", kTag);
        Forget();
        return;
    }
    g_root.Set(root);
    SF::Callbacks callbacks;
    callbacks.onKey = &OnKey;
    callbacks.onReleased = &OnReleased;
    g_surface = SF::Show(root, kZOrder, SF::Input::Modal, callbacks);
    if (!SF::IsShown(g_surface)) {
        UE_LOGW("%s: the window could not be shown", kTag);
        SF::Hide(g_surface);
        g_surface = SF::Handle{};
        Forget();
        return;
    }
    g_shownMs = static_cast<uint32_t>(::GetTickCount());
    g_warnedEarly = false;
    g_open = true;
    g_saved = saved;
    TF::SetText(g_field, live->password);
    g_filled = TF::Text(g_field);
    UE_LOGI("%s: open", kTag);
}

void Close(const char* why) {
    if (!g_open) return;
    if (g_root.Alive()) TF::Blur(g_field);
    const SF::Handle surface = g_surface;
    g_surface = SF::Handle{};
    Forget();
    SF::Hide(surface);
    UE_LOGI("%s: closed (%s)", kTag, why);
}

bool DevRead(DevParts& out) {
    out = DevParts{};
    if (!g_open) return false;
    const uint32_t wait = ::GetDoubleClickTime();
    out.box = TF::Box(g_field);
    out.showButton = g_show;
    out.saveButton = g_save;
    out.backButton = g_back;
    out.masked = g_masked;
    out.boxFocused = TF::Focused(g_field);
    out.text = TF::Text(g_field);
    out.takesClicks = static_cast<uint32_t>(::GetTickCount()) - g_shownMs >= wait &&
                      ui::native_keys::MsSinceLeftPress() >= wait;
    out.shownMs = g_shownMs;
    return true;
}

}  // namespace ui::host_access_window
