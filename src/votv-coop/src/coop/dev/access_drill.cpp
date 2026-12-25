// coop/dev/access_drill.cpp -- the access drill's thread and its host, who changes the password with posted clicks and
// keys in the Players page's window and judges admission, the guest already in and the list. See
// coop/dev/access_drill.h; the guest's half is access_drill_guest.cpp. A verdict is said by the step that knows it and
// nothing runs after it; a time bound says INVALID only. The host's waits go by the wall clock: alone with the menu
// open its game is paused.

#include "coop/dev/access_drill.h"

#include "access_drill_internal.h"    // what the halves share (src-local)

#include "drill_turns.h"              // the numbered commands and the verdict (src-local)
#include "mod_settings_drill_detail.h"  // the pause menu's Escape and resume (src-local)

#include "harness/autotest.h"         // IsClientRole
#include "harness/autotest/peer_signal.h"
#include "harness/session_runtime.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/host_tools_drill_input.h"
#include "coop/net/end_reason.h"
#include "coop/net/lobby_client.h"    // LobbyRow
#include "coop/net/lobby_detail.h"
#include "coop/net/master_slots.h"
#include "coop/net/peer_admission.h"  // DrillGuessRows
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/host_access.h"
#include "coop/session/session_manager.h"
#include "ui/host_access_window.h"
#include "ui/pause_menu_state.h"
#include "ui/pause_players/pause_players_dev.h"

#include "harness/screenshot.h"
#include "l10n/l10n.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/ui_menu.h"

#include <string>
#include <vector>

