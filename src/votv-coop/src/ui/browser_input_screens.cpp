// ui/browser_input_screens.cpp -- the small native windows reached from the browser:
// Join by IP (address and password), Join by code (a masked code and the password the host's
// ask uses) and the lobby password prompt. See ui/browser_input_screens.h.

#include "ui/browser_input_screens.h"

#include "l10n/l10n.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/end_reason.h"
#include "coop/net/online_services.h"
#include "coop/session/session_manager.h"
#include "coop/text/utf8_codec.h"
#include "coop/dev/direct_password_drill.h"
#include "coop/dev/text_field_drill.h"
#include "ui/browser_code_window.h"
#include "ui/native_keys.h"
#include "ui/native_screen.h"
#include "ui/native_screen_footer.h"
#include "ui/native_screen_page.h"
#include "ui/native_text_field.h"
#include "ui/password_catcher.h"
#include "ui/server_browser_page.h"    // the browser this one hands over to and returns to
#include "ui/services_turn_on.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"
#include "ue_wrap/engine/widget_state.h"

#include <windows.h>

#include <atomic>
#include <cstring>
#include <mutex>
#include <optional>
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
namespace SB = ui::server_browser_page;
namespace CW = ui::browser_code_window;

using ue_wrap::FLinearColor;

// Small: one label, one field and the one footer (ui/native_screen_footer), about the shape of the Language window it
// copies. The footer's buttons are 44 high, so the height has room for them.
constexpr float kWindowW = 620.f;
constexpr float kWindowH = 240.f;
// What a second label and field cost, sized generously: the column ends in a spacer that
// absorbs slack, so a window too tall is cosmetic while one too short pushes its footer past
// the bottom edge. There is no fit probe on this window; the margin is the guard.
constexpr float kSecondFieldH = 96.f;
constexpr float kFieldW  = 560.f;

const FLinearColor kText   = NS::Text();
const FLinearColor kAccent = NS::Accent();
const FLinearColor kBad    = NS::Bad();

// One screen's widgets.
struct Screen {
    void*      root    = nullptr;
    void*      scrim   = nullptr;
    void*      backBtn = nullptr;
    void*      okBtn   = nullptr;
    void*      altBtn  = nullptr;   // a secondary action the Spec asks for (the code window's Join by IP), nullptr otherwise
    void*      turnOnBtn = nullptr;   // the code window's Turn on, after Join by IP, nullptr otherwise
    void*      status  = nullptr;
    void*      label   = nullptr;   // the first box's label, which the code window rewrites at every showing
    void*      label2  = nullptr;   // the second box's label, nullptr unless the Spec asks for one
    TF::Field* field   = nullptr;
    TF::Field* field2  = nullptr;   // nullptr unless the Spec asks for one
    int32_t    index   = -1;
    std::string lastStatus;
    ue_wrap::CachedObjRef rootRef;   // the root again, for a caller that is not the menu's tick
};

// How many windows there are: the Spec table's size, which every loop over the windows takes.
constexpr int kScreens = 3;
Screen  g_screen[kScreens];          // indexed by Kind

// Which lobby the password prompt is for, captured when Connect was pressed rather than read back from the selection at OK:
// the list re-fetches every 5 s and a refresh re-sorts it, so the highlighted row may be a different server by then.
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
// The page latch of whichever input window is up (one owner for the two: they replace one another).
NS::PageOwner g_page("browser_input_screens");

// Which input window is up, or -1: the one whose page the owner holds.
int OpenIdx() {
    if (!g_page.Shown()) return -1;
    for (int i = 0; i < kScreens; ++i)
        if (g_screen[i].index == g_page.OurIndex()) return i;
    return -1;
}

// Whether every window of the table is built in this menu instance.
bool AllBuilt() {
    for (const Screen& s : g_screen)
        if (!s.root) return false;
    return true;
}

int     g_buildAttempts = 0;
bool    g_toldTheUser   = false;   // stop hammering the donor lookup once it is hopeless

NK::EscapeEdge g_esc;   // Escape as window messages; a press the focused box took is skipped (TF::TookEscapePress)

