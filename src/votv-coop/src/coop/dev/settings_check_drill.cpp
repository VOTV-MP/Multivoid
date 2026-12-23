// coop/dev/settings_check_drill.cpp -- see coop/dev/settings_check_drill.h.

#include "coop/dev/settings_check_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/config/config_review.h"
#include "coop/dev/drill_cursor.h"
#include "coop/dev/game_window.h"
#include "coop/dev/menu_proceed.h"
#include "coop/dev/posted_click.h"
#include "coop/session/rig_verdict.h"
#include "coop/session/shutdown.h"
#include "l10n/l10n.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/paths.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/engine/world_identity.h"
#include "ui/native_dialog.h"
#include "ui/native_keys.h"
#include "ui/native_pointer.h"
#include "ui/native_surface.h"
#include "ui/settings_check_dialog.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace coop::dev::settings_check_drill {
namespace {

namespace CF = coop::config;
namespace CR = coop::config_review;
namespace GT = ue_wrap::game_thread;
namespace GW = coop::dev::game_window;
namespace ND = ui::native_dialog;
namespace PC = coop::dev::posted_click;
namespace REG = coop::config_registry;
namespace RV = coop::rig_verdict;
namespace SC = ui::settings_check_dialog;
namespace WI = ue_wrap::world_identity;

constexpr const char* kTag = "settings-check";
// The dialog's own tag, and the drill's sample that stands in front of it.
constexpr const char* kDialog = "settings_check";
constexpr const char* kSample = "drill_settings_sample";
constexpr const char* kSampleText = "A sample dialog the settings check waits behind.";
constexpr const char* kTidyNow = "multivoid.ini is tidy now.";   // the dialog's own msgid
// Every wait ends INVALID at its bound, naming what it waited for; a verdict is never decided by a bound.
constexpr uint64_t kBoundMs = 120000;
// How long a dialog stands for the runner's picture, taken on the SHOT line. It decides no verdict.
constexpr unsigned long kShotHoldMs = 2500;

// The files the drill has reviewed. The unknown key's value is one no other text holds.
constexpr const char* kHidden = "zzvalue_never_shown";
constexpr const char* kRetiredKey = "browser_native";
constexpr const char* kNote = "; drill: a note above the first line";
constexpr const char* kRetiredOnly =
    "browser_native=1\n"
    "ui.scale=1.5\n"
    "ui.font.menu=roboto\n";
constexpr const char* kBroken =
    "; drill: a note above the first line\n"
    "net.nick=drill_first\n"
    "net.nick=drill_second\n"
    "nameplate=1\n"
    "static_2nd_player=banana\n"
    "settings_drill_typo=zzvalue_never_shown\n"
    "browser_native=1\n";
constexpr const char* kChanged =
    "net.nick=drill_first\n"
    "net.nick=drill_third\n";
// A password written twice, and the same with another second one.
constexpr const char* kSecret =
    "net.lobby_password=drill_secret_a\n"
    "net.lobby_password=drill_secret_b\n";
constexpr const char* kSecretChanged =
    "net.lobby_password=drill_secret_a\n"
    "net.lobby_password=drill_secret_c\n";
// What the sweep must find in kBroken, and in nothing else: any other finding is the install's own, and the drill
// could not tell the dialog's answer to its file from its answer to that.
const char* const kBrokenFindings = "duplicate:net.nick invalid:static_2nd_player unknown:browser_native unknown:settings_drill_typo";
const char* const kRetiredFindings = "unknown:browser_native unknown:ui.font.menu unknown:ui.scale";

// The verdict, held until the drill has given back what it changed: the rig ends the game on the line.
RV::Outcome g_outcome = RV::Outcome::Pass;
std::string g_reason;

// Sets the verdict; false so a step can `return End(...)`.
bool End(RV::Outcome outcome, const char* fmt, ...) {
    char buf[320];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    g_outcome = outcome;
    g_reason = buf;
    return false;
}

// Runs `f` on the game thread and returns what it answered.
bool Q(const std::function<bool()>& f) {
    return GT::RunAndWait([&](std::atomic<int>& answer) { answer.store(f() ? 1 : 2); }) == 1;
}

// Two round trips: whatever the game thread was posted before this call has run when it returns.
void Drain() {
    Q([] { return true; });
    Q([] { return true; });
}

bool WaitUntil(const char* what, const std::function<bool()>& cond) {
    const uint64_t start = ::GetTickCount64();
    while (!Q(cond)) {
        if (coop::shutdown::IsShuttingDown()) return End(RV::Outcome::Invalid, "the game is shutting down, waiting for %s", what);
        if (::GetTickCount64() - start > kBoundMs) return End(RV::Outcome::Invalid, "timed out waiting for %s", what);
        ::Sleep(50);
    }
    return true;
}

std::wstring DrillPath() { return ue_wrap::paths::ModDataDir() + L"\\multivoid_settings_check_drill.ini"; }

bool ReadBytes(const std::wstring& path, std::string& out) {
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"rb") != 0 || !f) return false;
    out.clear();
    char buf[4096];
    for (size_t got = std::fread(buf, 1, sizeof buf, f); got != 0; got = std::fread(buf, 1, sizeof buf, f))
        out.append(buf, got);
    const bool ok = std::ferror(f) == 0;
    std::fclose(f);
    return ok;
}

