// ui/browser_input_screens.cpp -- the three small native windows reached from the browser:
// Join by address (address and password), change name, and the lobby password prompt. See
// ui/browser_input_screens.h.

#include "ui/browser_input_screens.h"

#include "l10n/l10n.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/end_reason.h"
#include "coop/session/join_progress.h"
#include "coop/session/session_manager.h"
#include "coop/text/utf8_codec.h"
#include "coop/dev/direct_password_drill.h"
#include "coop/dev/text_field_drill.h"
#include "ui/native_keys.h"
#include "ui/native_screen.h"
#include "ui/native_screen_page.h"
#include "ui/native_text_field.h"
#include "ui/server_browser_native.h"

#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"

#include <windows.h>

#include <atomic>
#include <cstring>
#include <mutex>
#include <string>

namespace ui::browser_input_screens {
namespace {

namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace NS = ui::native_screen;
namespace sm = coop::session_manager;
namespace TF = ui::native_text_field;
namespace NK = ui::native_keys;
namespace SB = ui::server_browser_native;

using ue_wrap::FLinearColor;

// Small: one label, one field and two buttons, about the shape of the Language window it
// copies.
constexpr float kWindowW = 620.f;
constexpr float kWindowH = 210.f;
// What a second label and field cost, sized generously: the column ends in a spacer that
// absorbs slack, so a window too tall is cosmetic while one too short pushes its footer past
// the bottom edge. There is no fit probe on this window; the margin is the guard.
constexpr float kSecondFieldH = 96.f;
constexpr float kFieldW  = 560.f;
// The Prompt shape: 800x500, buttons 200x100.
constexpr float kPromptW = 800.f, kPromptH = 500.f, kPromptFieldW = 720.f;
constexpr float kPromptBtnW = 200.f, kPromptBtnH = 100.f;

const FLinearColor kText   = NS::Text();
const FLinearColor kAccent = NS::Accent();
const FLinearColor kBad    = NS::Bad();

// One screen's widgets.
struct Screen {
    void*      root    = nullptr;
    void*      scrim   = nullptr;
    void*      backBtn = nullptr;
    void*      okBtn   = nullptr;
    void*      status  = nullptr;
    TF::Field* field   = nullptr;
    TF::Field* field2  = nullptr;   // nullptr unless the Spec asks for one
    int32_t    index   = -1;
    std::string lastStatus;
};

Screen  g_screen[2];                 // indexed by Kind

// Which lobby the password prompt is for, captured when Connect was pressed rather than read
// back from the selection at OK: the list re-fetches every 5 s and a refresh re-sorts it, so
// the highlighted row may be a different server by then.
struct PendingJoin {
    std::string masterUrl;   // the master the lobby was listed on; the join goes through it
    std::string lobbyId;
    std::string displayName;
    int         hostProto = 0;
    std::string hostGame;
    std::string hostGameBuild;
};
PendingJoin g_pendingJoin;
void*   g_menu     = nullptr;
void*   g_switcher = nullptr;
// The page latch of whichever input window is up (one owner for the three: they replace one another).
NS::PageOwner g_page("browser_input_screens");

// The ORIGIN of a direct join: the address the Join by address window confirmed, armed until a refusal consumes it or the
// player starts another route. The refusal listener runs on whatever thread raised the refusal, so it is guarded.
struct Origin {
    std::string address;
    bool        armed = false;
};
std::mutex g_originMu;
Origin     g_origin;

void SetOrigin(const std::string& address) {
    std::lock_guard<std::mutex> lk(g_originMu);
    g_origin.address = address;
    g_origin.armed = true;
}

void ClearOrigin() {
    std::lock_guard<std::mutex> lk(g_originMu);
    g_origin = Origin{};
}

// What OpenDirectForPassword asks the next showing of the direct window to do: fill the address, clear and focus the
// password box, and say why on the status line.
struct PasswordAsk {
    std::string address;
    std::string line;
    bool        pending = false;
};
PasswordAsk g_passwordAsk;
std::mutex  g_askMu;

// What the refusal listener recorded: the refusal and the address it answers. The next main-menu tick acts on it.
struct RefusalIntent {
    bool        wrong = false;
    std::string address;
    bool        pending = false;
};
RefusalIntent g_refusalIntent;
std::mutex    g_intentMu;

// The refusal listener (join_progress::SetRefusalListener). Called from inside Fail and RefuseJoin, on whatever thread raised
// the refusal, with the notice already stashed; it only RECORDS the intent, since the notice is not ours to clear until
// Fail has returned. A password refusal of the join this window started is caught; any other code is the end-reason
// dialog's, as it was.
void OnRefusal(coop::net::EndReason code) {
    using coop::net::EndReason;
    const bool wrong = code == EndReason::WrongPassword;
    if (!wrong && code != EndReason::PasswordMissing && code != EndReason::PasswordRequired) return;
    std::string address;
    {
        std::lock_guard<std::mutex> lk(g_originMu);
        if (!g_origin.armed) return;
        address = g_origin.address;
    }
    std::lock_guard<std::mutex> lk(g_intentMu);
    g_refusalIntent = RefusalIntent{wrong, address, true};
}

// The main-menu tick after a recorded refusal, with Fail returned: acknowledges the notice (so no end-reason dialog shows),
// closes the join's origin and asks for the direct window again with the address filled and the reason under the boxes.
void TakeRefusalIntent() {
    RefusalIntent in;
    {
        std::lock_guard<std::mutex> lk(g_intentMu);
        if (!g_refusalIntent.pending) return;
        in = g_refusalIntent;
        g_refusalIntent = RefusalIntent{};
    }
    coop::join_progress::ClearNotice();
    ClearOrigin();
    OpenDirectForPassword(in.address, PasswordLine(in.wrong));
    UE_LOGI("password-catcher: %s refusal caught -- the notice is acknowledged and the direct window reopens for %s",
            in.wrong ? "wrong password" : "password needed", in.address.c_str());
}

// Which input window is up, or -1: the one whose page the owner holds.
int OpenIdx() {
    if (!g_page.Shown()) return -1;
    for (int i = 0; i < 2; ++i)
        if (g_screen[i].index == g_page.OurIndex()) return i;
    return -1;
}

int     g_buildAttempts = 0;
bool    g_toldTheUser   = false;   // stop hammering the donor lookup once it is hopeless

NK::EscapeEdge g_esc;   // Escape as window messages; a press the focused box took is skipped (TF::TookEscapePress)

std::atomic<int>      g_wantOpen{-1};
std::atomic<bool>     g_wantClose{false};
std::atomic<uint64_t> g_wantAtMs{0};
constexpr uint64_t kIntentTtlMs = 20000;

// The inverse of Idx. Two call sites open-coded the ternary, and a third screen would
// have made both confirm the wrong one.
Kind KindOf(int idx) {
    return idx == 0 ? Kind::DirectConnect : Kind::LobbyPassword;
}

int Idx(Kind k) {
    return k == Kind::DirectConnect ? 0 : 1;
}

// What each screen says, in one table so the screens cannot drift into different idioms.
// The texts are marked English (msgids), looked up where they are drawn; the confirm word is a
// button's lone word and takes the surface's context.
struct Spec {
    const char* title;
    const char* label;
    const char* hint;
    const char* confirm;
    int32_t     maxLen;
    // An optional second field; a null label means one box, which is every window but Direct
    // connect. A Spec row rather than a Kind branch in the builder, so the two shapes differ in
    // data, not in construction.
    const char* label2  = nullptr;
    const char* hint2   = nullptr;
    int32_t     maxLen2 = 0;
};
const Spec kSpec[2] = {
    // Two boxes: the address, and a password left empty when the server has none. The password cap
    // matches the LobbyPassword window's.
    {L10N_MARK("Join by address"), L10N_MARK("Server address"),
     L10N_MARK("For Open port games: the host's address, or address:port."), L10N_MARK_C("server_browser", "Connect"), 64,
     L10N_MARK("Password  (leave empty if the server has none)"), L10N_MARK("password"), 64},
    {L10N_MARK("Change name"), L10N_MARK("Your name"), L10N_MARK("your name"),
     L10N_MARK_C("server_browser", "OK"), 24},
    // The cap is 64 codepoints, not the generated length: a host may replace the generated password
    // with anything they can say out loud.
    {L10N_MARK("Password"), L10N_MARK("Server password"), L10N_MARK("password"),
     L10N_MARK_C("server_browser", "Join"), 64},
};

// Everything this screen has bound, released together: the fields, whose Release drops their delegate entries and
// registry rows, and the two buttons' click rows. A leaked row would keep answering for a widget that died with the
// menu. One helper, so no teardown path can miss one.
void ReleaseScreen(Screen& s) {
    TF::Release(s.field);
    s.field = nullptr;
    TF::Release(s.field2);
    s.field2 = nullptr;
    ue_wrap::widget_click::Unbind(s.backBtn);
    ue_wrap::widget_click::Unbind(s.okBtn);
}

void SetStatus(Screen& s, const std::string& utf8, const FLinearColor& col) {
    if (!s.status || utf8 == s.lastStatus) return;
    s.lastStatus = utf8;
    const std::wstring w = coop::text::FromUtf8Lossy(utf8.data(), utf8.size());
    E::SetWidgetText(s.status, w.c_str());
    E::SetTextBlockColorDispatch(s.status, col);
}

// A field's Enter, heard as an event (ctx is the screen's own entry of g_screen): the screen acts only
// while it is the one on screen, since a callback posted as the screen closed is stale.
void OnFieldSubmit(void* ctx);

void WireFields(Screen& s) {
    TF::SetOnSubmit(s.field, &OnFieldSubmit, &s);
    if (!s.field2) return;
    TF::SetOnSubmit(s.field2, &OnFieldSubmit, &s);
}

// Back's and the confirm's own clicks, heard as events (see OnButtonClicked below).
void OnButtonClicked(void* button, void* params);

// Binds both buttons' OnClicked. The text-field drill's red arm leaves them unbound: a dev probe's switch on the
// production path, as the Join a game button's drill has.
bool BindButtons(Screen& s) {
    if (coop::dev::text_field_drill::InputScreensBindOff()) {
        UE_LOGW("browser_input_screens: the buttons' click bind is switched off by input_screens_bind_off");
        return true;
    }
    namespace WC = ue_wrap::widget_click;
    return WC::BindClicked(s.backBtn, &OnButtonClicked) && WC::BindClicked(s.okBtn, &OnButtonClicked);
}

bool BuildOne(void* switcher, Kind kind, void* backDonor) {
    Screen& s = g_screen[Idx(kind)];
    const Spec& spec = kSpec[Idx(kind)];

    NS::WindowShell shell;
    // The direct window takes the game's Prompt shape (docs/votv-ui-style.md, Metrics: Prompt).
    const bool prompt = kind == Kind::DirectConnect;
    const float windowW = prompt ? kPromptW : kWindowW;
    const float windowH = prompt ? kPromptH : kWindowH + (spec.label2 ? kSecondFieldH : 0.f);
    const float fieldW = prompt ? kPromptFieldW : kFieldW;
    if (!NS::BuildWindowShell(switcher, windowW, windowH, coop::text::FromUtf8Lossy(l10n::T(spec.title)).c_str(),
                              shell))
        return false;
    void* col = shell.column;

    NS::AddText(col, coop::text::FromUtf8Lossy(l10n::T(spec.label)).c_str(), 16, kAccent, NS::kJustLeft, 0.f);
    // The password prompt's box and the Join by address window's second box mask what is typed.
    s.field = TF::Create(col, coop::text::FromUtf8Lossy(l10n::T(spec.hint)).c_str(), spec.maxLen, fieldW,
                         kind == Kind::LobbyPassword);
    if (!s.field) return false;
    if (spec.label2) {
        NS::AddText(col, coop::text::FromUtf8Lossy(l10n::T(spec.label2)).c_str(), 16, kAccent, NS::kJustLeft, 0.f);
        s.field2 = TF::Create(col, coop::text::FromUtf8Lossy(l10n::T(spec.hint2)).c_str(), spec.maxLen2, fieldW,
                              true);
        // The first field is released on the way out: this builder is retried from the menu tick,
        // and a bare return past a successful Create would leak a Field per retry.
        if (!s.field2) { ReleaseScreen(s); return false; }
    }
    WireFields(s);

    // The status line under the field starts empty: it says why a confirm did not take.
    s.status = NS::AddText(col, L"", 16, kText, NS::kJustLeft, 0.f);

    // A spacer with all the slack, so the footer sits at the bottom of the window. One weighted
    // empty widget; a Fill slot on the footer would make the footer's own height the window's
    // leftover.
    if (void* spacer = NS::Spawn(L"Spacer", col)) NS::AddVFill(col, spacer, 1.f, NS::kFill, NS::kFill);

    // Footer: Back at the left, the confirm at the right, where every native VOTV window puts its confirm. The prompt shape's
    // buttons are 200x100.
    if (void* footRow = NS::Spawn(L"HorizontalBox", col)) {
        const std::wstring backLabel = coop::text::FromUtf8Lossy(l10n::Tc("server_browser", "Back"));
        const std::wstring okLabel = coop::text::FromUtf8Lossy(l10n::Tc("server_browser", spec.confirm));
        void* backBox = nullptr;
        void* okBox = nullptr;
        if (prompt) {
            s.backBtn = NS::BuildSizedButton(footRow, backDonor, backLabel.c_str(), NS::kPromptBtnPx, kPromptBtnW, kPromptBtnH, &backBox);
            void* gap = NS::Spawn(L"Spacer", footRow);
            if (gap) NS::AddHFill(footRow, gap, 1.f, NS::kFill, NS::kFill);
            s.okBtn = NS::BuildSizedButton(footRow, backDonor, okLabel.c_str(), NS::kPromptBtnPx, kPromptBtnW, kPromptBtnH, &okBox);
        } else {
            s.backBtn = NS::BuildButton(footRow, backDonor, backLabel.c_str(), NS::kPromptBtnPx);
            void* gap = NS::Spawn(L"Spacer", footRow);
            if (gap) NS::AddHFill(footRow, gap, 1.f, NS::kFill, NS::kFill);
            s.okBtn = NS::BuildButton(footRow, backDonor, okLabel.c_str(), NS::kPromptBtnPx);
        }
        // Released here too: the next tick rebuilds and mints a second Field, stranding this one in
        // the module's live list.
        if (!s.backBtn || !s.okBtn || !BindButtons(s)) { ReleaseScreen(s); return false; }
        NS::SetHSlot(NS::SlotOf(prompt ? backBox : s.backBtn), 0.f, NS::kLeft, NS::kCenter);
        NS::SetHSlot(NS::SlotOf(prompt ? okBox : s.okBtn), 0.f, NS::kRight, NS::kCenter);
        NS::AddVFill(col, footRow, 0.f, NS::kFill, NS::kBottom);
    }

    s.root = shell.root;
    s.scrim = shell.scrim;
    // The add's return is checked, so an IndexOfChild of -1 has a reason the log can name.
    void* slot = U::AddChild(switcher, s.root);
    s.index = U::IndexOfChild(switcher, s.root);
    if (s.index < 0) {
        UE_LOGE("browser_input_screens: built '%s' but could NOT place it in the menu "
                "switcher (AddChild slot=%p, GetChildIndex=-1) -- it cannot be shown this "
                "menu", spec.title, slot);
        // The field goes with it: clearing the root alone leaves the heap Field alive and in the
        // live list, and the next tick rebuilds and leaks another. Release, not Destroy: the tree
        // just built is orphaned.
        ReleaseScreen(s);
        s.root = nullptr;
        return false;
    }
    return true;
}

void Hide(const char* why);

// The confirm, each screen's one action. The address is written to the ini so the answer
// survives the session.
void Confirm(Kind kind) {
    Screen& s = g_screen[Idx(kind)];
    const std::string value = TF::Text(s.field);
    if (kind == Kind::LobbyPassword) {
        if (value.empty()) {
            SetStatus(s, l10n::T("Type the password this server was locked with."), kBad);
            return;
        }
        // Handed over, never stored: SetJoinPassword holds it for one join attempt and nothing
        // writes it to the ini, the file people paste into bug reports.
        sm::SetJoinPassword(value);
        coop::net::Refusal refused;
        if (!sm::JoinLobby(g_pendingJoin.masterUrl, g_pendingJoin.lobbyId,
                           g_pendingJoin.displayName, g_pendingJoin.hostProto,
                           g_pendingJoin.hostGame, g_pendingJoin.hostGameBuild, &refused)) {
            // Dropped on a refusal, so it cannot ride into the next connection the player makes.
            sm::SetJoinPassword("");
            // A refusal before the start is on screen as the connect-failed notice already.
            if (refused.code == coop::net::EndReason::None)
                SetStatus(s, l10n::T("Could not start that connection -- another action is already "
                                     "in flight."), kBad);
            return;
        }
        UE_LOGI("browser_input_screens: join with a password accepted -- join_progress "
                "owns the player from here");
        Hide("joining");
        return;
    }

    if (value.empty()) {
        SetStatus(s, l10n::T("Type an address first -- host or host:port."), kBad);
        return;
    }
    // The text-field drill reads what Enter confirmed and starts no connection (a dev probe's seam, as the
    // Join a game button's click bind has).
    if (coop::dev::text_field_drill::TakeConfirm(value)) return;
    // ConnectDirect owns the refusal: it parses the address and answers false for a bad one, so
    // there is no second parser here. The password is this window's second box and is set
    // unconditionally: an empty box writes an empty string, which is both "this server has none"
    // and the clear that stops a value typed for a previous server riding along. An open server
    // ignores whatever is typed: the host sets the password-required flag only when its own lobby
    // password is non-empty, and its check sits inside that branch.
    sm::SetJoinPassword(s.field2 ? TF::Text(s.field2) : std::string());
    SetOrigin(value);   // armed before the call: a pre-flight refusal is raised from inside it
    coop::net::Refusal refused;
    if (!sm::ConnectDirect(value, &refused)) {
        // A refusal before the start is on screen as the connect-failed notice already.
        if (refused.code == coop::net::EndReason::None)
            SetStatus(s, l10n::T("Could not connect to that address -- check it, or another action is "
                                 "already in flight."), kBad);
        return;
    }
    // Written only after the accept gate passed: the row means the last address actually tried and
    // accepted, so a typo cannot overwrite a known-good address.
    coop::config::SetValue(::coop::config_registry::rows::browser_lastdirect, value.c_str());
    UE_LOGI("browser_input_screens: direct connect accepted -- join_progress owns the "
            "player from here");
    Hide("connecting");
}

// Wait: the switcher's index could not be read and no page is known to return to, so nothing was
// written; the caller keeps its open intent and asks again next tick.
NS::PageOwner::ShowResult Show(Kind kind) {
    Screen& s = g_screen[Idx(kind)];
    if (!g_switcher || !s.root || s.index < 0) return NS::PageOwner::ShowResult::Already;
    // A sibling replaces a sibling: if the other input screen is up, the page to restore is the one
    // before all of us, not the one being replaced, or Back walks into a screen no longer listening.
    // The owner records the prior page only when nothing of ours is showing.
    g_page.SetOurIndex(s.index);
    const NS::PageOwner::ShowResult shown = g_page.Show(g_switcher, true);
    if (shown == NS::PageOwner::ShowResult::Wait) return shown;
    g_esc.Reset();
    s.lastStatus.clear();
    SetStatus(s, "", kText);

    // Prefilled from the row it writes, except the password, which opens empty: the address is the
    // player's own, while a box carrying the last server's secret is a leak between two lobbies.
    if (kind == Kind::LobbyPassword)      TF::SetText(s.field, std::string());
    else
        TF::SetText(s.field,
                    coop::config::ResolveString(::coop::config_registry::rows::browser_lastdirect));
    // The second box opens empty for the same reason.
    if (s.field2) TF::SetText(s.field2, std::string());
    // Focused on open, on the box the player always fills in. The engine's own Tab navigation moves to
    // the other; so does a click, which focuses the box it lands on.
    TF::Focus(s.field);
    // A refused password sends the player back here: the address filled, the password box cleared and focused, and the
    // reason under the boxes (OpenDirectForPassword).
    if (kind == Kind::DirectConnect) {
        PasswordAsk ask;
        {
            std::lock_guard<std::mutex> lk(g_askMu);
            ask = g_passwordAsk;
            g_passwordAsk = PasswordAsk{};
        }
        if (ask.pending) {
            TF::SetText(s.field, ask.address);
            if (s.field2) {
                TF::SetText(s.field2, std::string());
                TF::Focus(s.field2);
            }
            SetStatus(s, ask.line, kBad);
        }
    }
    UE_LOGI("browser_input_screens: shown '%s'", kSpec[Idx(kind)].title);
    return shown;
}

void Hide(const char* why) {
    const int open = OpenIdx();
    if (open >= 0) {
        Screen& s = g_screen[open];
        TF::Blur(s.field);
        if (s.field2) TF::Blur(s.field2);
    }
    g_page.Hide(g_switcher, why);
}

// Back returns to the browser, not the main menu: these windows are only reached from it.
// Restoring the index alone is not enough, since the browser tracks its own shown flag; Open
// puts both back in agreement.
void BackToBrowser() {
    ClearOrigin();   // the player left the screen: a later refusal is not this join's
    Hide("BACK");
    SB::Open();
}

// Enter in either box confirms, so the confirm button is optional. Escape in either box only leaves
// the box: the typing stays and the screen stays. The box records that press (TF::TookEscapePress),
// and PollChrome skips its release, so one Escape never also closes the window.
void OnFieldSubmit(void* ctx) {
    const int idx = static_cast<int>(static_cast<Screen*>(ctx) - g_screen);
    if (OpenIdx() == idx) Confirm(KindOf(idx));
}

// Back's and the confirm's own click, caught as the engine completes it (ue_wrap/widget_click): Slate delivers it only to
// the window it happened in, so no foreground test is needed. The screen acts only while it is the one on screen, since
// a click delivered as the screen closed is stale.
void OnButtonClicked(void* button, void* /*params*/) {
    const int open = OpenIdx();
    if (open < 0) return;
    const Screen& s = g_screen[open];
    if (button == s.backBtn) BackToBrowser();
    else if (button == s.okBtn) Confirm(KindOf(open));
}

void PollChrome() {
    const int open = OpenIdx();
    if (open < 0) return;

    // Escape with no field holding the keyboard goes back, on the release of a press that began while
    // the window was live. A focused box takes the Escape itself and records that press's id: its
    // release is skipped here.
    uint32_t press = 0;
    if (g_esc.Take(press) && !TF::TookEscapePress(press)) {
        BackToBrowser();
        return;
    }
}

}  // namespace

void Open(Kind kind) {
    ClearOrigin();   // a route the player chose: no earlier direct join is waiting on a refusal
    g_wantOpen.store(Idx(kind), std::memory_order_relaxed);
    g_wantAtMs.store(::GetTickCount64(), std::memory_order_relaxed);
}

void OpenDirectForPassword(const std::string& address, const std::string& line) {
    {
        std::lock_guard<std::mutex> lk(g_askMu);
        g_passwordAsk = PasswordAsk{address, line, true};
    }
    Open(Kind::DirectConnect);
}

void OpenPasswordPrompt(const std::string& masterUrl, const std::string& lobbyId,
                        const std::string& displayName, int hostProto,
                        const std::string& hostGame, const std::string& hostGameBuild) {
    // The row travels with the request (see PendingJoin). Written before the intent is published
    // and read on the game thread after the intent is consumed: one writer, one reader, a tick
    // between them.
    g_pendingJoin.masterUrl   = masterUrl;
    g_pendingJoin.lobbyId     = lobbyId;
    g_pendingJoin.displayName = displayName;
    g_pendingJoin.hostProto   = hostProto;
    g_pendingJoin.hostGame    = hostGame;
    g_pendingJoin.hostGameBuild = hostGameBuild;
    Open(Kind::LobbyPassword);
}

void Close() {
    g_wantOpen.store(-1, std::memory_order_relaxed);
    g_wantClose.store(true, std::memory_order_relaxed);
}

bool IsOpen() { return g_page.Shown(); }

std::string FieldText(Kind kind) {
    const TF::Field* f = g_screen[Idx(kind)].field;
    return f ? TF::Text(f) : std::string();
}

void* FieldBox(Kind kind) {
    return TF::Box(g_screen[Idx(kind)].field);
}

void* ConfirmButton(Kind kind) {
    return g_screen[Idx(kind)].okBtn;
}

bool FieldFocused(Kind kind) {
    return TF::Focused(g_screen[Idx(kind)].field);
}

std::string SecondFieldText(Kind kind) {
    const TF::Field* f = g_screen[Idx(kind)].field2;
    return f ? TF::Text(f) : std::string();
}

bool SecondFieldFocused(Kind kind) {
    return TF::Focused(g_screen[Idx(kind)].field2);
}

std::string PasswordLine(bool wrong) {
    return wrong ? l10n::T("Wrong password.") : l10n::T("This server needs a password.");
}

std::string StatusText(Kind kind) {
    return g_screen[Idx(kind)].lastStatus;
}

bool OriginArmed() {
    std::lock_guard<std::mutex> lk(g_originMu);
    return g_origin.armed;
}

void OnMenuTick(void* menu, void* switcher) {
    if (!menu || !switcher) return;
    g_switcher = switcher;
    // The catcher's red leaves the listener unregistered, so a refused password reaches the end-reason dialog as it did.
    static const bool listening = [] {
        if (!coop::dev::direct_password_drill::CatcherOff()) coop::join_progress::SetRefusalListener(&OnRefusal);
        return true;
    }();
    (void)listening;
    TakeRefusalIntent();
    coop::dev::text_field_drill::Tick(menu);
    coop::dev::direct_password_drill::Tick(menu);

    if (menu != g_menu) {
        g_menu = menu;
        for (Screen& s : g_screen) {
            // Release, not Destroy: the widgets died with the menu instance, so the field must
            // unhook its focus and free its handle without dispatching RemoveChild into a tree that
            // no longer exists.
            ReleaseScreen(s);
            s = Screen{};
        }
        g_page.ForgetMenu();
        g_buildAttempts = 0;
    }

    if (!g_screen[0].root || !g_screen[1].root) {
        // Backed off, since the retry is not free: each attempt walks the switcher's children with
        // an engine call and a string per child, plus a donor lookup, every menu tick, on exactly
        // the path a version migration lands on.
        if (g_toldTheUser) {
            static uint64_t sNextTryMs = 0;
            const uint64_t now = ::GetTickCount64();
            if (now < sNextTryMs) return;
            sNextTryMs = now + 1000;
        }
        void* saveSlots = NS::SwitcherChild(switcher, L"ui_saveSlots_C");
        void* backDonor = NS::DonorField(saveSlots, L"button_back");
        if (!backDonor) {
            // Fail closed and retry. The browser owns the loud alarm for a missing donor; these
            // screens are reached through it, so a second dialog would only stack on the first.
            if (++g_buildAttempts == 15) {
                g_toldTheUser = true;
                UE_LOGE("browser_input_screens: ui_saveSlots_C.button_back absent after %d "
                        "attempts -- NOT building the input windows", g_buildAttempts);
            }
            return;
        }
        // A failed build counts, so a build that fails for another reason also backs off instead of
        // re-spawning widgets every tick.
        if (!g_screen[0].root && !BuildOne(switcher, Kind::DirectConnect, backDonor)) {
            if (++g_buildAttempts >= 15) g_toldTheUser = true;
            return;
        }
        if (!g_screen[1].root && !BuildOne(switcher, Kind::LobbyPassword, backDonor)) {
            if (++g_buildAttempts >= 15) g_toldTheUser = true;
            return;
        }
        UE_LOGI("browser_input_screens: input windows built (direct=%d password=%d)",
                g_screen[0].index, g_screen[1].index);
    }

    if (g_wantClose.exchange(false, std::memory_order_relaxed)) Hide("requested");
    const int want = g_wantOpen.exchange(-1, std::memory_order_relaxed);
    if (want >= 0) {
        const uint64_t age = ::GetTickCount64() - g_wantAtMs.load(std::memory_order_relaxed);
        if (age <= kIntentTtlMs) {
            // The browser closes first: both are children of one switcher, and a sibling opening on top
            // of a live browser would restore the browser's index. A close that is held (its read of
            // the switcher failed) keeps the intent, and the whole step runs again next tick; so does
            // a Wait.
            if (SB::CloseNow() || Show(KindOf(want)) == NS::PageOwner::ShowResult::Wait)
                NS::KeepIntent(g_wantOpen, want, -1);
        } else {
            UE_LOGW("browser_input_screens: an open request expired unconsumed after %llu ms",
                    static_cast<unsigned long long>(age));
        }
    }

    // Reconciled against the live index in both directions. Closed is observed below; open is
    // observed here, so a caller that restores one of these screens by index gets a live screen.
    const int open = OpenIdx();
    if (open < 0) {
        const std::optional<int32_t> live = NS::ActiveIndex();
        if (!live || *live < 0) return;   // no reading: nothing to revive on
        for (int i = 0; i < 2; ++i) {
            if (!g_screen[i].root || g_screen[i].index != *live) continue;
            g_page.Adopt(*live);
            g_esc.Reset();
            break;
        }
        if (OpenIdx() < 0) return;
    } else {
        // A failed read of the index is no evidence of a move (see the page owner), and a hide
        // waiting on one takes the whole tick.
        switch (g_page.Tick(g_switcher, true)) {
        case NS::PageOwner::Step::Closed:
            // Both, as Hide does: blurring only the first left the focus on the password box with
            // nothing ticking it, so every keystroke landed in an invisible box and Escape could not
            // close the browser.
            TF::Blur(g_screen[open].field);
            TF::Blur(g_screen[open].field2);
            return;
        case NS::PageOwner::Step::Idle:
        case NS::PageOwner::Step::Held:
            return;
        case NS::PageOwner::Step::Revived:
        case NS::PageOwner::Step::Live:
            break;
        }
    }

    PollChrome();
}

}  // namespace ui::browser_input_screens