std::atomic<int>      g_wantOpen{-1};
std::atomic<bool>     g_wantClose{false};
std::atomic<uint64_t> g_wantAtMs{0};
constexpr uint64_t kIntentTtlMs = 20000;

// The door a window's confirm goes to: what it hands the typed text to.
enum class Door { Address, Lobby, Code };

// What each screen says, in one table so the screens cannot drift into different idioms.
// The texts are marked English (msgids), looked up where they are drawn; the confirm word is a
// button's lone word and takes the surface's context. A row's place is its Kind's value.
struct Spec {
    Door        door;
    const char* title;
    const char* label;
    const char* hint;
    const char* confirm;
    int32_t     maxLen;
    // An optional second field; a null label means one box, which is the lobby password prompt. A Spec row rather than a
    // Kind branch in the builder, so the shapes differ in data, not in construction.
    const char* label2  = nullptr;
    const char* hint2   = nullptr;
    int32_t     maxLen2 = 0;
    // Whether the first box masks what is typed: a password, and a game code (a capability on a stream).
    bool        maskFirst = false;
    // Optional secondary buttons after Back: the code window's Join by IP and Turn on, shown only while Master server and relay
    // holds the code box away (ApplyCodeView).
    const char* altLabel = nullptr;
    const char* turnOnLabel = nullptr;
};
const Spec kSpec[kScreens] = {
    // Two boxes: the address, and a password left empty when the server has none. The password cap
    // matches the LobbyPassword window's.
    {Door::Address, L10N_MARK("Join by IP"), L10N_MARK("Server address"),
     L10N_MARK("For games with port forwarding: the host's IP, or IP:port."), L10N_MARK_C("server_browser", "Connect"), 64,
     L10N_MARK("Password  (leave empty if the server has none)"), L10N_MARK("password"), 64},
    // The cap is 64 codepoints, not the generated length: a host may replace the generated password
    // with anything they can say out loud.
    {Door::Lobby, L10N_MARK("Password"), L10N_MARK("Server password"), L10N_MARK("password"),
     L10N_MARK_C("server_browser", "Join"), 64, nullptr, nullptr, 0, true},
    // The code box is masked and holds a typed code with its dash and any blanks (16 is room, not the code's 9); its label is
    // set at every showing from the selected list (CW::kLabelPublic / kLabelCustom), and the second box is the password the
    // host's ask uses, shown and empty as the IP window's is.
    {Door::Code, L10N_MARK("Join by code"), CW::kLabelPublic, L10N_MARK("ABCD-2345"),
     L10N_MARK_C("server_browser", "Join"), 16,
     L10N_MARK("Password  (leave empty if the server has none)"), L10N_MARK("password"), 64, true, L10N_MARK("Join by IP"),
     L10N_MARK("Turn on")},
};
static_assert(sizeof(kSpec) / sizeof(kSpec[0]) == kScreens, "one Spec row per window");

// The inverse of Idx: the table's order is the Kind's value, and a selftest holds it.
Kind KindOf(int idx) { return static_cast<Kind>(idx); }
int  Idx(Kind k) { return static_cast<int>(k); }

Door DoorOf(Kind k) { return kSpec[Idx(k)].door; }

// Only the IP window opens with the last address that was accepted. A game code is never written anywhere and so is never read
// back, and the password prompt opens empty like every password box.
bool PrefillsFromIni(Kind k) { return DoorOf(k) == Door::Address; }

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
    ue_wrap::widget_click::Unbind(s.altBtn);
    ue_wrap::widget_click::Unbind(s.turnOnBtn);
}