// The drill's file written and swept; `text` is what the dialog's next check has to answer.
bool Write(const char* text, const char* expected) {
    FILE* f = nullptr;
    if (_wfopen_s(&f, DrillPath().c_str(), L"wb") != 0 || !f)
        return End(RV::Outcome::Invalid, "the drill's file could not be written");
    const bool wrote = std::fputs(text, f) >= 0;
    if (std::fclose(f) != 0 || !wrote) return End(RV::Outcome::Invalid, "the drill's file could not be written");
    std::vector<std::string> found;
    Q([&] {
        CR::RunBootSweep();
        std::vector<CR::Row> rows;
        CR::GetSnapshot(rows);
        for (const CR::Row& r : rows) {
            const char* kind = r.type == CR::Row::Type::DuplicateDormant ? "duplicate"
                               : r.type == CR::Row::Type::Rejected       ? "invalid"
                               : r.type == CR::Row::Type::Unknown        ? "unknown"
                               : r.type == CR::Row::Type::IniUnreadable  ? "unreadable"
                                                                         : "identity";
            found.push_back(std::string(kind) + ':' + r.key);
        }
        return true;
    });
    std::sort(found.begin(), found.end());
    std::string all;
    for (const std::string& one : found) all += (all.empty() ? "" : " ") + one;
    if (all != expected)
        return End(RV::Outcome::Invalid, "the sweep of the drill's file found '%s', expected '%s'", all.c_str(), expected);
    return true;
}

// The dialog checks again, on the main menu's own tick.
bool Recheck() {
    const uint32_t before = SC::DevChecks();
    Q([] { SC::DevRecheck(); return true; });
    return WaitUntil("the main menu's tick to check again", [&] { return SC::DevChecks() != before; });
}

bool Open() { return Q([] { return ND::IsOpen(kDialog); }); }

std::vector<std::string> Body() {
    std::vector<std::string> out;
    Q([&] { out = ND::BodyTexts(); return true; });
    return out;
}

bool Holds(const std::vector<std::string>& body, const char* text) {
    return std::any_of(body.begin(), body.end(), [&](const std::string& s) { return s.find(text) != std::string::npos; });
}

bool WaitShown() {
    return WaitUntil("the dialog to show", [] { return ND::IsShown(); });
}

// A posted click on the dialog's button of `role`, the way a hand presses it. True once the click has been handled to its
// end; the caller judges its effect.
bool Click(ND::Role role) {
    if (!WaitUntil("the dialog to take clicks", [] { return ND::TakesClicks(); })) return false;
    enum class S { Aim, Down, Land, Handled };
    PC::Aim aim;
    S state = S::Aim;
    bool done = false;
    const char* failed = nullptr;
    Q([] { ui::native_pointer::Hold(); return true; });
    const uint64_t start = ::GetTickCount64();
    while (!done && !failed) {
        if (::GetTickCount64() - start > kBoundMs) {
            failed = "timed out waiting for the click on the dialog's button";
            break;
        }
        Q([&] {
            if (state == S::Handled) {
                if (!PC::ClickHandled(aim)) return true;
                failed = PC::LostClick(false);
                done = failed == nullptr;
                return true;
            }
            void* const btn = ND::ButtonWidget(role);
            if (!btn) { failed = "the dialog has no such button to press"; return true; }
            switch (state) {
            case S::Aim:
                switch (PC::AimAtWidget(aim, btn)) {
                case PC::Aimed::Wait:     break;
                case PC::Aimed::NoWindow: failed = "the game window was not found to post to"; break;
                case PC::Aimed::Covered:  failed = PC::kCoveredText; break;
                case PC::Aimed::On:       state = S::Down; break;
                }
                break;
            case S::Down:
                switch (PC::PostDown(aim, btn)) {
                case PC::Pressed::Sent:     state = S::Land; break;
                case PC::Pressed::Moved:    state = S::Aim; break;
                case PC::Pressed::NoWindow: failed = "the game window was not found to post to"; break;
                }
                break;
            case S::Land:
                switch (PC::AwaitPress(aim, btn, "the dialog's button")) {
                case PC::Landing::Wait:   break;
                case PC::Landing::Landed:
                    if (PC::PostUp(aim)) state = S::Handled;
                    else failed = "the game window was not found to post to";
                    break;
                case PC::Landing::Lost:   state = S::Aim; break;
                case PC::Landing::GaveUp: failed = PC::kNeverPressedText; break;
                }
                break;
            case S::Handled: break;
            }
            return true;
        });
        ::Sleep(30);
    }
    Q([] { ui::native_pointer::Release(); return true; });
    if (failed) return End(RV::Outcome::Invalid, "%s", failed);
    Drain();
    return true;
}

