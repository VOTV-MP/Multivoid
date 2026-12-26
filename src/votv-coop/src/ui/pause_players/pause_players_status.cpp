// ui/pause_players/pause_players_status.cpp -- the Players page's status lines under the band. See ui/pause_players/pause_players.h.
//
// Line 1: the player count and, for the host, the "Show in server browser" toggle; under it, a guest only, how many of the
// host's files this PC does not have, while any (ShowMissingFiles). Line 2, host only: the join code, masked by
// default, with Show, Copy and New code. Line 3, host only, while the game runs: the password, masked, with Show and Copy
// while there is one, and Change (ui/host_access_window). Line 4, a host whose game listens on a port: the port to open in the
// router, with Copy. The code and the port are one stored value (SetJoinCode) applied at each build and open; the password is
// read from the running game at each refresh and kept nowhere here. No character of a code or a password reaches a log line.
// The reply line under these is the band's.

#include "ui/pause_players/pause_players.h"
#include "ui/pause_players/pause_players_sizes.h"

#include "coop/input/clipboard.h"
#include "coop/session/host_access.h"
#include "coop/session/host_state.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/host_access_window.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/native_screen.h"
#include "ui/native_screen_rows.h"
#include "ui/native_window_frame.h"
#include "ui/pause_players/pause_players_code.h"
#include "ui/pause_players/pause_players_dev.h"
#include "ui/pause_players/pause_players_model.h"
#include "ui/pause_players/pause_players_state.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"
#include "ue_wrap/engine/widget_state.h"
#include "ue_wrap/engine/widget_values.h"

#include <cstdio>
#include <optional>
#include <string>

