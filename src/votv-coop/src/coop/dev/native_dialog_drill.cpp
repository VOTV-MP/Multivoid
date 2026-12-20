// coop/dev/native_dialog_drill.cpp -- see coop/dev/native_dialog_drill.h.

#include "coop/dev/native_dialog_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/content_policy/offer_prompt.h"
#include "coop/dev/drill_cursor.h"
#include "coop/dev/game_window.h"
#include "coop/dev/menu_proceed.h"
#include "coop/dev/posted_click.h"
#include "coop/net/end_reason.h"
#include "coop/player/players_registry.h"
#include "coop/session/join_progress.h"
#include "coop/session/rig_verdict.h"
#include "coop/session/shutdown.h"
#include "harness/screenshot.h"
#include "harness/world_boot.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine_save.h"
#include "ue_wrap/engine/input_mode.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_state.h"
#include "ue_wrap/engine/world_identity.h"
#include "ui/boot_warning_dialog.h"
#include "ui/native_dialog.h"
#include "ui/native_keys.h"
#include "ui/native_pointer.h"
#include "ui/native_surface.h"

#include <windows.h>

#include <atomic>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace coop::dev::native_dialog_drill {
namespace {

namespace RV = coop::rig_verdict;
namespace GT = ue_wrap::game_thread;
namespace WI = ue_wrap::world_identity;
namespace IM = ue_wrap::input_mode;
namespace JP = coop::join_progress;
namespace PC = coop::dev::posted_click;
namespace GW = coop::dev::game_window;
namespace ND = ui::native_dialog;
namespace SF = ui::native_surface;

constexpr const char* kTag = "native_dialog";
// Every wait of the drill ends INVALID at its bound, naming what it waited for; a verdict is never decided by a bound.
constexpr uint64_t kBoundMs = 120000;
constexpr uint64_t kLoadBoundMs = 300000;
constexpr const char* kSampleTag = "drill_sample";

enum class Arm { Off, Green, RedKeys, RedRelease, RedOfferEnter, RedHiddenHalf };

Arm WhichArm() {
    static const Arm a = [] {
        const std::string s = coop::config::ResolveEnum(::coop::config_registry::rows::native_dialog_drill);
        if (s == "green") return Arm::Green;
        if (s == "red_keys") return Arm::RedKeys;
        if (s == "red_release") return Arm::RedRelease;
        if (s == "red_offer_enter") return Arm::RedOfferEnter;
        if (s == "red_hidden_half") return Arm::RedHiddenHalf;
        return Arm::Off;
    }();
    return a;
}

// The sample dialog's handlers: written on the game thread, read through Q.
std::atomic<int> g_back{0};
std::atomic<int> g_confirm{0};
std::atomic<int> g_dropped{0};

// Runs `f` on the game thread and returns what it answered.
bool Q(const std::function<bool()>& f) {
    return GT::RunAndWait([&](std::atomic<int>& answer) { answer.store(f() ? 1 : 2); }) == 1;
}

// One verdict line, printf-style; false so a step can `return Say(...)`.
bool Say(RV::Outcome outcome, const char* fmt, ...) {
    char buf[320];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    RV::Say(kTag, outcome, "%s", buf);
    return false;
}

// The world generation the drill runs in, 0 while it is not watching (before the menu is ready, and across a change it causes
// itself: the save load and its own travel). Any other change of the world is not the drill's, and no widget it holds is
// the one it aimed at: the drill ends INVALID at once.
std::atomic<uint32_t> g_gen{0};
constexpr const char* kMovedText = "the world changed under the drill";

// Game thread.
bool MovedNow() {
    const uint32_t g = g_gen.load();
    return g != 0 && WI::Generation() != g;
}

bool WorldMoved() { return Q([] { return MovedNow(); }); }

bool WaitUntil(const char* what, const std::function<bool()>& cond, uint64_t boundMs = kBoundMs) {
    const uint64_t start = ::GetTickCount64();
    while (!Q(cond)) {
        if (WorldMoved()) return Say(RV::Outcome::Invalid, "%s, waiting for %s", kMovedText, what);
        if (coop::shutdown::IsShuttingDown()) return Say(RV::Outcome::Invalid, "the game is shutting down, waiting for %s", what);
        if (::GetTickCount64() - start > boundMs) return Say(RV::Outcome::Invalid, "timed out waiting for %s", what);
        ::Sleep(50);
    }
    return true;
}

// Two round trips: whatever the game thread was posted before this call has run when it returns.
void Drain() {
    Q([] { return true; });
    Q([] { return true; });
}

// --- the dialogs ---

void OpenEndReason() { JP::RefuseJoin(coop::net::EndReason::MasterUnreachable, ""); }

void OpenBootWarning() {
    ui::boot_warning_dialog::Arm({"Drill: a sample install problem line.", "Drill: a second line of the same warning."});
}

void OpenSample() {
    ND::Spec spec;
    spec.tag = kSampleTag;
    spec.title = "NATIVE DIALOG DRILL";
    spec.body.push_back({"A sample of the two-button dialog the game build check uses.", ND::Tone::Body});
    spec.body.push_back({"The drill answers it.", ND::Tone::Detail});
    ND::Button back;
    back.label = "Continue anyway";
    back.role = ND::Role::Back;
    back.onClick = [] { g_back.fetch_add(1); };
    ND::Button confirm;
    confirm.label = "Check for an update";
    confirm.role = ND::Role::Confirm;
    confirm.onClick = [] { g_confirm.fetch_add(1); };
    spec.buttons.push_back(std::move(back));
    spec.buttons.push_back(std::move(confirm));
    spec.onDropped = [](ND::Dropped why) {
        if (why == ND::Dropped::Taken) g_dropped.fetch_add(1);
    };
    ND::Open(std::move(spec));
}

enum class How { Click, Esc, Enter };

struct Answer {
    How how;
    ND::Role role;   // the button the answer lands on
};

struct Case {
    const char* name;
    void (*open)();
    std::vector<Answer> answers;
    const wchar_t* shot;
};

// A posted click on a widget of the dialog (the one `widgetOf` names each tick), the way a hand presses it. With `closes` it
// ends when the dialog is closed (true) and a click that was handled with the dialog still open is a FAIL; without, a handled
// click is the end (true) and the caller judges its effect. Else it says the verdict.
bool ClickOn(const std::function<void*()>& widgetOf, bool closes) {
    enum class S { Aim, Down, Land, Handled };
    PC::Aim aim;
    S state = S::Aim;
    int outcome = 0;   // 0 going, 1 closed, 2 invalid, 3 fail
    const char* text = "";
    Q([] { ui::native_pointer::Hold(); return true; });
    const uint64_t start = ::GetTickCount64();
    while (outcome == 0) {
        if (::GetTickCount64() - start > kBoundMs) {
            outcome = 2;
            text = "timed out waiting for the click on the dialog's button";
            break;
        }
        Q([&] {
            if (MovedNow()) { outcome = 2; text = kMovedText; return true; }
            if (!ND::IsOpen()) { outcome = 1; return true; }
            void* const btn = widgetOf();
            if (!btn) { outcome = 2; text = "the dialog has no such widget to press"; return true; }
            switch (state) {
            case S::Aim:
                switch (PC::AimAtWidget(aim, btn)) {
                case PC::Aimed::Wait:     break;
                case PC::Aimed::NoWindow: outcome = 2; text = "the game window was not found to post to"; break;
                case PC::Aimed::Covered:  outcome = 2; text = PC::kCoveredText; break;
                case PC::Aimed::On:       state = S::Down; break;
                }
                break;
            case S::Down:
                switch (PC::PostDown(aim, btn)) {
                case PC::Pressed::Sent:     state = S::Land; break;
                case PC::Pressed::Moved:    state = S::Aim; break;
                case PC::Pressed::NoWindow: outcome = 2; text = "the game window was not found to post to"; break;
                }
                break;
            case S::Land:
                switch (PC::AwaitPress(aim, btn, "the dialog's button")) {
                case PC::Landing::Wait:   break;
                case PC::Landing::Landed:
                    if (PC::PostUp(aim)) state = S::Handled;
                    else { outcome = 2; text = "the game window was not found to post to"; }
                    break;
                case PC::Landing::Lost:   state = S::Aim; break;
                case PC::Landing::GaveUp: outcome = 2; text = PC::kNeverPressedText; break;
                }
                break;
            case S::Handled:
                if (PC::ClickHandled(aim)) {
                    if (closes) { outcome = 3; text = "a click on the dialog's button was handled and the dialog stayed open"; }
                    else outcome = 1;
                }
                break;
            }
            return true;
        });
        ::Sleep(30);
    }
    Q([] { ui::native_pointer::Release(); return true; });
    if (outcome == 1) return true;
    return Say(outcome == 3 ? RV::Outcome::Fail : RV::Outcome::Invalid, "%s", text);
}

bool ClickAnswer(ND::Role role) {
    return ClickOn([role] { return ND::ButtonWidget(role); }, true);
}

// A key posted to the game window, as the OS delivers it. The window procedure's count of the keys it has seen says the key
// was handled; one round trip after it, the hand-over the sink posted has run, so the dialog is closed or never will be.
// False, the verdict said, when the key could not be posted or was never seen.
bool PostKey(How how) {
    const unsigned vk = how == How::Esc ? VK_ESCAPE : VK_RETURN;
    const uint32_t before = ui::native_keys::ModalKeysSeen();
    bool posted = false;
    Q([&] { posted = GW::PostKeyPress(vk); return true; });
    if (!posted) return Say(RV::Outcome::Invalid, "the game window was not found to post the key to");
    if (!WaitUntil("the window to see the posted key", [&] { return ui::native_keys::ModalKeysSeen() != before; })) return false;
    Drain();
    return true;
}

bool KeyAnswer(How how) {
    if (!PostKey(how)) return false;
    if (Q([] { return !ND::IsOpen(); })) return true;
    return Say(RV::Outcome::Fail, "%s answered nothing: the dialog stayed open after the window saw the key",
               how == How::Esc ? "Escape" : "Enter");
}

bool RunCase(const Case& c, int base) {
    bool first = true;
    for (const Answer& a : c.answers) {
        const char* how = a.how == How::Click ? "click" : a.how == How::Esc ? "Escape" : "Enter";
        Q([&] { c.open(); return true; });
        if (!WaitUntil("the dialog to show", [] { return ND::IsShown(); })) return false;
        int held = 0;
        if (WorldMoved()) return Say(RV::Outcome::Invalid, "%s", kMovedText);
        Q([&] { held = SF::HeldCount(); return true; });
        if (held != base + 1)
            return Say(RV::Outcome::Fail, "%s: %d surfaces held while the dialog shows, expected %d", c.name, held, base + 1);
        if (first) {
            // One frame for the layout to settle before the picture; the shot is evidence, no verdict rests on it.
            ::Sleep(800);
            harness::screenshot::CaptureNamed(c.shot);
            first = false;
        }
        const int back0 = g_back.load(), confirm0 = g_confirm.load();
        if (a.how == How::Click ? !ClickAnswer(a.role) : !KeyAnswer(a.how)) return false;
        if (WorldMoved()) return Say(RV::Outcome::Invalid, "%s", kMovedText);
        Q([&] { held = SF::HeldCount(); return true; });
        if (held != base)
            return Say(RV::Outcome::Fail, "%s: %d surfaces still held after the %s answered the dialog, expected %d", c.name, held, how, base);
        if (c.open == &OpenEndReason && Q([] { return JP::NoticePending(); }))
            return Say(RV::Outcome::Fail, "%s: the %s closed the dialog and the notice stands (the handler did not run)", c.name, how);
        if (c.open == &OpenSample) {
            const bool backRan = a.role == ND::Role::Back;
            const int wantBack = back0 + (backRan ? 1 : 0), wantConfirm = confirm0 + (backRan ? 0 : 1);
            if (g_back.load() != wantBack || g_confirm.load() != wantConfirm)
                return Say(RV::Outcome::Fail, "%s: after the %s the Back handler ran %d times and the Confirm handler %d, expected %d and %d",
                           c.name, how, g_back.load(), g_confirm.load(), wantBack, wantConfirm);
        }
        UE_LOGI("native_dialog_drill: %s answered by %s -- closed, surfaces held %d", c.name, how, held);
    }
    return true;
}

// --- the content offer ---

namespace OP = coop::content_policy::offer_prompt;
namespace SM = coop::content_policy::server_memory;

// What PostAnswer was last called with, and how many times: written on the game thread by the observer, read through Q.
std::atomic<int> g_offerPosts{0};
std::atomic<int> g_offerPictures{-1};
std::atomic<bool> g_offerRemember{false};

void OnOfferAnswer(const OP::Snapshot&, const SM::Answer (&choices)[coop::content_policy::kKindCount], bool remember) {
    g_offerPictures.store(static_cast<int>(choices[static_cast<size_t>(coop::content_policy::Kind::Pictures)]));
    g_offerRemember.store(remember);
    g_offerPosts.fetch_add(1);
}

// The offer, armed with a token that is not the live one: offer::SubmitAnswer discards a click of a window that was replaced, so
// nothing the drill answers is applied or remembered. Each arming has a token of its own, so the dialog starts from its defaults
// (the Pictures check ticked, Remember off) as a new window does.
void OpenOffer() {
    static uint64_t token = 0xD0C0FFEE00ull;   // game thread; far above any live arming counter
    coop::content_policy::offer::Entry entry;
    entry.kind = coop::content_policy::Kind::Pictures;
    entry.tally.count = 12;
    entry.tally.bytes = 3400000;
    OP::Arm(++token, "drl:0123456789abcdef", "Drill server", &entry, 1);
}

// The offer's answers, at the menu and over the world (`shot` names the picture, null for none): Enter answers nothing (a
// download is consent), a click on the Pictures check unticks it, a click on Download posts Pictures=No with Remember off and
// closes it, and Escape on a second arming posts Not now. Every answer is read where PostAnswer was called.
bool OfferLeg(int base, const wchar_t* shot) {
    const int no = static_cast<int>(SM::Answer::No);
    g_offerPosts.store(0);
    for (int round = 0; round < 2; ++round) {
        Q([] { OpenOffer(); return true; });
        if (!WaitUntil("the content offer to show", [] { return ND::IsShown(); })) return false;
        if (WorldMoved()) return Say(RV::Outcome::Invalid, "%s", kMovedText);
        int held = 0;
        Q([&] { held = SF::HeldCount(); return true; });
        if (held != base + 1)
            return Say(RV::Outcome::Fail, "content_offer: %d surfaces held while the offer shows, expected %d", held, base + 1);
        if (round == 0) {
            if (shot) {
                ::Sleep(800);   // one frame for the layout to settle; the shot is evidence, no verdict rests on it
                harness::screenshot::CaptureNamed(shot);
            }
            if (!PostKey(How::Enter)) return false;
            if (Q([] { return !ND::IsOpen() || g_offerPosts.load() != 0; }))
                return Say(RV::Outcome::Fail, "content_offer: Enter answered the offer (a download is consent, a stray key must give none)");
            if (!ClickOn([] { return ND::CheckWidget(0); }, false)) return false;
            if (WorldMoved()) return Say(RV::Outcome::Invalid, "%s", kMovedText);
            if (Q([] { return !ND::IsOpen() || g_offerPosts.load() != 0; }))
                return Say(RV::Outcome::Fail, "content_offer: a click on the Pictures check answered the offer");
            if (!ClickAnswer(ND::Role::Confirm)) return false;
        } else if (!KeyAnswer(How::Esc)) {
            return false;
        }
        if (WorldMoved()) return Say(RV::Outcome::Invalid, "%s", kMovedText);
        int posts = 0, pictures = -1;
        bool remember = true;
        Q([&] {
            posts = g_offerPosts.load();
            pictures = g_offerPictures.load();
            remember = g_offerRemember.load();
            held = SF::HeldCount();
            return true;
        });
        const char* by = round == 0 ? "Download after the Pictures check was unticked" : "Escape";
        if (posts != round + 1)
            return Say(RV::Outcome::Fail, "content_offer: %s posted %d answers in all, expected %d", by, posts, round + 1);
        if (pictures != no || remember)
            return Say(RV::Outcome::Fail, "content_offer: %s posted Pictures=%d remember=%d, expected Pictures=No (%d) remember=0", by,
                       pictures, remember ? 1 : 0, no);
        if (held != base)
            return Say(RV::Outcome::Fail, "content_offer: %d surfaces still held after %s, expected %d", held, by, base);
        UE_LOGI("native_dialog_drill: content_offer round %d answered by %s -- Pictures=No, remember off, closed", round, by);
    }
    return true;
}

// The pointer walked onto the widget `widgetOf` names and left there, with nothing pressed. The caller releases the pointer.
bool WalkOnto(PC::Aim& aim, const std::function<void*()>& widgetOf) {
    int outcome = 0;   // 0 going, 1 on it, 2 invalid
    const char* text = "";
    Q([] { ui::native_pointer::Hold(); return true; });
    const uint64_t start = ::GetTickCount64();
    while (outcome == 0) {
        if (::GetTickCount64() - start > kBoundMs) {
            outcome = 2;
            text = "timed out waiting for the pointer to reach the dialog's button";
            break;
        }
        Q([&] {
            if (MovedNow()) { outcome = 2; text = kMovedText; return true; }
            void* const btn = widgetOf();
            if (!btn) { outcome = 2; text = "the dialog has no such widget to walk onto"; return true; }
            switch (PC::AimAtWidget(aim, btn)) {
            case PC::Aimed::Wait:     break;
            case PC::Aimed::NoWindow: outcome = 2; text = "the game window was not found to post to"; break;
            case PC::Aimed::Covered:  outcome = 2; text = PC::kCoveredText; break;
            case PC::Aimed::On:       outcome = 1; break;
            }
            return true;
        });
        if (outcome == 0) ::Sleep(30);
    }
    return outcome == 1 || Say(RV::Outcome::Invalid, "%s", text);
}

// A press and a release posted at the pointer where it stands, with no move before them: the click of a hand that did not move
// (the offer was rebuilt under it). True when the press landed on `widgetOf`'s widget and the click was handled to its end;
// else the verdict is said (INVALID: the pointer was not on that widget, so there was no stale click to judge).
bool ClickInPlace(PC::Aim& aim, const std::function<void*()>& widgetOf) {
    enum class S { Down, Land, Handled };
    S state = S::Down;
    int outcome = 0;   // 0 going, 1 handled, 2 invalid
    const char* text = "";
    const uint64_t start = ::GetTickCount64();
    while (outcome == 0) {
        if (::GetTickCount64() - start > kBoundMs) {
            outcome = 2;
            text = "timed out waiting for the click in place";
            break;
        }
        Q([&] {
            if (MovedNow()) { outcome = 2; text = kMovedText; return true; }
            void* const btn = widgetOf();
            if (!btn) { outcome = 2; text = "the dialog has no such widget to press"; return true; }
            switch (state) {
            case S::Down:
                if (PC::PostDown(aim, nullptr) == PC::Pressed::Sent) state = S::Land;
                else { outcome = 2; text = "the game window was not found to post to"; }
                break;
            case S::Land:
                switch (PC::AwaitPress(aim, btn, "the rebuilt button")) {
                case PC::Landing::Wait:   break;
                case PC::Landing::Landed:
                    if (PC::PostUp(aim)) state = S::Handled;
                    else { outcome = 2; text = "the game window was not found to post to"; }
                    break;
                case PC::Landing::Lost:
                case PC::Landing::GaveUp:
                    PC::PostUp(aim);   // the down is out: release it
                    outcome = 2;
                    text = "the pointer in place did not press the rebuilt button: the rebuild did not put the button under it";
                    break;
                }
                break;
            case S::Handled:
                if (PC::ClickHandled(aim)) outcome = 1;
                break;
            }
            return true;
        });
        if (outcome == 0) ::Sleep(30);
    }
    return outcome == 1 || Say(RV::Outcome::Invalid, "%s", text);
}

// A replace rebuilds the dialog (a Merge opens the same tag again), and a click made for what stood under a still pointer must
// not land on the new button there. There is one content kind (kKindCount is 1), so no second kind can arrive: the Merge is the
// same kind with a new tally. It shows that the player's untick survives the rebuild and that the dialog's pointer gate holds: a
// click in place on the rebuilt Download, with no pointer move since the build, is ignored whatever Slate reads hovered, and a
// walked click (it posts a move first) answers Pictures=No.
bool MergeLeg(int base) {
    const int no = static_cast<int>(SM::Answer::No);
    g_offerPosts.store(0);
    Q([] { OpenOffer(); return true; });
    if (!WaitUntil("the content offer to show", [] { return ND::IsShown(); })) return false;
    if (WorldMoved()) return Say(RV::Outcome::Invalid, "%s", kMovedText);
    if (!ClickOn([] { return ND::CheckWidget(0); }, false)) return false;   // untick Pictures
    if (WorldMoved()) return Say(RV::Outcome::Invalid, "%s", kMovedText);
    if (Q([] { return !ND::IsOpen() || g_offerPosts.load() != 0; }))
        return Say(RV::Outcome::Fail, "content_offer merge: a click on the Pictures check answered the offer");
    // The pointer onto Download and left there: the rebuild below puts a new Download under it.
    struct PointerGuard {
        ~PointerGuard() { Q([] { ui::native_pointer::Release(); return true; }); }
    } guard;
    const auto download = [] { return ND::ButtonWidget(ND::Role::Confirm); };
    PC::Aim aim;
    if (!WalkOnto(aim, download)) return false;
    Q([] {
        coop::content_policy::offer::Entry entry;
        entry.kind = coop::content_policy::Kind::Pictures;
        entry.tally.count = 40;
        entry.tally.bytes = 9100000;
        OP::Merge(&entry, 1);
        return true;
    });
    // The rebuilt dialog, laid out: its Download's rect is the same on two reads in a row.
    ue_wrap::FVector2D prevTl{}, prevSz{};
    bool havePrev = false;
    if (!WaitUntil("the rebuilt offer to be laid out", [&] {
            void* const btn = download();
            ue_wrap::FVector2D tl{}, sz{};
            if (!ND::IsShown() || !btn || !ue_wrap::umg::WidgetScreenRect(btn, tl, sz) || sz.X < 1.f || sz.Y < 1.f) {
                havePrev = false;
                return false;
            }
            const bool same = havePrev && tl.X == prevTl.X && tl.Y == prevTl.Y && sz.X == prevSz.X && sz.Y == prevSz.Y;
            prevTl = tl;
            prevSz = sz;
            havePrev = true;
            return same;
        }))
        return false;
    if (!ClickInPlace(aim, download)) return false;
    if (Q([] { return !ND::IsOpen() || g_offerPosts.load() != 0; }))
        return Say(RV::Outcome::Fail, "content_offer merge: a click on the rebuilt Download with no pointer move since the build "
                   "answered the offer");
    UE_LOGI("native_dialog_drill: content_offer merge: the click in place on the rebuilt Download was ignored");
    if (!ClickAnswer(ND::Role::Confirm)) return false;   // the walk enters it first
    if (WorldMoved()) return Say(RV::Outcome::Invalid, "%s", kMovedText);
    int posts = 0, pictures = -1, held = 0;
    bool remember = true;
    Q([&] {
        posts = g_offerPosts.load();
        pictures = g_offerPictures.load();
        remember = g_offerRemember.load();
        held = SF::HeldCount();
        return true;
    });
    if (posts != 1)
        return Say(RV::Outcome::Fail, "content_offer merge: the walked click on Download posted %d answers, expected 1", posts);
    if (pictures != no || remember)
        return Say(RV::Outcome::Fail, "content_offer merge: Download posted Pictures=%d remember=%d, expected Pictures=No (%d) "
                   "remember=0: the untick did not survive the Merge", pictures, remember ? 1 : 0, no);
    if (held != base)
        return Say(RV::Outcome::Fail, "content_offer merge: %d surfaces still held after Download, expected %d", held, base);
    UE_LOGI("native_dialog_drill: content_offer merge answered by Download -- the untick was kept, Pictures=No, closed");
    return true;
}

bool WorldLeg(int base) {
    UE_LOGI("native_dialog_drill: loading the save from the menu");
    g_gen.store(0);   // the save load changes the world, and the drill asked for it
    if (!harness::world_boot::BootStorySaveBlocking()) return Say(RV::Outcome::Invalid, "the save did not load from the menu");
    if (!WaitUntil("the world to be ready",
                   [] { return WI::CurrentWorldKind() == WI::WorldKind::Gameplay && coop::players::Registry::Get().Local() != nullptr; },
                   kLoadBoundMs))
        return false;
    Q([&] { g_gen.store(WI::Generation()); OpenEndReason(); return true; });
    if (!WaitUntil("the dialog to show over the world", [] { return ND::IsShown(); })) return false;
    bool shown = false, read = false;
    Q([&] {
        void* const pc = IM::LocalPlayerController();
        read = pc && IM::CursorShown(pc, shown);
        return true;
    });
    if (!read) return Say(RV::Outcome::Invalid, "the cursor's state could not be read over the world");
    if (!shown) return Say(RV::Outcome::Fail, "the dialog is up over the world and the mouse cursor is not shown");
    ::Sleep(800);
    harness::screenshot::CaptureNamed(L"native_dialog_world.png");
    if (!KeyAnswer(How::Enter)) return false;
    Q([&] {
        void* const pc = IM::LocalPlayerController();
        read = pc && IM::CursorShown(pc, shown);
        return true;
    });
    if (!read) return Say(RV::Outcome::Invalid, "the cursor's state could not be read after the answer");
    if (shown) return Say(RV::Outcome::Fail, "the dialog was answered over the world and the mouse cursor stayed shown");
    int held = 0;
    Q([&] { held = SF::HeldCount(); return true; });
    if (held != base) return Say(RV::Outcome::Fail, "%d surfaces held after the answer over the world, expected %d", held, base);
    UE_LOGI("native_dialog_drill: over the world the cursor was shown and was given back on the answer");
    if (!OfferLeg(base, L"native_dialog_content_offer.png")) return false;

    // The travel back to the menu with a dialog open.
    g_dropped.store(0);
    Q([] { OpenSample(); return true; });
    if (!WaitUntil("the sample dialog to show over the world", [] { return ND::IsShown(); })) return false;
    uint32_t gen = 0;
    bool dispatched = false;
    Q([&] {
        gen = WI::Generation();
        g_gen.store(0);   // this travel is the drill's own
        GT::SetTransparentBypass(14000);
        dispatched = ue_wrap::engine::ReturnToMainMenu();
        if (!dispatched) {
            GT::SetTransparentBypass(0);
            g_gen.store(gen);
        }
        return true;
    });
    if (!dispatched) return Say(RV::Outcome::Invalid, "the game's travel to the menu did not dispatch");
    // The release is decided at the world-change event: it is posted by the change itself, so two round trips after the change
    // it has run or never will. The menu world's kind is not waited for.
    if (!WaitUntil("the world to change after the travel", [&] { return WI::Generation() != gen; }, kLoadBoundMs)) return false;
    Drain();
    Drain();
    bool open = false;
    int dropped = 0;
    Q([&] {
        held = SF::HeldCount();
        open = ND::IsOpen(kSampleTag);
        dropped = g_dropped.load();
        return true;
    });
    if (held != base || open || dropped != 1)
        return Say(RV::Outcome::Fail, "the travel left the dialog up:%d surfaces held (expected %d), dialog %s, "
                   "dropped %d times (expected 1)", held, base, open ? "still open" : "closed", dropped);
    return true;
}

}  // namespace