// One line per step passed, so a run that stops says how far it came.
void Held(const char* what) { UE_LOGI("settings_check_drill: %s", what); }

// Back on the settings check, which must close it.
bool Answer(const char* leg) {
    if (!WaitShown() || !Click(ND::Role::Back)) return false;
    if (Open()) return End(RV::Outcome::Fail, "%s Back was clicked and the dialog stayed open", leg);
    return true;
}

// A posted key the window has seen and the game thread has acted on; the caller judges its effect.
bool Key(unsigned vk) {
    if (!WaitUntil("the dialog to take keys", [] { return ND::TakesClicks(); })) return false;
    const uint32_t before = ui::native_keys::ModalKeysSeen();
    if (!Q([vk] { return GW::PostKeyPress(vk); }))
        return End(RV::Outcome::Invalid, "the game window was not found to post a key to");
    if (!WaitUntil("the posted key to reach the window", [before] { return ui::native_keys::ModalKeysSeen() != before; }))
        return false;
    Drain();
    return true;
}

// Where a line stands in the tidied file.
enum class Where { Live, Comment, Lost };

Where Find(const std::string& file, const std::string& line) {
    Where where = Where::Lost;
    size_t at = 0;
    while (at < file.size()) {
        size_t end = file.find('\n', at);
        if (end == std::string::npos) end = file.size();
        std::string one = file.substr(at, end - at);
        at = end + 1;
        if (!one.empty() && one.back() == '\r') one.pop_back();
        if (one == line) {
            if (one.front() != ';') return Where::Live;
            where = Where::Comment;
        } else if (!one.empty() && one.front() == ';' && one.size() > line.size() &&
                   one.compare(one.size() - line.size(), line.size(), line) == 0) {
            where = Where::Comment;
        }
    }
    return where;
}

// The tidied file: the first of the two names and the valid line stay in use, every other line is a comment, none is lost.
bool JudgeTidied() {
    std::string file;
    if (!ReadBytes(DrillPath(), file)) return End(RV::Outcome::Invalid, "the drill's file could not be read back");
    struct Expect {
        const char* line;
        Where where;
    };
    const Expect expects[] = {
        {"net.nick=drill_second", Where::Comment},
        {"net.nick=drill_first", Where::Live},
        {"nameplate=1", Where::Live},
        {"static_2nd_player=banana", Where::Comment},
        {"settings_drill_typo=zzvalue_never_shown", Where::Comment},
        {"browser_native=1", Where::Comment},
        {kNote, Where::Comment},
    };
    for (const Expect& e : expects) {
        const Where where = Find(file, e.line);
        if (where == e.where) continue;
        return End(RV::Outcome::Fail, "(c) after Tidy up the line '%s' is %s", e.line,
                   where == Where::Lost ? "lost" : where == Where::Live ? "still in use" : "a comment, and should be in use");
    }
    return true;
}

void OpenSample() {
    ND::Spec spec;
    spec.tag = kSample;
    spec.title = "Settings check drill";
    spec.body.push_back({kSampleText, ND::Tone::Body});
    ND::Button back;
    back.label = "Close";
    back.role = ND::Role::Back;
    spec.buttons.push_back(std::move(back));
    ND::Open(std::move(spec));
}