namespace coop::dev::access_drill {
namespace detail {
namespace {

namespace TU    = coop::dev::drill_turns;
namespace PS    = harness::autotest::peer_signal;
namespace PA    = coop::net::peer_admission;
namespace In    = coop::dev::host_tools_drill::input;
namespace Dev   = ui::pause_players::dev;
namespace Win   = ui::host_access_window;
namespace Pause = coop::dev::mod_settings_drill::detail::pause;
namespace LD    = coop::net::lobby_detail;
namespace sm    = coop::session_manager;
using TU::OnGT;
using coop::net::EndReason;

constexpr int kGuestSlot = 1;
constexpr int kWorldBoundS = 660;
constexpr int kJoinBoundS = 360;
constexpr int kLeaveBoundS = 300;
constexpr int kClickBoundS = 30;
constexpr int kUiBoundS = 30;
constexpr int kBeatBoundS = 90;            // a Save asks for a beat at once; one that got no answer is not sent again
constexpr int kRowBoundS = 90;
constexpr ULONGLONG kListCacheMs = 5'000;  // the master answers a list from a copy at most this old
constexpr DWORD kListReadMs = static_cast<DWORD>(kListCacheMs) + 1'000;

// ---- the window -------------------------------------------------------------------------------------------

// One posted click on the widget `get` names, carried to its end. False, and the verdict said, when it cannot be made.
template <class Get>
bool Click(const char* what, Get get) {
    const char* invalid = nullptr;
    bool done = false;
    OnGT([] { In::Forget(); });
    TU::Poll(what, kClickBoundS, [&] {
        done = In::Press(get(), what, invalid);
        return done || invalid != nullptr;
    });
    if (done) return true;
    TU::Invalid("%s: %s", what, invalid ? invalid : "the click was never made");
    return false;
}

// A UI state the drill's own act leads to; INVALID when it never comes.
template <class Pred>
bool Shown(const char* what, Pred pred) {
    if (TU::Poll(what, kUiBoundS, pred)) return true;
    TU::Invalid("%s never came", what);
    return false;
}

// The open window's parts; all empty while it is closed, its Save button null with them.
Win::DevParts Window() {
    Win::DevParts p;
    Win::DevRead(p);
    return p;
}

// ---- the pictures (access_shots) --------------------------------------------------------------------------

const char* g_language = nullptr;  // the pictures' language of this step; null takes none

// The pictures of the next step are in `language`, taken by the interface before the page is built.
bool PicturesIn(const char* language) {
    if (!coop::config::ResolveFlag(coop::config_registry::rows::access_shots)) return true;
    OnGT([&] { coop::config::SetValue(coop::config_registry::rows::ui_language, language); });
    const std::string want = std::string(language) == "en" ? std::string() : std::string(language);
    if (!TU::Poll("the interface's language", kUiBoundS, [&] { return std::string(l10n::ActiveLocale()).substr(0, 2) == want; })) {
        TU::Invalid("the interface never took the language of the pictures");
        return false;
    }
    g_language = language;
    return true;
}

// A picture of what has been painted: the wait lets a changed label reach the screen.
void Shot(const char* what) {
    if (!g_language) return;
    ::Sleep(500);
    const std::string file = std::string("access-") + g_language + "-" + what + ".png";
    bool ok = false;
    OnGT([&] { ok = harness::screenshot::CaptureNamed(std::wstring(file.begin(), file.end()).c_str()); });
    UE_LOGI("access: picture %hs %hs", file.c_str(), ok ? "asked for" : "NOT taken");
    ::Sleep(500);
}

// What the open window holds as `text`.
bool BoxHolds(const std::string& text) {
    const Win::DevParts p = Window();
    return p.saveButton && p.text == text && !In::Pending();
}

bool IsMask(const std::wstring& line) {
    return !line.empty() && line.find_first_not_of(L'\u2022') == std::wstring::npos;
}

// What the page's password line reads while there is no password, taken off the page the first time it stands so: the
// word is the interface language's.
std::wstring g_noneLine;

bool NoteNoneLine() {
    bool noPassword = false;
    std::wstring line;
    OnGT([&] {
        const auto now = coop::host_access::Now();
        noPassword = now && now->password.empty();
        line = Dev::PasswordLine();
    });
    if (!noPassword || !g_noneLine.empty()) return true;
    if (line.empty() || IsMask(line)) {
        TU::Fail("the page's line does not say there is no password");
        return false;
    }
    g_noneLine = line;
    return true;
}

// The pause menu, its Players page and the window, opened as a player opens them.
bool OpenWindow() {
    OnGT([] { TU::Heal(); });
    if (!Shown("the Players page's watches", [] { return Dev::WatchesLive(); })) return false;
    bool sent = false;
    OnGT([&] { sent = Pause::SendEscape(); });
    if (!sent) {
        TU::Invalid("the Escape event was not found on the local player");
        return false;
    }
    if (!Shown("the pause menu",
               [] { return ui::pause_menu_state::IsPauseMenuOpen() && ue_wrap::ui_menu::PauseMenu(); }))
        return false;
    if (!Click("the Players button", [] { return Dev::PlayersButton(); })) return false;
    if (!Shown("the Players page", [] { return Dev::PageShownNow(); })) return false;
    if (!NoteNoneLine()) return false;
    Shot("page");
    bool asks = false;
    OnGT([&] {
        const auto now = coop::host_access::Now();
        asks = now && !now->password.empty();
    });
    if (g_language && asks) {
        if (!Click("the page's Show", [] { return Dev::PasswordShowButton(); })) return false;
        Shot("page-shown");
        if (!Click("the page's Hide", [] { return Dev::PasswordShowButton(); })) return false;
    }
    if (!Click("the Change button", [] { return Dev::PasswordChangeButton(); })) return false;
    if (!Shown("the password window", [] { return Window().takesClicks; })) return false;
    Shot("window");
    return true;
}

// The box emptied and `target` typed into it, by posted keys and characters.
bool TypeInBox(const std::string& target) {
    if (!Click("the password box", [] { return Window().box; })) return false;
    if (!Shown("the box's focus", [] { return Window().boxFocused; })) return false;
    bool posted = false;
    OnGT([&] { posted = In::Key(VK_END) && In::Erase(static_cast<int>(Window().text.size())); });
    if (!posted) {
        TU::Invalid("the keys that empty the box could not be posted");
        return false;
    }
    if (!Shown("the emptied box", [] { return BoxHolds(std::string()); })) return false;
    OnGT([&] { posted = In::Type(target.c_str()); });
    if (!posted) {
        TU::Invalid("the letters of the password could not be posted");
        return false;
    }
    if (!Shown("the typed text in the box", [&] { return BoxHolds(target); })) return false;
    Shot("window-typed");
    if (g_language && (!Click("the window's Show", [] { return Window().showButton; }) ||
                       !Shown("the shown text", [] { return !Window().masked; })))
        return false;
    Shot("window-shown");
    return true;
}

// What the page's password line reads once `target` stands: the mask, or the word for none.
bool LineFollows(const std::string& target) {
    std::wstring line;
    OnGT([&] { line = Dev::PasswordLine(); });
    const bool masked = IsMask(line);
    const bool saysNone = !g_noneLine.empty() && line == g_noneLine;
    UE_LOGI("access: the page's password line reads: a mask=%d, none=%d", masked ? 1 : 0, saysNone ? 1 : 0);
    if (target.empty() ? saysNone : masked) return true;
    TU::Fail(target.empty() ? "the page's line does not say there is no password"
                            : "the page's line does not show a mask");
    return false;
}

// The password changed to `target` through the window, the running game and the page's line read, the menu closed.
// `beats` is how many asked beats the master had answered as the Save was pressed.
bool Change(const std::string& target, uint64_t& beats) {
    if (!OpenWindow() || !TypeInBox(target)) return false;
    if (!Shown("the window to take a click", [] { return Window().takesClicks; })) return false;
    beats = sm::RequestedBeatsSent();
    if (!Click("Save", [] { return Window().saveButton; })) return false;
    if (!Shown("the window's close", [] { return Window().saveButton == nullptr; })) return false;
    bool live = false;
    OnGT([&] {
        const auto now = coop::host_access::Now();
        live = now && now->password == target;
    });
    UE_LOGI("access: Save pressed: the running game's password is what was typed=%d", live ? 1 : 0);
    if (!live) {
        TU::Fail("Save did not change the running game's password");
        return false;
    }
    if (!LineFollows(target)) return false;
    OnGT([] { Pause::Resume(); });
    if (!Shown("the closed menu", [] { return !ui::pause_menu_state::IsPauseMenuOpen(); })) return false;
    OnGT([] { In::Release(); });
    return true;
}

// ---- the list ---------------------------------------------------------------------------------------------

struct ListView {
    bool locked = false;
    bool namesHidden = false;
    int  players = 0;
};

// This host's row and its detail as a browser would get them now; false when either did not come.
bool ReadListOnce(ListView& out) {
    uint64_t before = 0;
    OnGT([&] {
        before = sm::RowsDataGeneration();
        sm::Refresh();
    });
    if (!TU::Poll("the server list", 20, [&] { return sm::RowsDataGeneration() > before; })) return false;
    std::string id, url;
    bool found = false;
    OnGT([&] {
        id = sm::OwnLobbyId();
        url = coop::net::master_slots::Selected().url;
        std::vector<coop::net::lobby::LobbyRow> rows;
        sm::CopyRows(rows);
        for (const auto& row : rows)
            if (!id.empty() && row.lobbyId == id) {
                found = true;
                out.locked = row.locked;
            }
    });
    if (!found) return false;
    LD::ClearDetails();  // a held detail would answer for 30 s
    LD::RequestDetail(url, id);
    LD::Detail detail;
    TU::Poll("the row's players", 20, [&] {
        detail = LD::CopyDetail(url, id);
        return detail.state != LD::State::None && detail.state != LD::State::Loading;
    });
    if (detail.state != LD::State::Ready) return false;
    out.namesHidden = detail.namesHidden;
    out.players = static_cast<int>(detail.players.size());
    return true;
}

template <class Enough>
bool AwaitList(ListView& out, Enough enough) {
    const ULONGLONG until = ::GetTickCount64() + kRowBoundS * 1000ull;
    for (;;) {
        if (ReadListOnce(out) && enough(out)) break;
        if (::GetTickCount64() >= until) {
            TU::Invalid("the host's row and its players never came from the master");
            return false;
        }
        ::Sleep(kListReadMs);
    }
    UE_LOGI("access: the list reads: locked=%d, names hidden=%d, players=%d", out.locked ? 1 : 0,
            out.namesHidden ? 1 : 0, out.players);
    return true;
}

// The list after a Save: read once the master has answered the beat the Save asked for and its copy of the list has aged
// out. A beat that went by the clock does not count: it may have been written before the Save.
bool ListSince(uint64_t beats, ListView& out) {
    if (!TU::Poll("the master's answer to the beat the Save asked for", kBeatBoundS,
                  [&] { return sm::RequestedBeatsSent() > beats; })) {
        TU::Invalid("the master never answered the beat the Save asked for");
        return false;
    }
    ::Sleep(kListReadMs);
    return AwaitList(out, [](const ListView&) { return true; });
}

// ---- the guest --------------------------------------------------------------------------------------------

// The guest ran `command` and answered ok, `text` its answer; false when the verdict is said.
bool Told(const char* command, int seconds, std::string& text) {
    return TU::Ask(command, seconds, text) == TU::Answer::Ok;
}

std::string Id(EndReason reason) { return coop::net::Describe(reason).id; }

// A dial that has to be admitted, and the guest in the world after it.
bool LetIn(const char* command, const char* refusedAs) {
    std::string out;
    if (!Told(command, kJoinBoundS, out)) return false;
    UE_LOGI("access: the guest's join: %hs", out.c_str());
    if (out != kIn) {
        TU::Fail("%s as %s", refusedAs, out.c_str());
        return false;
    }
    return Told(kCmdWorld, kWorldBoundS, out);
}

// The guest who was in when the password changed: still seated, and a pose of theirs has come since.
bool GuestStays() {
    uint64_t since = 0;
    const auto pose = [] {
        coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(kGuestSlot);
        return rp && rp->valid() ? rp->LastPoseMs() : uint64_t{0};
    };
    OnGT([&] { since = pose(); });
    bool gone = false;
    const bool came = TU::Poll("a pose of the guest after the Save", kUiBoundS, [&] {
        gone = !harness::session_runtime::Session().IsSlotConnected(kGuestSlot);
        return gone || pose() > since;
    });
    UE_LOGI("access: the guest after the Save: seated=%d, a newer pose=%d", gone ? 0 : 1, came && !gone ? 1 : 0);
    if (gone) TU::Fail("the change dropped the player who was in");
    else if (!came) TU::Invalid("no pose came from the guest after the Save");
    return came && !gone;
}

// ---- the steps --------------------------------------------------------------------------------------------

bool Open() {
    TU::StepIs("open");
    bool noPassword = false;
    if (!TU::Poll("this host's running game", kWorldBoundS, [&] {
            const auto now = coop::host_access::Now();
            noPassword = now && now->password.empty();
            return coop::players::Registry::Get().Local() && now;
        })) {
        TU::Invalid("this machine never hosted a running game");
        return false;
    }
    if (!noPassword) {
        TU::Invalid("the host started with a password");
        return false;
    }
    std::string out;
    if (!Told(kCmdWorld, kWorldBoundS, out)) return false;
    ListView list;
    const auto settled = [](const ListView& v) { return v.locked || (!v.namesHidden && v.players > 0); };
    if (!AwaitList(list, settled)) return false;
    if (list.locked) {
        TU::Fail("the list locks a game with no password");
        return false;
    }
    TU::StepPassed();
    return true;
}

bool Lock() {
    TU::StepIs("lock");
    if (!PicturesIn("en")) return false;
    uint64_t beats = 0;
    ListView list;
    const std::string first = g_language ? std::string(64, 'W') : std::string(kFirst);
    if (!Change(first, beats) || !GuestStays() || !ListSince(beats, list)) return false;
    if (!list.locked) {
        TU::Fail("the list shows no lock");
        return false;
    }
    if (!list.namesHidden || list.players != 0) {
        TU::Fail("the list shows the players of a locked game");
        return false;
    }
    TU::StepPassed();
    return true;
}

bool Wrong() {
    TU::StepIs("wrong");
    std::string out;
    if (!Told(kCmdLeave, kLeaveBoundS, out) || !Told(kCmdJoinSecond, kJoinBoundS, out)) return false;
    UE_LOGI("access: the guest's join: %hs", out.c_str());
    if (out == kIn) {
        TU::Fail("a wrong password got in");
        return false;
    }
    if (out != Id(EndReason::WrongPassword)) {
        TU::Fail("the wrong password was refused as %s", out.c_str());
        return false;
    }
    // Also shows that the reading the step `during` takes of the history can see a guess.
    const int guesses = PA::DrillGuessRows();
    UE_LOGI("access: the host's guess history holds %d source(s)", guesses);
    if (guesses != 1) {
        TU::Invalid("the guess history reads %d sources after one wrong password", guesses);
        return false;
    }
    TU::StepPassed();
    return true;
}

bool Right() {
    TU::StepIs("right");
    if (!PicturesIn("ru")) return false;
    uint64_t beats = 0;
    if (!Change(kSecond, beats) || !LetIn(kCmdJoinSecond, "the new password was refused")) return false;
    TU::StepPassed();
    return true;
}

bool During() {
    TU::StepIs("during");
    if (!PicturesIn("en")) return false;  // the page's word for none was read in it
    g_language = nullptr;
    std::string out;
    if (!Told(kCmdLeave, kLeaveBoundS, out) || !Told(kCmdHoldSecond, kJoinBoundS, out)) return false;
    if (out != "held") {
        TU::Invalid("the join ended before the change: %s", out.c_str());
        return false;
    }
    uint64_t beats = 0;
    if (!Change(kFirst, beats) || !Told(kCmdRelease, kJoinBoundS, out)) return false;
    const int guesses = PA::DrillGuessRows();
    UE_LOGI("access: the join caught by the change: %hs; the host's guess history holds %d source(s)", out.c_str(),
            guesses);
    if (out == kIn) TU::Fail("a join under way was let in on the earlier password");
    else if (out == Id(EndReason::WrongPassword)) TU::Fail("a join under way was told its password is wrong");
    else if (out == Id(EndReason::IdentityProofTimedOut))
        TU::Invalid("the proof was held up to the host's deadline, so the change was not judged");
    else if (out != Id(EndReason::PasswordRequired)) TU::Fail("a join under way was ended as %s", out.c_str());
    else if (guesses != 0) TU::Fail("the host counted a guess against a join under way");
    if (TU::Over()) return false;
    TU::StepPassed();
    return true;
}

bool Unlock() {
    TU::StepIs("unlock");
    uint64_t beats = 0;
    ListView list;
    if (!Change(std::string(), beats) || !ListSince(beats, list)) return false;
    if (list.locked) {
        TU::Fail("the list still shows the lock");
        return false;
    }
    if (list.namesHidden || list.players == 0) {
        TU::Fail("the list still hides the players of an open game");
        return false;
    }
    if (!LetIn(kCmdJoinNone, "a player with no password was refused")) return false;
    TU::StepPassed();
    return true;
}

}  // namespace

void RunHost() {
    if (!PS::Begin(TU::Tag())) return;
    if (Open() && Lock() && Wrong() && Right() && During() && Unlock()) TU::PassAll();
    OnGT([] { In::Release(); });
}

}  // namespace detail

DWORD WINAPI Thread(LPVOID) {
    if (!coop::config::ResolveFlag(coop::config_registry::rows::access_drill)) return 0;
    drill_turns::Open("access", "access");
    if (harness::autotest::IsClientRole())
        detail::RunGuest();
    else
        detail::RunHost();
    return 0;
}

}  // namespace coop::dev::access_drill
