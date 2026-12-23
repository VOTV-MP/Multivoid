// ui/ban_window.cpp -- see ui/ban_window.h. The dialogs' frame (ui/native_window_frame) on ui/native_surface as a modal, its
// check in the frame's bottom band. Nothing is polled: the box's change event holds the reason to its byte cap.

#include "ui/ban_window.h"

#include "coop/commands/command_sync.h"
#include "coop/moderation/ban_list.h"   // the reason's cap
#include "l10n/l10n.h"
#include "ui/mod_settings/mod_settings_calls.h"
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
#include "ue_wrap/engine/widget_state.h"

#include <windows.h>

#include <utility>

namespace ui::ban_window {
namespace {

namespace NR = ui::native_screen_rows;
namespace NS = ui::native_screen;
namespace P  = ue_wrap::profile;
namespace SF = ui::native_surface;
namespace TF = ui::native_text_field;
namespace WC = ue_wrap::widget_click;
namespace WF = ui::native_window_frame;

using coop::moderation::AddressState;

constexpr const char* kTag = "ban_window";

constexpr int   kWindowW = 800;
constexpr float kFieldW = kWindowW - 2.f * (WF::kFrameInsetPx + WF::kBodyMarginPx);
constexpr float kLabelGapPx = 10.f;   // above the field's name and above the line of an unknown address
constexpr int   kZOrder = 1000;       // beside the other windows of ours

// ---- state (game thread) ----

SF::Handle            g_surface;
bool                  g_open = false;
ue_wrap::CachedObjRef g_root;
void*                 g_back = nullptr;
void*                 g_ban = nullptr;
WF::CheckLine         g_check;
TF::Field*            g_reason = nullptr;
std::string           g_who;
coop::command_sync::AnswerSink g_answer = nullptr;   // the opener's, for the ban's line
bool                  g_refuseAddress = false;   // the check's state
uint32_t              g_shownMs = 0;             // GetTickCount() right after the surface showed the window
bool                  g_warnedEarly = false;     // the early-click line was said for this opening
unsigned              g_ignored = 0;             // early clicks ignored, over every opening
void*                 g_addressLine = nullptr;   // the unknown-address line, when the window has it
bool                  g_dropReason = false;      // [dev] the drill's red

// ---- the reason, the buttons and the keys ----

// The box counts characters; the store counts bytes, so a text over the byte cap is cut back in the box.
void OnReasonChange(void*) {
    const std::string& text = TF::Text(g_reason);
    if (text.size() > coop::ban_list::kReasonMaxBytes) TF::SetText(g_reason, coop::ban_list::CutReason(text));
}

void Ban() {
    // The reason is the raw remainder of the line, never quoted; none typed, the command stores its own.
    std::string line = (g_refuseAddress ? "ban " : "banid ") + g_who;
    const std::string reason = coop::ban_list::CutReason(TF::Text(g_reason));
    if (!reason.empty() && !g_dropReason) line += " " + reason;
    const coop::command_sync::AnswerSink answer = g_answer;   // the close forgets it
    Close("ban");
    coop::command_sync::Submit(std::move(line), answer);
}

void OnClicked(void* widget, void*) {
    if (!g_open) return;
    // The second press of a double click on the page's button must not land on Ban.
    if (ui::native_keys::LeftClickTooSoon(g_shownMs, static_cast<int32_t>(::GetDoubleClickTime()))) {
        ++g_ignored;
        if (!g_warnedEarly) {
            g_warnedEarly = true;
            UE_LOGI("%s: a click on a button came within the double-click time of the window's appearance -- ignored", kTag);
        }
        return;
    }
    if (widget == g_back) {
        Close("back");
    } else if (widget == g_ban) {
        Ban();
    } else if (widget == g_check.button) {
        g_refuseAddress = !g_refuseAddress;
        NR::SetCheck(g_check.image, g_refuseAddress);
    }
}

// Escape in the box only leaves it: its text stays. With no box holding the keyboard it is Back. Enter answers nothing.
void OnKey(SF::Key key) {
    if (!g_open || key != SF::Key::Back) return;
    const bool typing = TF::Focused(g_reason);
    TF::Blur(g_reason);
    if (!typing) Close("escape");
}

// ---- closing ----

// What every way down shares; safe when the widgets are gone.
void Forget() {
    if (g_back) WC::Unbind(g_back);
    if (g_ban) WC::Unbind(g_ban);
    if (g_check.button) WC::Unbind(g_check.button);
    TF::Release(g_reason);
    g_reason = nullptr;
    g_back = g_ban = nullptr;
    g_check = WF::CheckLine{};
    g_root.Reset();
    g_who.clear();
    g_answer = nullptr;
    g_addressLine = nullptr;
    g_open = false;
}

// A level travel or the menu going took the surface, and our widgets with it.
void OnReleased() {
    g_surface = SF::Handle{};
    Forget();
}

// ---- the build ----

std::string Title(const std::string& nick) {
    char line[256];
    if (nick.empty() || l10n::Fmt(line, sizeof(line), l10n::T("Ban %s?"), nick.c_str()) < 0)
        return l10n::T("Ban this player?");
    return line;
}

void* Line(void* column, const char* utf8, const ue_wrap::FLinearColor& colour, float above) {
    return WF::AddTextLine(column, utf8, colour, WF::kBodyMarginPx, above);
}

void* Build(const Target& target) {
    WF::Spec spec;
    spec.title = Title(target.nick);
    spec.width = kWindowW;
    spec.tag = kTag;
    WF::Frame frame;
    if (!WF::Build(spec, frame)) return nullptr;
    void* const column = NS::Spawn(L"VerticalBox", frame.column);
    if (!column) return nullptr;
    NS::AddVFill(frame.column, column, 0.f, NS::kFill, NS::kTop);
    WF::Passive(column);

    if (!Line(column, l10n::T("They are refused whenever they come back, until you unban them."), NS::Text(),
              WF::kBodyMarginPx) ||
        !Line(column, l10n::T("Reason (optional)"), NS::Text(), kLabelGapPx))
        return nullptr;
    // A character is one byte at least, so no text the box takes is over the cap by more than the cut below removes.
    g_reason = TF::Create(column, L"", static_cast<int32_t>(coop::ban_list::kReasonMaxBytes), kFieldW, false, nullptr,
                          /*selectAllOnFocus=*/false);
    if (!g_reason) return nullptr;
    NS::SetSlotPadding(NS::SlotOf(TF::Box(g_reason)), P::off::UVerticalBoxSlot_Padding, WF::kBodyMarginPx, 0.f,
                       WF::kBodyMarginPx, 0.f);
    if (!Line(column, l10n::T("Shown to them and in the Banned list."), NS::Dim(), 0.f)) return nullptr;
    const bool offered = target.address != AddressState::None;
    if (!offered) {
        g_addressLine = Line(column, l10n::T("Their address is not known here, so only their player id is refused."),
                             NS::Dim(), kLabelGapPx);
        if (!g_addressLine) return nullptr;
    }

    void* const band = WF::AddBottomBand(frame);
    g_refuseAddress = offered;   // a ban is the id and the address unless the host says otherwise
    if (!band ||
        !WF::AddCheckLine(band, l10n::T("Also refuse their address"),
                          l10n::T("Also refuses anyone connecting from the same address -- people who share their router or "
                                  "their provider's address are refused too. It only works on a player who is not relayed; "
                                  "a relayed player is refused by their identity alone."),
                          g_refuseAddress, WF::WrapWidth(kWindowW), 0.f, 0.f, g_check))
        return nullptr;
    if (!offered && !WF::SetCheckEnabled(g_check, false)) return nullptr;

    g_back = WF::AddButton(frame, l10n::T("Back"), WF::kButtonGapPx);
    g_ban = WF::AddButton(frame, l10n::T("Ban"), 0.f);
    if (!g_back || !g_ban) return nullptr;
    NS::TintDanger(g_ban);
    if (!WC::BindClicked(g_back, &OnClicked) || !WC::BindClicked(g_ban, &OnClicked) ||
        !WC::BindClicked(g_check.button, &OnClicked))
        return nullptr;
    return frame.root;
}

}  // namespace

void Open(const Target& target) {
    if (g_open) return;
    void* const root = Build(target);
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
    g_who = target.who;
    g_answer = target.answer;
    TF::SetOnChange(g_reason, &OnReasonChange, nullptr);
    UE_LOGI("%s: open", kTag);
}

void Close(const char* why) {
    if (!g_open) return;
    if (g_root.Alive()) TF::Blur(g_reason);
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
    out.backButton = g_back;
    out.banButton = g_ban;
    out.reasonBox = TF::Box(g_reason);
    out.reasonFocused = TF::Focused(g_reason);
    out.reason = TF::Text(g_reason);
    out.addressLive = ue_wrap::umg::WidgetIsEnabled(g_check.button).value_or(true);
    if (g_addressLine) ui::mod_settings::calls::GetText(g_addressLine, L"TextBlock", L"GetText", out.addressLine);
    out.takesClicks = static_cast<uint32_t>(::GetTickCount()) - g_shownMs >= wait && ui::native_keys::MsSinceLeftPress() >= wait;
    out.shownMs = g_shownMs;
    return true;
}

unsigned DevIgnoredClicks() { return g_ignored; }
void DevDropReason(bool drop) { g_dropReason = drop; }

}  // namespace ui::ban_window
