// ui/pause_players/pause_players_status.cpp -- the Players page's status lines under the band. See ui/pause_players/pause_players.h.
//
// Line 1: the player count and, for the host, the "Show in server browser" toggle. Line 2, host only: the join code, masked by
// default, with Show, Copy and New code. The code's states are one stored value (SetJoinCode) applied at each build and open;
// no character of a code reaches a log line. The reply line under these is the band's.

#include "ui/pause_players/pause_players.h"

#include "coop/input/clipboard.h"
#include "coop/session/host_state.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/native_screen.h"
#include "ui/native_screen_rows.h"
#include "ui/pause_players/pause_players_code.h"
#include "ui/pause_players/pause_players_dev.h"
#include "ui/pause_players/pause_players_model.h"
#include "ui/pause_players/pause_players_state.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"

#include <cstdio>
#include <string>

namespace ui::pause_players {
namespace {

namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace NS = ui::native_screen;
namespace NR = ui::native_screen_rows;
namespace WC = ue_wrap::widget_click;
namespace M  = ui::pause_players::model;
namespace CB = coop::input::clipboard;

constexpr float kSmallBtnH = 24.f;

JoinCodeView g_view;            // the stored code state; cleared at a session end
bool         g_show = false;    // the plain text, for this session only

struct Widgets {
    void* count = nullptr;
    void* listedBox = nullptr;
    void* listed      = nullptr;   // the check button (the kit's)
    void* listedImage = nullptr;   // what SetCheck paints
    void* codeBox = nullptr;       // the whole code area, collapsed when there is nothing to say
    void* codeRow = nullptr;       // label, text, Show, Copy, New code
    void* codeText = nullptr;      // the masked or plain code
    void* showBox = nullptr;
    void* showBtn = nullptr;
    void* copyBox = nullptr;
    void* copyBtn = nullptr;
    void* newBox = nullptr;
    void* newBtn = nullptr;
    void* msgRow = nullptr;        // the sentence and, when the state offers it, Retry
    void* message = nullptr;       // a state's sentence, in place of the row
    void* retryBox = nullptr;
    void* retryBtn = nullptr;
    void* until = nullptr;         // the second line of an until-the-game-ends code
};
Widgets g_w;

std::wstring Wide(const char* utf8) { return coop::text::FromUtf8Lossy(utf8); }

const wchar_t* kMask = L"\u2022\u2022\u2022\u2022-\u2022\u2022\u2022\u2022";

// The code as shown: eight characters take a dash in the middle.
std::wstring Shown() {
    if (!g_show) return kMask;
    std::wstring w = Wide(g_view.code.c_str());
    if (w.size() == 8) w.insert(4, L"-");
    return w;
}

void SetLabelOf(void* btn, const char* msgid) {
    if (void* t = U::ChildAt(btn, 0)) E::SetWidgetText(t, Wide(msgid).c_str());
}

void OnListedClicked(void*, void*) {
    if (!page_state::PageShown()) return;
    if (!dev::Red("listed")) coop::host_state::SetListed(!coop::host_state::ListedState());   // the drill's red writes nothing
    detail::StatusRefresh();
}

void OnShowClicked(void*, void*) {
    if (!page_state::PageShown()) return;
    g_show = !g_show;
    detail::StatusRefresh();
}

// The 2 s label restore of a successful copy, fired by the clipboard's tick.
void OnCopyLabelDue() {
    if (!page_state::PageLive() || !g_w.copyBtn) return;
    SetLabelOf(g_w.copyBtn, l10n::T("Copy"));
}

void OnCopyClicked(void*, void*) {
    if (!page_state::PageShown() || g_view.state != CodeState::Code || g_view.code.empty()) return;
    // The drill's red says Ok without writing the clipboard.
    const CB::CopyResult r = dev::Red("clipboard") ? CB::CopyResult::Ok : CB::CopyText(Wide(g_view.code.c_str()), &OnCopyLabelDue);
    SetLabelOf(g_w.copyBtn, r == CB::CopyResult::Ok ? l10n::T("Copied") : l10n::T("Try again"));
    UE_LOGI("pause_players: copy of the join code: %s", r == CB::CopyResult::Ok ? "copied"
                                                        : r == CB::CopyResult::Busy ? "clipboard busy" : "failed");
}

void OnNewCodeClicked(void*, void*) {
    if (!page_state::PageShown() || !g_view.renew || g_view.renewBusy) return;
    g_view.renew();
}

void OnRetryClicked(void*, void*) {
    if (!page_state::PageShown() || !g_view.retry) return;
    g_view.retry();
}

void* SmallButton(void* hbox, void* donor, const char* label, float w, void** outBox, void (*onClick)(void*, void*)) {
    void* box = nullptr;
    void* const btn = NS::BuildSizedButton(hbox, donor, Wide(label).c_str(), NS::kFooterBtnPx, w, kSmallBtnH, &box);
    if (!btn || !box) return nullptr;
    NS::SetSlotPadding(NS::SlotOf(box), P::off::UHorizontalBoxSlot_Padding, 6.f, 0.f, 0.f, 0.f);
    if (!WC::BindClicked(btn, onClick)) return nullptr;
    *outBox = box;
    return btn;
}

// Unreachable is retried by the announcer on its own schedule; the sentence says so. A refusal is the master's own word, said as the
// refusal notice says it.
std::string Sentence(const JoinCodeView& v) {
    switch (v.state) {
    case CodeState::Getting:     return l10n::T("Getting a code...");
    case CodeState::ServicesOff: return l10n::T("No code: Online services are off");
    case CodeState::Unreachable: return l10n::T("No code yet: the server list is unreachable (retrying)");
    case CodeState::Unsupported: return l10n::T("No code: this server list does not support codes");
    case CodeState::Insecure:    return l10n::T("No code: this server list is not on a secure connection");
    case CodeState::Refused: {
        char text[256];
        l10n::Fmt(text, sizeof(text), l10n::T("The server list refused to list this game (%s)."), v.refusedWord.c_str());
        return text;
    }
    default:                     return "";
    }
}

}  // namespace

namespace detail {

bool BuildStatus(void* column, void* donorBtn) {
    g_w = Widgets{};
    // Line 1: the count at the left, the listed toggle at the right.
    void* const line1 = NS::Spawn(L"HorizontalBox", column);
    if (!line1) return false;
    if (void* s = NS::AddVFill(column, line1, 0.f, NS::kFill, NS::kTop))
        NS::SetSlotPadding(s, P::off::UVerticalBoxSlot_Padding, 0.f, 6.f, 0.f, 0.f);
    g_w.count = NS::AddText(line1, L"", 12, NS::Text(), NS::kJustLeft, 1.f);
    g_w.listedBox = NS::Spawn(L"HorizontalBox", line1);
    if (!g_w.count || !g_w.listedBox) return false;
    NS::AddHFill(line1, g_w.listedBox, 0.f, NS::kRight, NS::kCenter);
    NR::Row listedRow;
    listedRow.controls = g_w.listedBox;
    if (!NS::AddText(g_w.listedBox, Wide(l10n::T("Show in server browser")).c_str(), 12, NS::Text(), NS::kJustLeft, 1.f)) return false;
    g_w.listed = NR::BuildCheckButton(listedRow, &g_w.listedImage);
    if (!g_w.listed || !WC::BindClicked(g_w.listed, &OnListedClicked)) {
        UE_LOGE("pause_players: the listed toggle did not build or bind");
        return false;
    }

    // Line 2: the join code (host only).
    g_w.codeBox = NS::Spawn(L"VerticalBox", column);
    g_w.codeRow = g_w.codeBox ? NS::Spawn(L"HorizontalBox", g_w.codeBox) : nullptr;
    if (!g_w.codeRow) return false;
    if (void* s = NS::AddVFill(column, g_w.codeBox, 0.f, NS::kFill, NS::kTop))
        NS::SetSlotPadding(s, P::off::UVerticalBoxSlot_Padding, 0.f, 6.f, 0.f, 0.f);
    NS::AddVFill(g_w.codeBox, g_w.codeRow, 0.f, NS::kFill, NS::kCenter);
    NS::AddText(g_w.codeRow, Wide(l10n::T("Code:")).c_str(), 12, NS::Text(), NS::kJustLeft, 0.f);
    g_w.codeText = NS::AddText(g_w.codeRow, L"", 12, NS::Value(), NS::kJustLeft, 0.f);
    if (!g_w.codeText) return false;
    NS::SetSlotPadding(NS::SlotOf(g_w.codeText), P::off::UHorizontalBoxSlot_Padding, 6.f, 0.f, 0.f, 0.f);
    g_w.showBtn = SmallButton(g_w.codeRow, donorBtn, l10n::T("Show"), 60.f, &g_w.showBox, &OnShowClicked);
    g_w.copyBtn = SmallButton(g_w.codeRow, donorBtn, l10n::T("Copy"), 70.f, &g_w.copyBox, &OnCopyClicked);
    g_w.newBtn = SmallButton(g_w.codeRow, donorBtn, l10n::T("New code"), 90.f, &g_w.newBox, &OnNewCodeClicked);
    g_w.msgRow = NS::Spawn(L"HorizontalBox", g_w.codeBox);
    if (!g_w.msgRow) return false;
    NS::AddVFill(g_w.codeBox, g_w.msgRow, 0.f, NS::kFill, NS::kCenter);
    g_w.message = NS::AddText(g_w.msgRow, L"", 12, NS::Dim(), NS::kJustLeft, 0.f);
    g_w.retryBtn = SmallButton(g_w.msgRow, donorBtn, l10n::T("Retry"), 70.f, &g_w.retryBox, &OnRetryClicked);
    g_w.until = NS::AddText(g_w.codeBox, L"", 12, NS::Dim(), NS::kJustLeft, 0.f);
    if (!g_w.showBtn || !g_w.copyBtn || !g_w.newBtn || !g_w.message || !g_w.retryBtn || !g_w.until) {
        UE_LOGE("pause_players: the join code line did not build or bind");
        ForgetStatus();
        return false;
    }
    // The tip tells what a code lets a stranger do; it sits on the three buttons, the only part of the line that takes a pointer.
    const std::wstring tip = Wide(l10n::T("Anyone with this code can find your game, and for an Open-port game, its address. "
                                          "Give it only to friends."));
    for (void* b : {g_w.showBtn, g_w.copyBtn, g_w.newBtn})
        ui::mod_settings::calls::SetText(b, L"Widget", L"SetToolTipText", L"InToolTipText", tip.c_str());  // deslop: allow raw-string -- a reflected name of the game's own function, never shown
    StatusRefresh();
    return true;
}

void StatusRefresh() {
    if (!g_w.count) return;
    char buf[64];
    const int n = M::Count();
    if (n == 1) l10n::Fmt(buf, sizeof(buf), l10n::T("%d player"), n);
    else        l10n::Fmt(buf, sizeof(buf), l10n::T("%d players"), n);
    E::SetWidgetText(g_w.count, Wide(buf).c_str());

    const bool host = M::ViewerIsHost();
    E::SetWidgetVisibility(g_w.listedBox, host ? 0 : 1);
    if (host) NR::SetCheck(g_w.listedImage, coop::host_state::ListedState());

    const bool codeLine = host && g_view.state != CodeState::Empty;
    E::SetWidgetVisibility(g_w.codeBox, codeLine ? 0 : 1);
    if (!codeLine) return;
    const bool code = g_view.state == CodeState::Code;
    E::SetWidgetVisibility(g_w.codeRow, code ? 0 : 1);
    E::SetWidgetVisibility(g_w.msgRow, code ? 1 : 0);
    E::SetWidgetVisibility(g_w.retryBox, g_view.retry ? 0 : 1);
    E::SetWidgetVisibility(g_w.until, code && g_view.untilGameEnds ? 0 : 1);
    E::SetWidgetVisibility(g_w.newBox, g_view.renew ? 0 : 1);
    if (code) {
        U::SetWidgetEnabled(g_w.newBtn, !g_view.renewBusy);   // one New code in flight at a time
        E::SetWidgetText(g_w.codeText, Shown().c_str());
        SetLabelOf(g_w.showBtn, g_show ? l10n::T("Hide") : l10n::T("Show"));
        E::SetWidgetText(g_w.until, Wide(l10n::T("Code works until this game ends (Online services are off)")).c_str());
    } else {
        E::SetWidgetText(g_w.message, Wide(Sentence(g_view).c_str()).c_str());
    }
}

void* ListedButtonNow() { return g_w.listed; }
void* CopyButtonNow() { return g_w.copyBtn; }
int JoinCodeStateNow() { return static_cast<int>(g_view.state); }
bool JoinCodeIsNow(const std::string& code) { return g_view.state == CodeState::Code && !code.empty() && g_view.code == code; }

std::wstring CountTextNow() {
    std::wstring out;
    if (g_w.count) ui::mod_settings::calls::GetText(g_w.count, L"TextBlock", L"GetText", out);
    return out;
}

void StatusClose() {
    if (g_w.copyBtn) SetLabelOf(g_w.copyBtn, l10n::T("Copy"));
}

void StatusSessionEnd() {
    g_view = JoinCodeView{};
    g_show = false;
    StatusRefresh();
}

void ForgetStatus() {
    for (void* b : {g_w.listed, g_w.showBtn, g_w.copyBtn, g_w.newBtn, g_w.retryBtn})
        if (b) WC::Unbind(b);
    g_w = Widgets{};
}

}  // namespace detail

void SetJoinCode(const JoinCodeView& view) {
    g_view = view;
    UE_LOGI("pause_players: join code state %d", static_cast<int>(view.state));
    if (page_state::PageLive()) detail::StatusRefresh();
}

}  // namespace ui::pause_players
