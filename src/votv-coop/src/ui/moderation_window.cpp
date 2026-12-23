// ui/moderation_window.cpp -- see ui/moderation_window.h. The dialogs' frame (ui/native_window_frame) on ui/native_surface as
// a modal, the question's own choice in the frame's bottom band: a ban's address check, a mute's "For how long" value
// button. Nothing is polled: the box's change event holds the reason to its byte cap.

#include "ui/moderation_window.h"

#include "coop/commands/command_sync.h"
#include "coop/moderation/ban_list.h"    // the reason's cap
#include "coop/moderation/mute_list.h"   // the mute's, the same
#include "coop/text/utf8_codec.h"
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

namespace ui::moderation_window {
namespace {

namespace NR = ui::native_screen_rows;
namespace NS = ui::native_screen;
namespace P  = ue_wrap::profile;
namespace SF = ui::native_surface;
namespace TF = ui::native_text_field;
namespace WC = ue_wrap::widget_click;
namespace WF = ui::native_window_frame;

using coop::moderation::AddressState;

constexpr const char* kTag = "moderation_window";

constexpr int   kWindowW = 800;
constexpr float kFieldW = kWindowW - 2.f * (WF::kFrameInsetPx + WF::kBodyMarginPx);
constexpr float kLabelGapPx = 10.f;   // above the field's name and above the line of an unknown address
constexpr int   kZOrder = 1000;       // beside the other windows of ours
constexpr float kSpanLeftPx = 7.f;    // the value row's left edge, where a check line's stands
constexpr float kSpanAirPx = 4.f;     // above and below the value row, so it takes a check line's height
constexpr float kSpanW = 220.f;       // holds "Until someone lifts it" whole

// The mute's lengths in the order a press steps through them, as the command words them; the window opens on the first.
constexpr const char* kSpanWords[] = {"10m", "1h", "1d", "forever"};
constexpr int kSpans = static_cast<int>(sizeof(kSpanWords) / sizeof(kSpanWords[0]));

static_assert(coop::ban_list::kReasonMaxBytes == coop::mute_list::kReasonMaxBytes,
              "one reason field serves both: the two stores cap a reason alike");

// ---- state (game thread) ----

SF::Handle            g_surface;
bool                  g_open = false;
ue_wrap::CachedObjRef g_root;
void*                 g_back = nullptr;
void*                 g_confirm = nullptr;     // Ban or Mute
WF::CheckLine         g_check;                 // a ban's address check
void*                 g_span = nullptr;        // a mute's "For how long" value button
TF::Field*            g_reason = nullptr;
Kind                  g_kind = Kind::Ban;
std::string           g_who;
coop::command_sync::AnswerSink g_answer = nullptr;   // the opener's, for the line
bool                  g_refuseAddress = false;   // the check's state
int                   g_spanAt = 0;              // the value button's answer, an index of kSpanWords
uint32_t              g_shownMs = 0;             // GetTickCount() right after the surface showed the window
bool                  g_warnedEarly = false;     // the early-click line was said for this opening
unsigned              g_ignored = 0;             // early clicks ignored, over every opening
void*                 g_addressLine = nullptr;   // the unknown-address line, when the window has it
bool                  g_dropReason = false;      // [dev] the drill's red

std::wstring Wide(const char* utf8) { return coop::text::FromUtf8Lossy(utf8); }

const char* SpanLabel(int at) {
    switch (at) {
    case 0:  return l10n::T("10 minutes");
    case 1:  return l10n::T("1 hour");
    case 2:  return l10n::T("1 day");
    default: return l10n::T("Until someone lifts it");
    }
}

// ---- the reason, the buttons and the keys ----

// The box counts characters; the store counts bytes, so a text over the byte cap is cut back in the box.
void OnReasonChange(void*) {
    const std::string& text = TF::Text(g_reason);
    if (text.size() > coop::ban_list::kReasonMaxBytes) TF::SetText(g_reason, coop::ban_list::CutReason(text));
}

// The reason is the raw remainder of the line, never quoted; none typed, the command stores its own.
void Send(std::string line, const char* why) {
    const std::string reason = coop::ban_list::CutReason(TF::Text(g_reason));
    if (!reason.empty() && !g_dropReason) line += " " + reason;
    const coop::command_sync::AnswerSink answer = g_answer;   // the close forgets it
    Close(why);
    coop::command_sync::Submit(std::move(line), answer);
}

void Ban() { Send((g_refuseAddress ? "ban " : "banid ") + g_who, "ban"); }

// The duration word is always there, so a reason that begins like one is never read as it.
void Mute() { Send("mute " + g_who + " " + kSpanWords[g_spanAt], "mute"); }

void OnClicked(void* widget, void*) {
    if (!g_open) return;
    // The second press of a double click on what opened the window must not answer it.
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
    } else if (widget == g_confirm) {
        if (g_kind == Kind::Mute) Mute();
        else Ban();
    } else if (widget == g_check.button) {
        g_refuseAddress = !g_refuseAddress;
        NR::SetCheck(g_check.image, g_refuseAddress);
    } else if (widget == g_span) {
        g_spanAt = (g_spanAt + 1) % kSpans;
        NR::SetValueText(g_span, Wide(SpanLabel(g_spanAt)).c_str());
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
    if (g_confirm) WC::Unbind(g_confirm);
    if (g_check.button) WC::Unbind(g_check.button);
    if (g_span) WC::Unbind(g_span);
    TF::Release(g_reason);
    g_reason = nullptr;
    g_back = g_confirm = g_span = nullptr;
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

std::string Title(Kind kind, const std::string& nick) {
    const bool mute = kind == Kind::Mute;
    char line[256];
    if (nick.empty() || l10n::Fmt(line, sizeof(line), mute ? l10n::T("Mute %s?") : l10n::T("Ban %s?"), nick.c_str()) < 0)
        return mute ? l10n::T("Mute this player?") : l10n::T("Ban this player?");
    return line;
}

void* Line(void* column, const char* utf8, const ue_wrap::FLinearColor& colour, float above) {
    return WF::AddTextLine(column, utf8, colour, WF::kBodyMarginPx, above);
}

// A ban's bottom band: the address check, off and dead where the address is not known.
bool BuildAddressCheck(void* band, bool offered) {
    g_refuseAddress = offered;   // a ban is the id and the address unless the host says otherwise
    if (!WF::AddCheckLine(band, l10n::T("Also refuse their address"),
                          l10n::T("Also refuses anyone connecting from the same address -- people who share their router or "
                                  "their provider's address are refused too. It only works on a player who is not relayed; "
                                  "a relayed player is refused by their identity alone."),
                          g_refuseAddress, WF::WrapWidth(kWindowW), 0.f, 0.f, g_check))
        return false;
    return (offered || WF::SetCheckEnabled(g_check, false)) && WC::BindClicked(g_check.button, &OnClicked);
}

// A mute's bottom band: "For how long" at the left, the value button at the right.
bool BuildSpanRow(void* band) {
    g_spanAt = 0;
    void* const row = NS::Spawn(L"HorizontalBox", band);
    if (!row) return false;
    NS::SetSlotPadding(NS::AddVFill(band, row, 0.f, NS::kFill, NS::kTop), P::off::UVerticalBoxSlot_Padding, kSpanLeftPx,
                       kSpanAirPx, WF::kBodyMarginPx, kSpanAirPx);
    WF::Passive(row);
    void* const label = NS::AddText(row, Wide(l10n::T("For how long")).c_str(), WF::kBodyPx, NS::Accent(), NS::kJustLeft, 1.f);
    if (!label) return false;
    WF::Face(label);
    WF::Inert(label);
    NS::SetHSlot(NS::SlotOf(label), 1.f, NS::kFill, NS::kCenter);
    NR::Row controls;
    controls.controls = row;
    g_span = NR::BuildValueButton(controls, Wide(SpanLabel(g_spanAt)).c_str(), kSpanW);
    return g_span && WC::BindClicked(g_span, &OnClicked);
}

void* Build(const Target& target) {
    const bool mute = target.kind == Kind::Mute;
    WF::Spec spec;
    spec.title = Title(target.kind, target.nick);
    spec.width = kWindowW;
    spec.tag = kTag;
    WF::Frame frame;
    if (!WF::Build(spec, frame)) return nullptr;
    void* const column = NS::Spawn(L"VerticalBox", frame.column);
    if (!column) return nullptr;
    NS::AddVFill(frame.column, column, 0.f, NS::kFill, NS::kTop);
    WF::Passive(column);

    const char* const what = mute ? l10n::T("Nobody hears them or reads their chat.")
                                  : l10n::T("They are refused whenever they come back, until you unban them.");
    if (!Line(column, what, NS::Text(), WF::kBodyMarginPx) ||
        !Line(column, l10n::T("Reason (optional)"), NS::Text(), kLabelGapPx))
        return nullptr;
    // A character is one byte at least, so no text the box takes is over the cap by more than the cut below removes.
    g_reason = TF::Create(column, L"", static_cast<int32_t>(coop::ban_list::kReasonMaxBytes), kFieldW, false, nullptr,
                          /*selectAllOnFocus=*/false);
    if (!g_reason) return nullptr;
    NS::SetSlotPadding(NS::SlotOf(TF::Box(g_reason)), P::off::UVerticalBoxSlot_Padding, WF::kBodyMarginPx, 0.f,
                       WF::kBodyMarginPx, 0.f);
    const char* const shown = mute ? l10n::T("Shown to them.") : l10n::T("Shown to them and in the Banned list.");
    if (!Line(column, shown, NS::Dim(), 0.f)) return nullptr;
    const bool offered = target.address != AddressState::None;
    if (!mute && !offered) {
        g_addressLine = Line(column, l10n::T("Their address is not known here, so only their player id is refused."),
                             NS::Dim(), kLabelGapPx);
        if (!g_addressLine) return nullptr;
    }

    void* const band = WF::AddBottomBand(frame);
    if (!band || !(mute ? BuildSpanRow(band) : BuildAddressCheck(band, offered))) return nullptr;

    g_back = WF::AddButton(frame, l10n::T("Back"), WF::kButtonGapPx);
    g_confirm = WF::AddButton(frame, mute ? l10n::Tc("button", "Mute") : l10n::T("Ban"), 0.f);
    if (!g_back || !g_confirm) return nullptr;
    if (!mute) NS::TintDanger(g_confirm);   // a mute is lifted by one press, a ban refuses them from now on
    if (!WC::BindClicked(g_back, &OnClicked) || !WC::BindClicked(g_confirm, &OnClicked)) return nullptr;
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
    g_kind = target.kind;
    g_who = target.who;
    g_answer = target.answer;
    TF::SetOnChange(g_reason, &OnReasonChange, nullptr);
    UE_LOGI("%s: open (%s)", kTag, g_kind == Kind::Mute ? "mute" : "ban");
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
    out.kind = g_kind;
    out.backButton = g_back;
    out.confirmButton = g_confirm;
    out.reasonBox = TF::Box(g_reason);
    out.reasonFocused = TF::Focused(g_reason);
    out.reason = TF::Text(g_reason);
    out.addressLive = g_check.button && ue_wrap::umg::WidgetIsEnabled(g_check.button).value_or(true);
    if (g_addressLine) ui::mod_settings::calls::GetText(g_addressLine, L"TextBlock", L"GetText", out.addressLine);
    out.spanButton = g_span;
    if (void* const answer = g_span ? NR::ValueTextBlock(g_span) : nullptr)
        ui::mod_settings::calls::GetText(answer, L"TextBlock", L"GetText", out.spanText);
    out.takesClicks = static_cast<uint32_t>(::GetTickCount()) - g_shownMs >= wait && ui::native_keys::MsSinceLeftPress() >= wait;
    out.shownMs = g_shownMs;
    return true;
}

unsigned DevIgnoredClicks() { return g_ignored; }
void DevDropReason(bool drop) { g_dropReason = drop; }

}  // namespace ui::moderation_window