namespace ui::pause_players {
namespace {

namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace NS = ui::native_screen;
namespace NR = ui::native_screen_rows;
namespace WC = ue_wrap::widget_click;
namespace WF = ui::native_window_frame;
namespace M  = ui::pause_players::model;
namespace CB = coop::input::clipboard;

constexpr float kSmallBtnH = 24.f;
constexpr float kPassMaxW = 170.f;   // a long password shown wraps here, so its line's buttons stay in the panel
// A password of more characters than this is cut on the line, so it keeps to three wrapped lines and the page's lines stay
// in its frame; Copy gives it whole and the window's box holds it.
constexpr size_t kPassShownMax = 48;
constexpr float kMessageWrapPx = 450.f;   // the join code's sentence; the rest of the panel's width is Retry's

JoinCodeView g_view;                // the stored code state; cleared at a session end
bool         g_show = false;        // the code in plain text, for this session only
bool         g_showPass = false;    // the password in plain text, for this session only

struct Widgets {
    void* count = nullptr;
    void* missing = nullptr;       // the files line, a guest's page only; collapsed while this PC lacks none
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
    void* passRow = nullptr;       // label, value, Show, Copy, Change; collapsed with no running game of ours
    void* passText = nullptr;      // "none", the mask or the password
    void* passShowBox = nullptr;
    void* passShowBtn = nullptr;
    void* passCopyBox = nullptr;
    void* passCopyBtn = nullptr;
    void* passChangeBox = nullptr;
    void* passChangeBtn = nullptr;
    void* portRow = nullptr;       // label, port, Copy; collapsed with no port to open
    void* portText = nullptr;
    void* portCopyBox = nullptr;
    void* portCopyBtn = nullptr;
};
Widgets g_w;

std::wstring Wide(const char* utf8) { return coop::text::FromUtf8Lossy(utf8); }

const wchar_t* kMask = L"\u2022\u2022\u2022\u2022-\u2022\u2022\u2022\u2022";
// The same however long the password is: the mask tells nothing about it.
const wchar_t* kPassMask = L"\u2022\u2022\u2022\u2022\u2022\u2022\u2022\u2022";

// The password as shown with Show: whole, or its start and three dots.
std::wstring Cut(const std::wstring& password) {
    if (coop::text::CountCodepoints(password) <= kPassShownMax) return password;
    return coop::text::CapCodepoints(password, kPassShownMax - 3) + L"...";
}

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

void RestoreCopyLabels() {
    for (void* b : {g_w.copyBtn, g_w.passCopyBtn, g_w.portCopyBtn})
        if (b) SetLabelOf(b, l10n::T("Copy"));
}

// The 2 s label restore of a successful copy, fired by the clipboard's tick. It holds one restore, the last copy's, so that one
// restores every Copy button.
void OnCopyLabelDue() {
    if (page_state::PageLive()) RestoreCopyLabels();
}

// What a Copy button says after its copy. The other buttons' labels go back: the clipboard no longer holds what they copied.
void SayCopied(void* btn, CB::CopyResult r, const char* what) {
    RestoreCopyLabels();
    SetLabelOf(btn, r == CB::CopyResult::Ok ? l10n::T("Copied") : l10n::T("Try again"));
    UE_LOGI("pause_players: copy of %s: %s", what, r == CB::CopyResult::Ok ? "copied"
                                                  : r == CB::CopyResult::Busy ? "clipboard busy" : "failed");
}

void OnCopyClicked(void*, void*) {
    if (!page_state::PageShown() || g_view.state != CodeState::Code || g_view.code.empty()) return;
    // The drill's red says Ok without writing the clipboard.
    const CB::CopyResult r = dev::Red("clipboard") ? CB::CopyResult::Ok : CB::CopyText(Wide(g_view.code.c_str()), &OnCopyLabelDue);
    SayCopied(g_w.copyBtn, r, "the join code");
}

void OnPassShowClicked(void*, void*) {
    if (!page_state::PageShown()) return;
    g_showPass = !g_showPass;
    detail::StatusRefresh();
}

// A secret's copy, wiped as the code's is. The password is read at the press.
void OnPassCopyClicked(void*, void*) {
    if (!page_state::PageShown()) return;
    const auto access = coop::host_access::Now();
    if (!access || access->password.empty()) return;
    const CB::CopyResult r = CB::CopyText(Wide(access->password.c_str()), &OnCopyLabelDue);
    SayCopied(g_w.passCopyBtn, r, "the password");
}

// The window's Save changed the running game's password: the reply line says which way.
void OnPasswordSaved(bool removed, bool kept) {
    if (!kept) {
        detail::ShowReply(Wide(l10n::T("The change holds until you close the game: the settings file could not be written.")));
        return;
    }
    detail::ShowReply(Wide(removed ? l10n::T("Password removed.") : l10n::T("Password changed.")));
}

// Another press, as the band's buttons are: the reply line empties and an armed crematorium is dropped.
void OnPassChangeClicked(void*, void*) {
    if (!page_state::PageShown()) return;
    detail::ShowReply(L"");
    detail::DropArm();
    ui::host_access_window::Open(&OnPasswordSaved);
}

// The number alone: it is typed into a router's form. No secret, so it stays on the clipboard for as long as the router's page
// takes to open.
void OnPortCopyClicked(void*, void*) {
    if (!page_state::PageShown() || g_view.openPort == 0) return;
    const CB::CopyResult r = CB::CopyText(std::to_wstring(g_view.openPort), &OnCopyLabelDue, CB::Wipe::Never);
    SayCopied(g_w.portCopyBtn, r, "the port");
}

void OnNewCodeClicked(void*, void*) {
    if (!page_state::PageShown() || !g_view.renew || g_view.renewBusy) return;
    g_view.renew();
}

void OnRetryClicked(void*, void*) {
    if (!page_state::PageShown() || !g_view.retry) return;
    g_view.retry();
}

// As wide as its label, so a word of any language stays inside it; Show and Hide share one button, which follows the word it says.
void* SmallButton(void* hbox, void* donor, const char* label, void** outBox, void (*onClick)(void*, void*)) {
    void* box = nullptr;
    void* const btn = NS::BuildSizedButton(hbox, donor, Wide(label).c_str(), NS::kFooterBtnPx, 0.f, kSmallBtnH, &box);
    if (!btn || !box) return nullptr;
    NS::SetSlotPadding(NS::SlotOf(box), P::off::UHorizontalBoxSlot_Padding, 6.f, 0.f, 0.f, 0.f);
    if (!WC::BindClicked(btn, onClick)) return nullptr;
    *outBox = box;
    return btn;
}

void SetTip(void* btn, const std::wstring& tip) {
    ui::mod_settings::calls::SetText(btn, L"Widget", L"SetToolTipText", L"InToolTipText", tip.c_str());  // deslop: allow raw-string -- a reflected name of the game's own function, never shown
}

// Unreachable is retried by the announcer on its own schedule; the sentence says so. A refusal is said as the refusal notice says
// it, the master's word worded by host_notice::RefusalPhrase.
std::string Sentence(const JoinCodeView& v) {
    switch (v.state) {
    case CodeState::Getting:     return l10n::T("Getting a code...");
    case CodeState::ServicesOff: return l10n::T("No code: Master server and relay are off. With Port forwarding (UDP), "
                                                  "friends use Join by IP.");
    case CodeState::Unreachable: return l10n::T("No code yet: the server list is unreachable (retrying)");
    case CodeState::Unsupported: return l10n::T("No code: this server list does not support codes");
    case CodeState::Insecure:    return l10n::T("No code: this server list is not on a secure connection");
    case CodeState::Refused: {
        const std::string phrase = coop::host_notice::RefusalPhrase(v.refusedWord);
        if (phrase.empty()) return l10n::T("The server list refused to list this game.");
        char text[256];
        l10n::Fmt(text, sizeof(text), l10n::T("The server list refused to list this game (%s)."), phrase.c_str());
        return text;
    }
    default:                     return "";
    }
}

}  // namespace

namespace detail {

bool BuildStatus(void* column, void* donorBtn, bool host) {
    g_w = Widgets{};
    // Line 1: the count at the left, the listed toggle at the right.
    void* const line1 = NS::Spawn(L"HorizontalBox", column);
    if (!line1) return false;
    if (void* s = NS::AddVFill(column, line1, 0.f, NS::kFill, NS::kTop))
        NS::SetSlotPadding(s, P::off::UVerticalBoxSlot_Padding, sizes::kLineInsetPx, 6.f, 0.f, 0.f);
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

    // A guest's line under the count: what this PC lacks of the host's custom content. Collapsed until ShowMissingFiles.
    if (!host) {
        g_w.missing = NS::AddText(column, L"", 12, NS::Text(), NS::kJustLeft, 0.f);
        if (!g_w.missing) return false;
        U::SetAutoWrapText(g_w.missing, true);
        if (void* s = NS::SlotOf(g_w.missing))
            NS::SetSlotPadding(s, P::off::UVerticalBoxSlot_Padding, sizes::kLineInsetPx, 6.f, sizes::kLineInsetPx, 0.f);
        E::SetWidgetVisibility(g_w.missing, 1);   // ESlateVisibility Collapsed
    }

    // Line 2: the join code (host only).
    g_w.codeBox = NS::Spawn(L"VerticalBox", column);
    g_w.codeRow = g_w.codeBox ? NS::Spawn(L"HorizontalBox", g_w.codeBox) : nullptr;
    if (!g_w.codeRow) return false;
    if (void* s = NS::AddVFill(column, g_w.codeBox, 0.f, NS::kFill, NS::kTop))
        NS::SetSlotPadding(s, P::off::UVerticalBoxSlot_Padding, sizes::kLineInsetPx, 6.f, 0.f, 0.f);
    NS::AddVFill(g_w.codeBox, g_w.codeRow, 0.f, NS::kFill, NS::kCenter);
    NS::AddText(g_w.codeRow, Wide(l10n::T("Code:")).c_str(), 12, NS::Text(), NS::kJustLeft, 0.f);
    g_w.codeText = NS::AddText(g_w.codeRow, L"", 12, NS::Value(), NS::kJustLeft, 0.f);
    if (!g_w.codeText) return false;
    NS::SetSlotPadding(NS::SlotOf(g_w.codeText), P::off::UHorizontalBoxSlot_Padding, 6.f, 0.f, 0.f, 0.f);
    g_w.showBtn = SmallButton(g_w.codeRow, donorBtn, l10n::T("Show"), &g_w.showBox, &OnShowClicked);
    g_w.copyBtn = SmallButton(g_w.codeRow, donorBtn, l10n::T("Copy"), &g_w.copyBox, &OnCopyClicked);
    g_w.newBtn = SmallButton(g_w.codeRow, donorBtn, l10n::T("New code"), &g_w.newBox, &OnNewCodeClicked);
    g_w.msgRow = NS::Spawn(L"HorizontalBox", g_w.codeBox);
    if (!g_w.msgRow) return false;
    NS::AddVFill(g_w.codeBox, g_w.msgRow, 0.f, NS::kFill, NS::kCenter);
    g_w.message = NS::AddText(g_w.msgRow, L"", 12, NS::Dim(), NS::kJustLeft, 0.f);
    g_w.retryBtn = SmallButton(g_w.msgRow, donorBtn, l10n::T("Retry"), &g_w.retryBox, &OnRetryClicked);
    g_w.until = NS::AddText(g_w.codeBox, L"", 12, NS::Dim(), NS::kJustLeft, 0.f);
    // A long refusal wraps before Retry and the panel's edge; the slot stays as wide as its text, so Retry follows a short one.
    if (!U::SetTextWrapAt(g_w.message, kMessageWrapPx))
        UE_LOGW("pause_players: the join code's sentence keeps to one line -- its wrap width did not resolve");
    if (!g_w.showBtn || !g_w.copyBtn || !g_w.newBtn || !g_w.message || !g_w.retryBtn || !g_w.until) {
        UE_LOGE("pause_players: the join code line did not build or bind");
        ForgetStatus();
        return false;
    }
    // The tip tells what a code lets a stranger do; it sits on the three buttons, the only part of the line that takes a pointer.
    const std::wstring tip = Wide(l10n::T("Anyone with this code can find your game, and for a port forwarding game, its IP. "
                                          "Give it only to friends."));
    for (void* b : {g_w.showBtn, g_w.copyBtn, g_w.newBtn}) SetTip(b, tip);

    // Line 3: the password (host only), apart from the code area: a game with no code still has one.
    g_w.passRow = NS::Spawn(L"HorizontalBox", column);
    if (!g_w.passRow) return false;
    if (void* s = NS::AddVFill(column, g_w.passRow, 0.f, NS::kFill, NS::kTop))
        NS::SetSlotPadding(s, P::off::UVerticalBoxSlot_Padding, sizes::kLineInsetPx, 6.f, 0.f, 0.f);
    NS::AddText(g_w.passRow, Wide(l10n::T("Password:")).c_str(), 12, NS::Text(), NS::kJustLeft, 0.f);
    void* const passBox = WF::AddWrappedText(g_w.passRow, "", 12, NS::Value(), NS::kJustLeft, kPassMaxW, 6.f);
    g_w.passText = passBox ? U::ChildAt(passBox, 0) : nullptr;
    if (!g_w.passText) return false;
    g_w.passShowBtn = SmallButton(g_w.passRow, donorBtn, l10n::T("Show"), &g_w.passShowBox, &OnPassShowClicked);
    g_w.passCopyBtn = SmallButton(g_w.passRow, donorBtn, l10n::T("Copy"), &g_w.passCopyBox, &OnPassCopyClicked);
    g_w.passChangeBtn = SmallButton(g_w.passRow, donorBtn, l10n::T("Change"), &g_w.passChangeBox, &OnPassChangeClicked);
    if (!g_w.passShowBtn || !g_w.passCopyBtn || !g_w.passChangeBtn) {
        UE_LOGE("pause_players: the password line did not build or bind");
        ForgetStatus();
        return false;
    }

    // Line 4: the port to open (host only), apart from the code area: a game with no code still listens on it.
    g_w.portRow = NS::Spawn(L"HorizontalBox", column);
    if (!g_w.portRow) return false;
    if (void* s = NS::AddVFill(column, g_w.portRow, 0.f, NS::kFill, NS::kTop))
        NS::SetSlotPadding(s, P::off::UVerticalBoxSlot_Padding, sizes::kLineInsetPx, 6.f, 0.f, 0.f);
    NS::AddText(g_w.portRow, Wide(l10n::T("Port to forward:")).c_str(), 12, NS::Text(), NS::kJustLeft, 0.f);
    g_w.portText = NS::AddText(g_w.portRow, L"", 12, NS::Value(), NS::kJustLeft, 0.f);
    if (!g_w.portText) return false;
    NS::SetSlotPadding(NS::SlotOf(g_w.portText), P::off::UHorizontalBoxSlot_Padding, 6.f, 0.f, 0.f, 0.f);
    g_w.portCopyBtn = SmallButton(g_w.portRow, donorBtn, l10n::T("Copy"), &g_w.portCopyBox, &OnPortCopyClicked);
    if (!g_w.portCopyBtn) {
        UE_LOGE("pause_players: the port line did not build or bind");
        ForgetStatus();
        return false;
    }
    SetTip(g_w.portCopyBtn, Wide(l10n::T("Friends outside your network can join only when this UDP port is forwarded to this PC "
                                         "in your router. Friends on your own network or on a VPN need nothing.")));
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

    const bool portLine = host && g_view.openPort != 0 && !dev::Red("port");   // the drill's red draws no line
    E::SetWidgetVisibility(g_w.portRow, portLine ? 0 : 1);
    if (portLine) {
        l10n::Fmt(buf, sizeof(buf), l10n::T("%u (UDP)"), static_cast<unsigned>(g_view.openPort));
        E::SetWidgetText(g_w.portText, Wide(buf).c_str());
    }

    // The password's line: the host's, while its game runs, whatever the code's state.
    const auto access = host ? coop::host_access::Now() : std::nullopt;
    E::SetWidgetVisibility(g_w.passRow, access ? 0 : 1);
    if (access) {
        const bool set = !access->password.empty();
        if (!set) g_showPass = false;   // a password set later starts masked
        const std::wstring shown = !set       ? Wide(l10n::Tc("password line", "none"))
                                   : g_showPass ? Cut(Wide(access->password.c_str()))
                                                : std::wstring(kPassMask);
        E::SetWidgetText(g_w.passText, shown.c_str());
        E::SetWidgetVisibility(g_w.passShowBox, set ? 0 : 1);
        E::SetWidgetVisibility(g_w.passCopyBox, set ? 0 : 1);
        SetLabelOf(g_w.passShowBtn, g_showPass ? l10n::T("Hide") : l10n::T("Show"));
    }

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
        E::SetWidgetText(g_w.until, Wide(l10n::T("Code works until this game ends (Master server and relay are off)")).c_str());
    } else {
        E::SetWidgetText(g_w.message, Wide(Sentence(g_view).c_str()).c_str());
    }
}

void ShowMissingFiles(uint32_t files) {
    if (!g_w.missing) return;
    E::SetWidgetVisibility(g_w.missing, files != 0 ? 0 : 1);
    if (files == 0) return;
    char line[256];
    if (l10n::Fmt(line, sizeof(line),
                  l10n::Tn("The host has %d file you have not downloaded. Without it, models are plain boxes, pictures are "
                           "not shown and you see the host's backup skin.",
                           "The host has %d files you have not downloaded. Without them, models are plain boxes, pictures "
                           "are not shown and you see the host's backup skin.",
                           files),
                  static_cast<int>(files)) >= 0)
        E::SetWidgetText(g_w.missing, Wide(line).c_str());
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

uint16_t OpenPortNow() { return g_view.openPort; }
void* PortCopyButtonNow() { return g_w.portCopyBtn; }
void* PasswordChangeButtonNow() { return g_w.passChangeBtn; }
void* PasswordShowButtonNow() { return g_w.passShowBtn; }

std::wstring PasswordTextNow() {
    std::wstring out;
    if (g_w.passRow && ue_wrap::umg::WidgetVisibility(g_w.passRow) == uint8_t{0})
        ui::mod_settings::calls::GetText(g_w.passText, L"TextBlock", L"GetText", out);
    return out;
}

std::wstring PortTextNow() {
    std::wstring out;
    if (g_w.portRow && ue_wrap::umg::WidgetVisibility(g_w.portRow) == uint8_t{0})
        ui::mod_settings::calls::GetText(g_w.portText, L"TextBlock", L"GetText", out);
    return out;
}

std::wstring FilesTextNow() {
    std::wstring out;
    if (g_w.missing && ue_wrap::umg::WidgetVisibility(g_w.missing) == uint8_t{0})
        ui::mod_settings::calls::GetText(g_w.missing, L"TextBlock", L"GetText", out);
    return out;
}

void StatusClose() {
    RestoreCopyLabels();
}

void StatusSessionEnd() {
    g_view = JoinCodeView{};
    g_show = false;
    g_showPass = false;
    StatusRefresh();
}

void ForgetStatus() {
    for (void* b : {g_w.listed, g_w.showBtn, g_w.copyBtn, g_w.newBtn, g_w.retryBtn, g_w.passShowBtn, g_w.passCopyBtn,
                    g_w.passChangeBtn, g_w.portCopyBtn})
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