bool Steps() {
    std::string ini, now;
    const std::wstring live = ue_wrap::paths::ModDataDir() + L"\\multivoid.ini";
    if (!ReadBytes(live, ini)) return End(RV::Outcome::Invalid, "multivoid.ini could not be read");

    // a: retired keys alone.
    if (!Write(kRetiredOnly, kRetiredFindings) || !Recheck()) return false;
    if (Open()) return End(RV::Outcome::Fail, "(a) retired keys alone opened the dialog");
    Held("(a) retired keys alone opened nothing");

    // b: each kind of finding the player can act on, and a retired key among them.
    if (!Write(kBroken, kBrokenFindings) || !Recheck()) return false;
    if (!Open()) return End(RV::Outcome::Fail, "(b) a file with three findings opened no dialog");
    if (!WaitShown()) return false;
    std::vector<std::string> body = Body();
    for (const char* named : {"net.nick", "drill_first", "drill_second", "static_2nd_player", "banana", "settings_drill_typo"})
        if (!Holds(body, named)) return End(RV::Outcome::Fail, "(b) the dialog does not name '%s'", named);
    for (const char* hidden : {kHidden, kRetiredKey})
        if (Holds(body, hidden)) return End(RV::Outcome::Fail, "(b) the dialog shows '%s'", hidden);
    Held("(b) the dialog names the three findings and shows neither hidden text");
    UE_LOGI("rig: SHOT settings-check-findings");
    ::Sleep(kShotHoldMs);

    // c: Tidy up.
    if (!Click(ND::Role::Confirm) || !JudgeTidied()) return false;
    if (!Open()) return End(RV::Outcome::Fail, "(c) the dialog did not open again after Tidy up");
    if (!WaitShown()) return false;
    body = Body();
    if (body.size() != 1 || body[0] != l10n::T(kTidyNow))
        return End(RV::Outcome::Fail, "(c) after Tidy up the dialog holds %zu line(s), expected the one saying the file is tidy",
                   body.size());
    Held("(c) Tidy up left the first line in use, commented the rest and lost none");
    UE_LOGI("rig: SHOT settings-check-tidy");
    ::Sleep(kShotHoldMs);

    // d: Back.
    if (!Answer("(d)")) return false;
    if (!ReadBytes(live, now)) return End(RV::Outcome::Invalid, "multivoid.ini could not be read after the answer");
    if (now != ini) return End(RV::Outcome::Fail, "(d) multivoid.ini is not as it was before the drill's steps");
    Held("(d) Back closed it and multivoid.ini is as it was");

    // e: the findings answered once do not open it again.
    if (!Write(kBroken, kBrokenFindings) || !Recheck()) return false;
    if (!Open()) return End(RV::Outcome::Fail, "(e) new findings opened no dialog");
    if (!Answer("(e)")) return false;
    if (Q([] { return CF::ResolveString(REG::rows::settings_told).empty(); }))
        return End(RV::Outcome::Fail, "(e) Back did not keep the findings answered");
    if (!ReadBytes(live, now)) return End(RV::Outcome::Invalid, "multivoid.ini could not be read after the answer");
    if (now.find("\nsettings_told=") == std::string::npos)
        return End(RV::Outcome::Fail, "(e) the answer was not written to multivoid.ini, so the next start would ask again");
    if (!Recheck()) return false;
    if (Open()) return End(RV::Outcome::Fail, "(e) the findings just answered opened the dialog again");
    Held("(e) the answered findings stayed closed");

    // f: one finding changed.
    if (!Write(kChanged, "duplicate:net.nick") || !Recheck()) return false;
    if (!Open()) return End(RV::Outcome::Fail, "(f) changed findings opened no dialog");
    Held("(f) changed findings opened it");

    // The keys on it: Enter must not rewrite a file, Escape answers as Back does.
    if (!WaitShown()) return false;
    const std::vector<std::string> before = Body();
    if (!Key(VK_RETURN)) return false;
    if (!ReadBytes(DrillPath(), now)) return End(RV::Outcome::Invalid, "the drill's file could not be read after Enter");
    if (!Open() || Body() != before || now != kChanged)
        return End(RV::Outcome::Fail, "(f) Enter closed the dialog, changed it or rewrote the file");
    if (!Key(VK_ESCAPE)) return false;
    if (Open()) return End(RV::Outcome::Fail, "(f) Escape left the dialog open");
    if (!Recheck()) return false;
    if (Open()) return End(RV::Outcome::Fail, "(f) the findings answered with Escape opened the dialog again");
    Held("(f) Enter did nothing and Escape answered it");

    // g: behind another dialog.
    Q([] { OpenSample(); return true; });
    if (!WaitShown()) return false;
    if (!Write(kBroken, kBrokenFindings) || !Recheck()) return false;
    if (!Open()) return End(RV::Outcome::Fail, "(g) the findings opened no dialog while another was up");
    body = Body();
    if (body.size() != 1 || body[0] != kSampleText)
        return End(RV::Outcome::Fail, "(g) the settings check took the place of the dialog that was up");
    if (!Click(ND::Role::Back)) return false;
    if (Q([] { return ND::IsOpen(kSample); })) return End(RV::Outcome::Invalid, "(g) the sample dialog did not close");
    if (!WaitShown()) return false;
    if (!Holds(Body(), "net.nick")) return End(RV::Outcome::Fail, "(g) the settings check did not show after the other dialog");
    if (!Answer("(g)")) return false;
    Held("(g) it waited behind another dialog");

    // h: a password.
    if (!Write(kSecret, "duplicate:net.lobby_password") || !Recheck()) return false;
    if (!Open()) return End(RV::Outcome::Fail, "(h) a password written twice opened no dialog");
    if (!WaitShown()) return false;
    if (Holds(Body(), "drill_secret")) return End(RV::Outcome::Fail, "(h) the dialog shows the password");
    if (!Answer("(h)")) return false;
    if (!Write(kSecretChanged, "duplicate:net.lobby_password") || !Recheck()) return false;
    if (Open()) return End(RV::Outcome::Fail, "(h) the answer kept in multivoid.ini follows the password");
    Held("(h) neither the dialog nor the kept answer holds the password");
    return true;
}

}  // namespace