// Every window's handles and the page latch, dropped. Release, not Destroy: a tree that died with its menu takes no call.
void DropScreens() {
    for (Screen& s : g_screen) {
        ReleaseScreen(s);
        s = Screen{};
    }
    g_page.ForgetMenu();
    g_buildAttempts = 0;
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
void OnServicesChanged();   // the switch's listener (below)

// Binds both buttons' OnClicked. The text-field drill's red arm leaves them unbound: a dev probe's switch on the
// production path, as the Join a game button's drill has.
bool BindButtons(Screen& s) {
    if (coop::dev::text_field_drill::InputScreensBindOff()) {
        UE_LOGW("browser_input_screens: the buttons' click bind is switched off by input_screens_bind_off");
        return true;
    }
    namespace WC = ue_wrap::widget_click;
    return WC::BindClicked(s.backBtn, &OnButtonClicked) && WC::BindClicked(s.okBtn, &OnButtonClicked) &&
           (!s.altBtn || WC::BindClicked(s.altBtn, &OnButtonClicked)) &&
           (!s.turnOnBtn || WC::BindClicked(s.turnOnBtn, &OnButtonClicked));
}

bool BuildOne(void* switcher, Kind kind, void* backDonor) {
    Screen& s = g_screen[Idx(kind)];
    const Spec& spec = kSpec[Idx(kind)];

    NS::WindowShell shell;
    const float windowH = kWindowH + (spec.label2 ? kSecondFieldH : 0.f);
    if (!NS::BuildWindowShell(switcher, kWindowW, windowH, coop::text::FromUtf8Lossy(l10n::T(spec.title)).c_str(),
                              shell))
        return false;
    void* col = shell.column;

    s.label = NS::AddText(col, coop::text::FromUtf8Lossy(l10n::T(spec.label)).c_str(), 16, kAccent, NS::kJustLeft, 0.f);
    // The services-off sentence replaces the code window's label (browser_code_window::ViewFor), and it wraps in the column.
    if (s.label && spec.door == Door::Code) U::SetAutoWrapText(s.label, true);
    // The password prompt's box, the code box and the second box of the two join windows mask what is typed.
    s.field = TF::Create(col, coop::text::FromUtf8Lossy(l10n::T(spec.hint)).c_str(), spec.maxLen, kFieldW,
                         spec.maskFirst);
    if (!s.field) return false;
    if (spec.label2) {
        s.label2 = NS::AddText(col, coop::text::FromUtf8Lossy(l10n::T(spec.label2)).c_str(), 16, kAccent,
                               NS::kJustLeft, 0.f);
        s.field2 = TF::Create(col, coop::text::FromUtf8Lossy(l10n::T(spec.hint2)).c_str(), spec.maxLen2, kFieldW,
                              true);
        // The first field is released on the way out: this builder is retried from the menu tick,
        // and a bare return past a successful Create would leak a Field per retry.
        if (!s.field2) { ReleaseScreen(s); return false; }
    }
    WireFields(s);

    // The status line under the field starts empty: it says why a confirm did not take.
    s.status = NS::AddText(col, L"", 16, kText, NS::kJustLeft, 0.f);
    if (s.status) U::SetAutoWrapText(s.status, true);   // a long reason wraps in the column, above the footer

    // A spacer with all the slack, so the footer sits at the bottom of the window. One weighted empty widget; a Fill slot
    // on the footer would make the footer's own height the window's leftover.
    if (void* spacer = NS::Spawn(L"Spacer", col)) NS::AddVFill(col, spacer, 1.f, NS::kFill, NS::kFill);

    // The one footer: Back at the left, the confirm at the right (docs/votv-ui-style.md, Footer).
    if (void* footRow = NS::Spawn(L"HorizontalBox", col)) {
        const std::wstring backLabel = coop::text::FromUtf8Lossy(l10n::Tc("server_browser", "Back"));
        const std::wstring okLabel = coop::text::FromUtf8Lossy(l10n::Tc("server_browser", spec.confirm));
        s.backBtn = NS::BuildFooterBack(footRow, backDonor, backLabel.c_str());
        // A window with a secondary action builds it after Back; one that cannot is a footer with a hole, so the build fails.
        bool altOk = true;
        if (s.backBtn && spec.altLabel) {
            const std::wstring altLabel = coop::text::FromUtf8Lossy(l10n::T(spec.altLabel));
            s.altBtn = NS::BuildFooterSecondary(footRow, backDonor, altLabel.c_str());
            altOk = s.altBtn != nullptr;
            if (altOk && spec.turnOnLabel) {
                const std::wstring turnOnLabel = coop::text::FromUtf8Lossy(l10n::T(spec.turnOnLabel));
                altOk = (s.turnOnBtn = NS::BuildFooterSecondary(footRow, backDonor, turnOnLabel.c_str())) != nullptr;
            }
        }
        // The footer's status slot stays empty here: this window's status line is above the footer, wrapping.
        s.okBtn = s.backBtn && altOk && NS::BuildFooterStatus(footRow)
                      ? NS::BuildFooterPrimary(footRow, backDonor, okLabel.c_str()) : nullptr;
        // Released here too: the next tick rebuilds and mints a second Field, stranding this one in the module's live list.
        if (!s.backBtn || !s.okBtn || !BindButtons(s)) { ReleaseScreen(s); return false; }
        NS::AddVFill(col, footRow, 0.f, NS::kFill, NS::kBottom);
    }

    if (spec.door == Door::Code) coop::net::online_services::OnChange(&OnServicesChanged);   // kept once
    s.root = shell.root;
    s.rootRef.Set(s.root);
    s.scrim = shell.scrim;
    // The add's return is checked, so an IndexOfChild of -1 has a reason the log can name.
    void* slot = U::AddChild(switcher, s.root);
    s.index = U::IndexOfChild(switcher, s.root);
    if (s.index < 0) {
        UE_LOGE("browser_input_screens: built '%s' but could NOT place it in the menu "
                "switcher (AddChild slot=%p, GetChildIndex=-1) -- it cannot be shown this "
                "menu", spec.title, slot);
        // The field goes with it: clearing the root alone leaves the heap Field alive and in the live list, and the next
        // tick rebuilds and leaks another. Release, not Destroy: the tree just built is orphaned.
        ReleaseScreen(s);
        s.root = nullptr;
        return false;
    }
    return true;
}

void Hide(const char* why);
void RequestOpen(Kind kind);

// A confirm that returns without a join says why: the status line the player reads, and the same words in the log, so a silent
// return can be told from one that reached the join.
void Declined(Screen& s, const char* why, const FLinearColor& col) {
    UE_LOGI("browser_input_screens: confirm declined -- %s", why);
    SetStatus(s, why, col);
}

// The lobby password prompt's confirm: the typed password joins the row the prompt was opened for.
void ConfirmLobbyPassword(Screen& s) {
    const std::string value = TF::Text(s.field);
    if (value.empty()) {
        Declined(s, l10n::T("Type the password this server was locked with."), kBad);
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
            Declined(s, l10n::T("Could not start that connection -- another action is already "
                                "in flight."), kBad);
        else
            UE_LOGI("browser_input_screens: confirm declined -- the join was refused before it started (code %d), "
                    "the connect-failed notice says why", static_cast<int>(refused.code));
        return;
    }
    UE_LOGI("browser_input_screens: join with a password accepted -- join_progress "
            "owns the player from here");
    Hide("joining");
}

// The code window's view (ui/browser_code_window writes it): at every showing, and when Master server and relay changes under it.
void ApplyCodeView(Screen& s) {
    CW::Widgets w;
    w.label = s.label;
    w.box1 = TF::Box(s.field);
    w.label2 = s.label2;
    w.box2 = TF::Box(s.field2);
    w.okBtn = s.okBtn;
    w.altBtn = s.altBtn;
    w.turnOnBtn = s.turnOnBtn;
    CW::ApplyView(w);
}

// The online-services switch changed (told on the game thread): an open Join by code window takes its view anew, in place.
void OnServicesChanged() {
    Screen& s = g_screen[Idx(Kind::JoinCode)];
    if (OpenIdx() != Idx(Kind::JoinCode) || !s.rootRef.Get()) return;
    ApplyCodeView(s);
    if (CW::CurrentView().boxes) TF::Focus(s.field);   // the code box takes the keyboard, as at a showing
}

// The Join by code window's confirm (ui/browser_code_window decides). The code lives in this window's masked box and nowhere
// else, which Hide empties on every close but the join's own (a password refusal brings the window back with the code still in
// it, and the box is cleared once the join ends any other way).
void ConfirmCode(Screen& s) {
    const CW::Verdict verdict = CW::Confirm(TF::Text(s.field), s.field2 ? TF::Text(s.field2) : std::string());
    if (verdict.joined) {
        Hide("joining");
        return;
    }
    if (verdict.servicesOff) {
        ApplyCodeView(s);
        return;
    }
    if (!verdict.says.empty()) Declined(s, verdict.says.c_str(), kBad);
}

// The Join by IP window's confirm. The address is written to the ini so the answer survives the session.
void ConfirmAddress(Screen& s) {
    const std::string value = TF::Text(s.field);
    if (value.empty()) {
        Declined(s, l10n::T("Type an address first -- host or host:port."), kBad);
        return;
    }
    // The text-field drill reads what Enter confirmed and starts no connection (a dev probe's seam, as the
    // Join a game button's click bind has).
    if (coop::dev::text_field_drill::TakeConfirm(value)) {
        UE_LOGI("browser_input_screens: confirm declined -- the text-field drill took it");
        return;
    }
    // A game code typed here is no address: refused, so it is neither dialled nor kept as the last address in the ini.
    if (CW::LooksLikeCode(value)) {
        Declined(s, l10n::T("That looks like a game code: use Join by code. For a computer with this name, add its port, "
                            "as NAME:port."), kBad);
        return;
    }
    // ConnectDirect owns the refusal: it parses the address and answers false for a bad one, so there is no second parser
    // here. The password is this window's second box and is set unconditionally: an empty box writes an empty string, which
    // is both "this server has none" and the clear that stops a value typed for a previous server riding along. An open
    // server ignores whatever is typed: the host sets the password-required flag only when its own lobby password is non-
    // empty, and its check sits inside that branch.
    sm::SetJoinPassword(s.field2 ? TF::Text(s.field2) : std::string());
    coop::net::Refusal refused;
    if (!sm::ConnectDirect(value, &refused, sm::JoinRoute::DirectScreen)) {
        // A refusal before the start is on screen as the connect-failed notice already.
        if (refused.code == coop::net::EndReason::None)
            Declined(s, l10n::T("Could not connect to that address -- check it, or another action is "
                                "already in flight."), kBad);
        else
            UE_LOGI("browser_input_screens: confirm declined -- the join was refused before it started (code %d), "
                    "the connect-failed notice says why", static_cast<int>(refused.code));
        return;
    }
    // Written only after the accept gate passed: the row means the last address actually tried and
    // accepted, so a typo cannot overwrite a known-good address.
    coop::config::SetValue(::coop::config_registry::rows::browser_lastdirect, value.c_str());
    UE_LOGI("browser_input_screens: direct connect accepted -- join_progress owns the "
            "player from here");
    Hide("connecting");
}

// Each window's confirm goes to the door its table row names.
void Confirm(Kind kind) {
    Screen& s = g_screen[Idx(kind)];
    switch (DoorOf(kind)) {
    case Door::Lobby:   ConfirmLobbyPassword(s); return;
    case Door::Code:    ConfirmCode(s); return;
    case Door::Address: ConfirmAddress(s); return;
    }
}

// A window that held a code lets it go: both boxes empty. A caller with no such window (not built yet) does nothing.
void ClearCodeBoxes() {
    Screen& s = g_screen[Idx(Kind::JoinCode)];
    if (s.field) TF::SetText(s.field, std::string());
    if (s.field2) TF::SetText(s.field2, std::string());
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

    // A refused password sends the player back to the window that started the join (ui/password_catcher): the IP window gets its
    // address filled, the code window keeps the code it holds, the password box is cleared and focused, and the reason shows
    // under the boxes. The code window of a player who typed their own game's code opens with both boxes empty and the code
    // box focused, over a line saying so. An ask for the other window is left for it.
    const bool codeWindow = DoorOf(kind) == Door::Code;
    ui::password_catcher::Ask ask;
    const bool asked = DoorOf(kind) != Door::Lobby && ui::password_catcher::AskIsForCode() == codeWindow &&
                       ui::password_catcher::TakeAsk(ask);
    // The IP window opens with the last address accepted, the player's own; a game code is never read from anywhere, and the
    // code window opens empty unless it is the one a password ask returns to. The password box opens empty for the same
    // reason as every box that holds a secret: one carrying the last server's is a leak between two lobbies.
    if (PrefillsFromIni(kind))
        TF::SetText(s.field, coop::config::ResolveString(::coop::config_registry::rows::browser_lastdirect));
    else if (!(codeWindow && asked && ask.password))
        TF::SetText(s.field, std::string());
    if (s.field2) TF::SetText(s.field2, std::string());
    if (codeWindow) ApplyCodeView(s);
    // Focused on open, on the box the player always fills in; Tab or a click moves to the other.
    TF::Focus(s.field);
    if (asked) {
        if (!codeWindow) TF::SetText(s.field, ask.address);
        if (s.field2 && ask.password) TF::Focus(s.field2);
        SetStatus(s, ask.line, kBad);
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
        // The code window keeps its box only while its own join runs (the confirm hides it as "joining"); any other close,
        // Back and Escape included, lets the code go.
        if (open == Idx(Kind::JoinCode) && std::strcmp(why, "joining") != 0) ClearCodeBoxes();
    }
    g_page.Hide(g_switcher, why);
}

// Back returns to the browser, not the main menu: these windows are only reached from it. Restoring the index alone is not
// enough, since the browser tracks its own shown flag; Open puts both back in agreement.
void BackToBrowser() {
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
    else if (s.altBtn && button == s.altBtn) {
        // The code window's way out while Master server and relay is off: this window gives its place to the IP window (a sibling
        // replaces a sibling, as the password ask's reopen does). Nothing is sent and no setting is touched.
        UE_LOGI("browser_input_screens: the code window sends the player to Join by IP");
        ui::password_catcher::ForgetAsk();
        RequestOpen(Kind::DirectConnect);
    } else if (s.turnOnBtn && button == s.turnOnBtn) {
        if (const char* said = ui::services_turn_on::Press()) SetStatus(g_screen[open], l10n::T(said), kBad);
    }
}

void PollChrome() {
    const int open = OpenIdx();
    if (open < 0) return;

    // Escape with no field holding the keyboard goes back, on the release of a press that began while the window was live.
    // A focused box takes the Escape itself and records that press's id: its release is skipped here.
    uint32_t press = 0;
    if (g_esc.Take(press) && !TF::TookEscapePress(press)) {
        BackToBrowser();
        return;
    }
}

// The intent to show `kind`, performed on the next main-menu tick. Safe from any thread.
void RequestOpen(Kind kind) {
    g_wantOpen.store(Idx(kind), std::memory_order_relaxed);
    g_wantAtMs.store(::GetTickCount64(), std::memory_order_relaxed);
}

}  // namespace