bool Disabled(Fix fix) {
    const Arm a = WhichArm();
    return (fix == Fix::Keys && a == Arm::RedKeys) || (fix == Fix::Release && a == Arm::RedRelease) ||
           (fix == Fix::OfferEnter && a == Arm::RedOfferEnter) || (fix == Fix::HiddenHalf && a == Arm::RedHiddenHalf);
}

DWORD WINAPI Thread(LPVOID) {
    if (WhichArm() == Arm::Off) return 0;
    UE_LOGI("native_dialog_drill: arm %d", static_cast<int>(WhichArm()));
    int base = 0;
    // The game's main menu, as the other menu drills wait for it (hs_drill WaitMenu): the menu level's own ui_menu_C is up, and
    // the rig's menu helper, when armed, has travelled from the boot world and staged it. The boot world (the warning screen)
    // reads Other and has a viewport too, and the helper's travel tears it down, so neither alone says the menu is ready.
    if (!WaitUntil("the main menu world, ready", [] {
            void* const menu = ue_wrap::ui_menu::GamemodeMenu();
            return WI::CurrentWorldKind() == WI::WorldKind::Other && SF::ViewportReady() && menu && !ue_wrap::ui_menu::IsPauseInstance(menu) &&
                   (!coop::dev::menu_proceed::Armed() || coop::dev::menu_proceed::Ready());
        }))
        return 0;
    // A click is judged by Slate's hover, which follows the OS cursor unless the drill cursor answers it with the held point.
    bool cursor = false;
    Q([&] { coop::dev::drill_cursor::EnsureInstalled(); cursor = coop::dev::drill_cursor::Installed(); return true; });
    if (!cursor) {
        Say(RV::Outcome::Invalid, "the drill cursor is not installed: run with drill_cursor=1");
        return 0;
    }
    // The surfaces held before the drill opens anything (a dialog of the game's own owners may stand): every count is relative.
    // From here a world change the drill did not cause ends it INVALID.
    Q([&] { base = SF::HeldCount(); g_gen.store(WI::Generation()); return true; });

    const std::vector<Case> cases = {
        {"end_reason", &OpenEndReason,
         {{How::Click, ND::Role::Confirm}, {How::Esc, ND::Role::Back}, {How::Enter, ND::Role::Confirm}}, L"native_dialog_end_reason.png"},
        {"boot_warning", &OpenBootWarning,
         {{How::Click, ND::Role::Confirm}, {How::Esc, ND::Role::Back}, {How::Enter, ND::Role::Confirm}}, L"native_dialog_boot_warning.png"},
        {"sample", &OpenSample,
         {{How::Click, ND::Role::Confirm}, {How::Click, ND::Role::Back}, {How::Esc, ND::Role::Back}, {How::Enter, ND::Role::Confirm}},
         L"native_dialog_sample.png"},
    };
    for (const Case& c : cases)
        if (!RunCase(c, base)) return 0;
    OP::SetAnswerObserver(&OnOfferAnswer);
    if (!OfferLeg(base, nullptr)) return 0;
    if (!MergeLeg(base)) return 0;
    if (!WorldLeg(base)) return 0;
    RV::Say(kTag, RV::Outcome::Pass);
    return 0;
}

}  // namespace coop::dev::native_dialog_drill