DWORD WINAPI Thread(LPVOID) {
    const std::string arm = CF::ResolveEnum(REG::rows::settings_check_drill);
    if (arm == "off") return 0;
    const bool red = arm == "red";
    UE_LOGI("settings_check_drill: arm %s", arm.c_str());
    // The game's main menu, as the native dialog drill waits for it, and the dialog's own check of this run behind it.
    if (!WaitUntil("the main menu world, ready", [] {
            void* const menu = ue_wrap::ui_menu::GamemodeMenu();
            return WI::CurrentWorldKind() == WI::WorldKind::Other && ui::native_surface::ViewportReady() && menu &&
                   !ue_wrap::ui_menu::IsPauseInstance(menu) &&
                   (!coop::dev::menu_proceed::Armed() || coop::dev::menu_proceed::Ready());
        }) ||
        !WaitUntil("the dialog's check of this run", [] { return SC::DevChecks() != 0; })) {
        RV::Say(kTag, g_outcome, "%s", g_reason.c_str());
        return 0;
    }
    bool cursor = false;
    Q([&] { coop::dev::drill_cursor::EnsureInstalled(); cursor = coop::dev::drill_cursor::Installed(); return true; });
    if (!cursor) {
        RV::Say(kTag, RV::Outcome::Invalid, "the drill cursor is not installed: run with drill_cursor=1");
        return 0;
    }
    // What this install's own ini opened goes, unanswered; the answered findings are set aside and given back at the end.
    std::string told;
    bool other = false;
    Q([&] {
        ND::Close(kDialog);
        other = ND::IsOpen();
        if (other) return true;
        told = CF::ResolveString(REG::rows::settings_told);
        if (!told.empty()) CF::ResetValue(REG::rows::settings_told);
        CR::DevUseFile(DrillPath(), red);
        return true;
    });
    if (other) {
        RV::Say(kTag, RV::Outcome::Invalid, "another dialog is up at the start");
        return 0;
    }
    const bool passed = Steps();
    Q([&] {
        ND::Close(kSample);
        ND::Close(kDialog);
        CR::DevUseFile(std::wstring(), false);
        CR::RunBootSweep();
        if (told.empty()) CF::ResetValue(REG::rows::settings_told);
        else CF::SetValue(REG::rows::settings_told, told.c_str());
        return true;
    });
    ::DeleteFileW(DrillPath().c_str());
    if (passed) RV::Say(kTag, RV::Outcome::Pass);
    else RV::Say(kTag, g_outcome, "%s", g_reason.c_str());
    return 0;
}

}  // namespace coop::dev::settings_check_drill