void Open(Kind kind) {
    ui::password_catcher::ForgetAsk();   // a route the player chose: an ask left from an earlier refusal is not theirs
    RequestOpen(kind);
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

void OnLanguageChanged() {
    const int open = OpenIdx();
    if (open >= 0 && g_screen[open].rootRef.Get()) Hide("the language changed");   // never on a menu that died
    for (const Screen& s : g_screen)
        if (void* const root = s.rootRef.Get())
            if (void* const parent = U::WidgetParent(root)) U::RemoveChild(parent, root);
    DropScreens();
}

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

void* TurnOnButton() { return g_screen[Idx(Kind::JoinCode)].turnOnBtn; }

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

std::string StatusText(Kind kind) {
    return g_screen[Idx(kind)].lastStatus;
}

void OnMenuTick(void* menu, void* switcher) {
    if (!menu || !switcher) return;
    g_switcher = switcher;
    // A password refusal of a direct join is consumed before any notice is stashed (the catcher); its ask opens the window.
    ui::password_catcher::Install();
    if (ui::password_catcher::Tick())
        RequestOpen(ui::password_catcher::AskIsForCode() ? Kind::JoinCode : Kind::DirectConnect);
    coop::dev::text_field_drill::Tick(menu);
    coop::dev::direct_password_drill::Tick(menu);

    if (menu != g_menu) {
        g_menu = menu;
        DropScreens();
    }
    // A code join that ended in anything but a password ask (success, cancel, the player's own game, a refusal, a lost link): the
    // code the window kept is not wanted now. After the menu check above, so the box it empties belongs to the live menu.
    if (ui::password_catcher::TakeCodeSpent()) ClearCodeBoxes();

    if (!AllBuilt()) {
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
        for (int i = 0; i < kScreens; ++i) {
            if (g_screen[i].root || BuildOne(switcher, KindOf(i), backDonor)) continue;
            if (++g_buildAttempts >= 15) g_toldTheUser = true;
            return;
        }
        UE_LOGI("browser_input_screens: input windows built (direct=%d password=%d code=%d)",
                g_screen[Idx(Kind::DirectConnect)].index, g_screen[Idx(Kind::LobbyPassword)].index,
                g_screen[Idx(Kind::JoinCode)].index);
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
            ui::password_catcher::ForgetAsk();   // the window the ask was for never opened
        }
    }

    // Reconciled against the live index in both directions. Closed is observed below; open is
    // observed here, so a caller that restores one of these screens by index gets a live screen.
    const int open = OpenIdx();
    if (open < 0) {
        const std::optional<int32_t> live = NS::ActiveIndex();
        if (!live || *live < 0) return;   // no reading: nothing to revive on
        for (int i = 0; i < kScreens; ++i) {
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
            // Left by something other than its own join: the code goes, unless that join still runs (a hide held until now) or
            // ended in a password ask that brings the window back for it.
            if (open == Idx(Kind::JoinCode) && !sm::CodeJoinInFlight() && !ui::password_catcher::CodeAskStands())
                ClearCodeBoxes();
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

bool RunSelftest() {
    static bool ran = false;
    static bool passed = false;
    if (ran) return passed;
    ran = true;
    int total = 0, pass = 0;
    auto check = [&](bool ok, const char* what) {
        ++total;
        if (ok) { ++pass; return; }
        UE_LOGE("browser_input_screens selftest: FAIL %s", what);
    };
    const Kind kinds[] = {Kind::DirectConnect, Kind::LobbyPassword, Kind::JoinCode};
    for (const Kind k : kinds) check(KindOf(Idx(k)) == k, "a kind reads back from its index");
    check(sizeof(kinds) / sizeof(kinds[0]) == static_cast<size_t>(kScreens), "every kind has a window");
    // Each confirm reaches the door its window is for: a code typed in the code window must never reach the address door.
    check(DoorOf(Kind::DirectConnect) == Door::Address, "the IP window's confirm goes to the address door");
    check(DoorOf(Kind::JoinCode) == Door::Code, "the code window's confirm goes to the code door");
    check(DoorOf(Kind::LobbyPassword) == Door::Lobby, "the password prompt's confirm goes to the lobby door");
    // Nothing but the IP window opens with a remembered text; the code and the passwords are never read back.
    check(PrefillsFromIni(Kind::DirectConnect), "the IP window prefills the last address");
    check(!PrefillsFromIni(Kind::JoinCode) && !PrefillsFromIni(Kind::LobbyPassword), "no secret is prefilled");
    check(kSpec[Idx(Kind::JoinCode)].maskFirst && kSpec[Idx(Kind::LobbyPassword)].maskFirst &&
              !kSpec[Idx(Kind::DirectConnect)].maskFirst,
          "the code box and the password prompt mask, the address box shows");
    check(kSpec[Idx(Kind::JoinCode)].label2 != nullptr && kSpec[Idx(Kind::DirectConnect)].label2 != nullptr &&
              kSpec[Idx(Kind::LobbyPassword)].label2 == nullptr,
          "the two join windows carry the host's password box");
    // Only the code window offers a way to the IP window, for the moment Master server and relay takes its boxes away.
    check(kSpec[Idx(Kind::JoinCode)].altLabel != nullptr && kSpec[Idx(Kind::DirectConnect)].altLabel == nullptr &&
              kSpec[Idx(Kind::LobbyPassword)].altLabel == nullptr && kSpec[Idx(Kind::JoinCode)].turnOnLabel != nullptr,
          "the code window alone carries a Join by IP button, and a Turn on beside it");
    // The code window's label names the selected list, and a refusal takes the boxes' place.
    check(CW::RunSelftest(), "the code window's view");
    // And what the end of a code join does with the code the window holds.
    check(password_catcher::RunSelftest(), "the catcher's keep or clear at each ending");
    passed = pass == total;
    if (passed) UE_LOGI("browser_input_screens selftest: ALL PASS (%d checks)", total);
    else UE_LOGE("browser_input_screens selftest: %d/%d checks passed", pass, total);
    return passed;
}

}  // namespace ui::browser_input_screens
