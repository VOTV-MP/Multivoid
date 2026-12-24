// coop/dev/native_dialog_drill_offer.cpp -- the content offer's legs of the native dialog drill (see coop/dev/native_dialog_drill.h).

#include "native_dialog_drill_detail.h"

#include "coop/content_policy/offer_prompt.h"
#include "coop/dev/native_dialog_drill.h"
#include "coop/dev/posted_click.h"
#include "coop/session/rig_verdict.h"
#include "harness/screenshot.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_state.h"
#include "ui/content_offer_dialog.h"
#include "ui/native_dialog.h"
#include "ui/native_pointer.h"
#include "ui/native_surface.h"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>

namespace coop::dev::native_dialog_drill::detail {
namespace {

namespace RV = coop::rig_verdict;
namespace PC = coop::dev::posted_click;
namespace ND = ui::native_dialog;
namespace SF = ui::native_surface;

// --- the content offer ---

namespace OP = coop::content_policy::offer_prompt;
namespace SM = coop::content_policy::server_memory;

// What PostAnswer was last called with, and how many times: written on the game thread by the observer, read through Q.
std::atomic<int> g_offerPosts{0};
std::atomic<int> g_offerPictures{-1};
std::atomic<bool> g_offerRemember{false};

void OnOfferAnswer(const OP::Snapshot&, const coop::content_policy::answer_rule::Click& click) {
    g_offerPictures.store(static_cast<int>(click.kind[static_cast<size_t>(coop::content_policy::Kind::Pictures)].answer));
    g_offerRemember.store(click.remember);
    g_offerPosts.fetch_add(1);
}

// The offer, armed with a token that is not the live one: offer::SubmitAnswer discards a click of a window that was replaced, so
// nothing the drill answers is applied or remembered. Each new arming has a token of its own, so the dialog starts from its
// defaults (the Pictures check ticked, Remember off) as a new window does; arming the same token again rebuilds it.
uint64_t g_offerToken = 0xD0C0FFEE00ull;   // game thread; far above any live arming counter

void ArmOffer(uint32_t count, uint64_t bytes) {
    coop::content_policy::offer::Entry entry;
    entry.kind = coop::content_policy::Kind::Pictures;
    entry.listing.count = count;
    entry.listing.bytes = bytes;
    OP::Arm(g_offerToken, "drl:0123456789abcdef", "Drill server", &entry, 1);
}

void OpenOffer() {
    ++g_offerToken;
    ArmOffer(12, 3400000);
}

// The lines the dialog logs for an answered window of the drill's offer (no answer of it is kept, so Remember starts off).
constexpr const char* kDownloadAsIs = "content_offer: answered by Download: pictures tick=1 moved=0, remember=0 moved=0";
constexpr const char* kDownloadUnticked = "content_offer: answered by Download: pictures tick=0 moved=1, remember=0 moved=0";
constexpr const char* kNotNow = "content_offer: answered by Not now: pictures tick=1 moved=0, remember=0 moved=0";

// Judges the line of the answer just given, and takes it. False, the verdict said, when it is another.
bool LineIs(const char* expected) {
    std::string said;
    Q([&] { said = ui::content_offer_dialog::TakeAnswerLine(); return true; });
    return said == expected ||
           Say(RV::Outcome::Fail, "content_offer: the window logged '%s', expected '%s'", said.c_str(), expected);
}

}  // namespace

void InstallOfferObserver() { OP::SetAnswerObserver(&OnOfferAnswer); }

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
        Q([&] { held = SF::ModalCount(); return true; });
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
        if (!LineIs(round == 0 ? kDownloadUnticked : kNotNow)) return false;
        int posts = 0, pictures = -1;
        bool remember = true;
        Q([&] {
            posts = g_offerPosts.load();
            pictures = g_offerPictures.load();
            remember = g_offerRemember.load();
            held = SF::ModalCount();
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

namespace {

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
            // Once the up is sent the dialog may close: in the control it must, and its widget is gone.
            if (!btn && state != S::Handled) { outcome = 2; text = "the dialog has no such widget to press"; return true; }
            switch (state) {
            case S::Down:
                switch (PC::PostDown(aim, nullptr)) {
                case PC::Pressed::Sent:     state = S::Land; break;
                case PC::Pressed::Moved:    break;   // not yet (posted_click.h): ask again
                case PC::Pressed::NoWindow: outcome = 2; text = "the game window was not found to post to"; break;
                }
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

// The offer's Download button is 100 high with its top 50 behind the window. A press at its horizontal centre and a quarter of
// its height from the top lies over the window. The point is judged to lie inside the button's rect AND the window's rect, or
// the leg is INVALID: it must not pass for a press that never met the window. The pointer is posted onto the point and the
// press waits until Slate reads the window or the button hovered, a state, not a clock. Opens a fresh offer, presses, and
// returns once the click was handled to its end; the caller judges what it did. `ignored` is how many clicks the appearance
// rule ignored meanwhile: the press waits until the dialog takes clicks, so a rule that held it would hide the window's
// protection, and the caller refuses to judge then. False, the verdict said, when it could not.
bool PressHiddenHalf(uint32_t& ignored) {
    g_offerPosts.store(0);
    Q([] { OpenOffer(); return true; });
    if (!WaitUntil("the content offer to show", [] { return ND::IsShown(); })) return false;
    if (WorldMoved()) return Say(RV::Outcome::Invalid, "%s", kMovedText);
    struct PointerGuard {
        ~PointerGuard() { Q([] { ui::native_pointer::Release(); return true; }); }
    } guard;
    const auto download = [] { return ND::ButtonWidget(ND::Role::Confirm); };
    if (!Q([] { return ND::WindowWidget() != nullptr && ND::ButtonWidget(ND::Role::Confirm) != nullptr; }))
        return Say(RV::Outcome::Invalid, "the offer has no window widget or no Download button to press over");
    if (!WaitTakesClicks()) return false;   // else the appearance rule, not the window, would decide the press below
    uint32_t ignoredBefore = 0;
    Q([&] { ignoredBefore = ND::ClicksIgnored(); return true; });
    // Both rects laid out and the same on two reads in a row; the point is taken from the settled ones.
    ue_wrap::FVector2D prevB{}, prevBs{}, prevW{}, prevWs{};
    bool havePrev = false;
    float px = 0.f, py = 0.f;
    bool inButton = false, inWindow = false;
    if (!WaitUntil("the offer to be laid out", [&] {
            void* const btn = download();
            void* const win = ND::WindowWidget();
            ue_wrap::FVector2D b{}, bs{}, w{}, ws{};
            if (!ND::IsShown() || !btn || !win || !ue_wrap::umg::WidgetScreenRect(btn, b, bs) ||
                !ue_wrap::umg::WidgetScreenRect(win, w, ws) || bs.X < 1.f || bs.Y < 1.f || ws.X < 1.f || ws.Y < 1.f) {
                havePrev = false;
                return false;
            }
            const bool same = havePrev && b.X == prevB.X && b.Y == prevB.Y && bs.X == prevBs.X && bs.Y == prevBs.Y &&
                              w.X == prevW.X && w.Y == prevW.Y && ws.X == prevWs.X && ws.Y == prevWs.Y;
            prevB = b; prevBs = bs; prevW = w; prevWs = ws;
            havePrev = true;
            px = b.X + bs.X * 0.5f;
            py = b.Y + bs.Y * 0.25f;
            inButton = px >= b.X && px < b.X + bs.X && py >= b.Y && py < b.Y + bs.Y;
            inWindow = px >= w.X && px < w.X + ws.X && py >= w.Y && py < w.Y + ws.Y;
            return same;
        }))
        return false;
    if (!inButton || !inWindow)
        return Say(RV::Outcome::Invalid, "the point a quarter down Download is not inside both Download's rect and the window's "
                   "rect (button %d, window %d): the press would not meet the window", inButton ? 1 : 0, inWindow ? 1 : 0);
    enum class S { Aim, Settle, Down, Land, Handled };
    PC::Aim aim;
    S state = S::Aim;
    int outcome = 0;   // 0 going, 1 handled, 2 invalid
    const char* text = "";
    Q([] { ui::native_pointer::Hold(); return true; });
    const uint64_t start = ::GetTickCount64();
    while (outcome == 0) {
        if (::GetTickCount64() - start > kBoundMs) {
            outcome = 2;
            text = "timed out waiting for the press over Download's hidden half";
            break;
        }
        Q([&] {
            if (MovedNow()) { outcome = 2; text = kMovedText; return true; }
            void* const btn = download();
            void* const win = ND::WindowWidget();
            // Once the press is sent the offer may close: in the control it must.
            if (state != S::Handled && (!btn || !win)) {
                outcome = 2;
                text = "the offer went away before the press over Download's hidden half";
                return true;
            }
            switch (state) {
            case S::Aim:
                switch (PC::AimAtPoint(aim, px, py)) {
                case PC::Aimed::Wait:     break;
                case PC::Aimed::NoWindow: outcome = 2; text = "the game window was not found to post to"; break;
                case PC::Aimed::Covered:  outcome = 2; text = PC::kCoveredText; break;   // a point aim never says it
                case PC::Aimed::On:       state = S::Settle; break;
                }
                break;
            case S::Settle: {
                bool onWindow = false, onButton = false;
                if (!ue_wrap::umg::WidgetIsHovered(win, onWindow) || !ue_wrap::umg::WidgetIsHovered(btn, onButton)) {
                    outcome = 2;
                    text = "the hover of the window or of Download could not be read";
                } else if (onWindow || onButton) {
                    state = S::Down;
                }
                break;
            }
            case S::Down:
                switch (PC::PostDown(aim, nullptr)) {
                case PC::Pressed::Sent:     state = S::Land; break;
                case PC::Pressed::Moved:    break;   // not yet (posted_click.h): ask again
                case PC::Pressed::NoWindow: outcome = 2; text = "the game window was not found to post to"; break;
                }
                break;
            case S::Land:
                if (PC::PostUp(aim)) state = S::Handled;
                else { outcome = 2; text = "the game window was not found to post to"; }
                break;
            case S::Handled:
                if (PC::ClickHandled(aim)) outcome = 1;
                break;
            }
            return true;
        });
        if (outcome == 0) ::Sleep(30);
    }
    if (outcome != 1) return Say(RV::Outcome::Invalid, "%s", text);
    if (WorldMoved()) return Say(RV::Outcome::Invalid, "%s", kMovedText);
    Q([&] { ignored = ND::ClicksIgnored() - ignoredBefore; ui::native_pointer::Release(); return true; });
    return true;
}

// Whether the kit builds the window's fill with the protection (taking the pointer over a button's hidden half). On, except
// inside the control press; back on at every exit of the leg, whatever the verdict.
std::atomic<bool> g_protection{true};

struct ProtectionOff {
    ProtectionOff() { g_protection.store(false); }
    ~ProtectionOff() { g_protection.store(true); }
};

// The window a dialog button's click must begin after the dialog appeared (ui/native_dialog) while a step overrides it:
// milliseconds, kSystemWindow for the system's double-click time.
constexpr int32_t kSystemWindow = INT32_MAX;
std::atomic<int32_t> g_clickWindowMs{kSystemWindow};

struct ClickWindow {
    explicit ClickWindow(int32_t ms) { g_clickWindowMs.store(ms); }
    ~ClickWindow() { g_clickWindowMs.store(kSystemWindow); }
};

// The offer's Download rect once it is laid out: the same on two reads in a row. False, the verdict said, on a bound.
bool WaitDownloadRect(const std::function<void*()>& download, const char* what, ue_wrap::FVector2D& tl, ue_wrap::FVector2D& sz) {
    ue_wrap::FVector2D prevTl{}, prevSz{};
    bool havePrev = false;
    return WaitUntil(what, [&] {
        void* const btn = download();
        ue_wrap::FVector2D t{}, z{};
        if (!ND::IsShown() || !btn || !ue_wrap::umg::WidgetScreenRect(btn, t, z) || z.X < 1.f || z.Y < 1.f) {
            havePrev = false;
            return false;
        }
        const bool same = havePrev && t.X == prevTl.X && t.Y == prevTl.Y && z.X == prevSz.X && z.Y == prevSz.Y;
        prevTl = t;
        prevSz = z;
        havePrev = true;
        tl = t;
        sz = z;
        return same;
    });
}

// What a rebuild step saw of the rebuilt dialog: the tick it was rebuilt at and the ignored count before the click in place.
struct RebuildProbe {
    uint32_t rebuiltAt = 0;
    uint32_t ignoredBefore = 0;
};

// A fresh offer, its Pictures check unticked when `untick`, the pointer walked onto Download and left there, a rebuild of the
// dialog under it, and then a press and release in place with no move before them, with the appearance window
// `windowMs` from the rebuild to the click's end. True once that click was handled to its end; else the verdict is said. The
// caller judges what the click did and releases the pointer. Once the press is sent the offer may close (in the control it
// must), so ClickInPlace's guards on a vanished widget stop at the press.
bool RebuildPressInPlace(bool untick, int32_t windowMs, RebuildProbe& probe) {
    g_offerPosts.store(0);
    Q([] { OpenOffer(); return true; });
    if (!WaitUntil("the content offer to show", [] { return ND::IsShown(); })) return false;
    if (WorldMoved()) return Say(RV::Outcome::Invalid, "%s", kMovedText);
    if (untick) {
        if (!ClickOn([] { return ND::CheckWidget(0); }, false)) return false;
        if (WorldMoved()) return Say(RV::Outcome::Invalid, "%s", kMovedText);
        if (Q([] { return !ND::IsOpen() || g_offerPosts.load() != 0; }))
            return Say(RV::Outcome::Fail, "content_offer rebuild: a click on the Pictures check answered the offer");
    }
    // The pointer onto Download and left there: the rebuild below puts a new Download under it.
    const auto download = [] { return ND::ButtonWidget(ND::Role::Confirm); };
    PC::Aim aim;
    if (!WalkOnto(aim, download)) return false;
    ClickWindow window(windowMs);
    Q([&] {
        ArmOffer(40, 9100000);   // the same window listed anew
        probe.rebuiltAt = ::GetTickCount();
        return true;
    });
    ue_wrap::FVector2D tl{}, sz{};
    if (!WaitDownloadRect(download, "the rebuilt offer to be laid out", tl, sz)) return false;
    // Else the press in place would belong to the burst of the untick click, and its burst would begin before the rebuild.
    if (!WaitPressesQuiet()) return false;
    Q([&] { probe.ignoredBefore = ND::ClicksIgnored(); return true; });
    return ClickInPlace(aim, download);
}

// What an appearance arm saw: the ticks it opened the offer at and the ignored count before it.
struct AppearanceProbe {
    uint32_t openedAt = 0;
    uint32_t ignoredBefore = 0;
};

// One arm of the appearance rule with the window `windowMs`: the presses made quiet first (the click's press then begins a burst
// of its own), a fresh offer opened, and a walked click on its Download at once, before the dialog would take clicks. Returns
// once that click was handled to its end, the offer's end or its answer left for the caller to read.
bool AppearanceClick(int32_t windowMs, AppearanceProbe& probe) {
    if (!WaitPressesQuiet()) return false;
    ClickWindow window(windowMs);
    g_offerPosts.store(0);
    Q([&] {
        probe.ignoredBefore = ND::ClicksIgnored();
        OpenOffer();
        probe.openedAt = ::GetTickCount();
        return true;
    });
    if (!WaitUntil("the content offer to show", [] { return ND::IsShown(); })) return false;
    if (WorldMoved()) return Say(RV::Outcome::Invalid, "%s", kMovedText);
    return ClickOn([] { return ND::ButtonWidget(ND::Role::Confirm); }, false, false);
}

}  // namespace

// Two presses at the same point of the offer, a quarter down Download, behind the window. The CONTROL builds the offer with the
// protection off: the press reaches Download and the offer MUST be answered, else the point proves nothing and the leg is
// INVALID. The CHECK builds it with the protection on, under a fresh token: the window takes the press and the offer must stay
// open with no answer posted, else FAIL. Both arm the drill's stale token, so nothing is applied or written.
bool HiddenHalfLeg(int base) {
    uint32_t ignored = 0;
    {
        ProtectionOff off;
        UE_LOGI("native_dialog_drill: content_offer hidden half, control: the press with the window's protection off");
        if (!PressHiddenHalf(ignored)) return false;
        if (!Q([] { return !ND::IsOpen() && g_offerPosts.load() != 0; }))
            return Say(RV::Outcome::Invalid, "the hidden half did not take a click with the protection off, so the check proves "
                       "nothing");
        if (!LineIs(kDownloadAsIs)) return false;
        UE_LOGI("native_dialog_drill: content_offer hidden half, control: the press answered the offer, so the point meets Download");
    }
    UE_LOGI("native_dialog_drill: content_offer hidden half, check: the press with the window's protection on");
    if (!PressHiddenHalf(ignored)) return false;
    if (Q([] { return !ND::IsOpen() || g_offerPosts.load() != 0; }))
        return Say(RV::Outcome::Fail, "a click on the window over Download's hidden half answered the offer");
    if (ignored != 0)
        return Say(RV::Outcome::Invalid, "the appearance rule ignored the press over Download's hidden half, so the window's "
                   "protection is not what held it and the check proves nothing");
    UE_LOGI("native_dialog_drill: content_offer hidden half, check: the window took the press, the offer stayed open");
    if (!KeyAnswer(How::Esc)) return false;   // closes it: Not now
    if (!LineIs(kNotNow)) return false;
    int held = 0;
    Q([&] { held = SF::ModalCount(); return true; });
    if (held != base)
        return Say(RV::Outcome::Fail, "content_offer: %d surfaces still held after the hidden-half leg, expected %d", held, base);
    return true;
}

// A replace rebuilds the dialog (the same window armed again opens the same tag), and a click made for what stood under a still
// pointer must not land on the new button there. The rebuild here is the same kind with new numbers. The CONTROL runs the press in place with the appearance window 0 from the rebuild: it MUST answer
// the offer, else the leg is INVALID and the check proves nothing. The CHECK, with the window 5000 ms, shows that the player's
// untick survives the rebuild and that a click in place on the rebuilt Download, a moment after the build, is ignored whatever
// Slate reads hovered (the kit says it ignored it); then, with the system's window and the dialog taking clicks, a walked click
// answers Pictures=No.
bool RebuildLeg(int base) {
    constexpr int32_t kCheckWindowMs = 5000;
    const int no = static_cast<int>(SM::Answer::No);
    // The pointer is held through the leg and given back at every exit.
    struct PointerGuard {
        ~PointerGuard() { Q([] { ui::native_pointer::Release(); return true; }); }
    } guard;
    RebuildProbe probe;
    UE_LOGI("native_dialog_drill: content_offer rebuild, control: the press in place with the appearance window 0");
    if (!RebuildPressInPlace(false, 0, probe)) return false;
    if (!Q([] { return !ND::IsOpen() && g_offerPosts.load() != 0; }))
        return Say(RV::Outcome::Invalid, "the press in place did not answer with the appearance window 0, so the check proves "
                   "nothing");
    if (!LineIs(kDownloadAsIs)) return false;
    UE_LOGI("native_dialog_drill: content_offer rebuild, control: the press in place answered the offer, so it reaches the "
            "rebuilt Download");
    UE_LOGI("native_dialog_drill: content_offer rebuild, check: the press in place with the appearance window %d ms", kCheckWindowMs);
    if (!RebuildPressInPlace(true, kCheckWindowMs, probe)) return false;
    bool answered = false;
    uint32_t ignored = 0, elapsed = 0;
    Q([&] {
        answered = !ND::IsOpen() || g_offerPosts.load() != 0;
        ignored = ND::ClicksIgnored() - probe.ignoredBefore;
        elapsed = ::GetTickCount() - probe.rebuiltAt;
        return true;
    });
    if (answered) {
        if (elapsed >= static_cast<uint32_t>(kCheckWindowMs))
            return Say(RV::Outcome::Invalid, "the click in place came more than %d ms after the rebuild, so it was not early and the "
                       "check proves nothing", kCheckWindowMs);
        return Say(RV::Outcome::Fail, "content_offer rebuild: a click on the rebuilt Download a moment after the build answered the "
                   "offer");
    }
    if (ignored == 0)
        return Say(RV::Outcome::Invalid, "the click in place never reached a button of the rebuilt offer's handler, so the check "
                   "proves nothing");
    UE_LOGI("native_dialog_drill: content_offer rebuild: the click in place on the rebuilt Download was ignored");
    if (!ClickAnswer(ND::Role::Confirm)) return false;   // waits until the dialog takes clicks, then walks onto it
    if (WorldMoved()) return Say(RV::Outcome::Invalid, "%s", kMovedText);
    if (!LineIs(kDownloadUnticked)) return false;
    int posts = 0, pictures = -1, held = 0;
    bool remember = true;
    Q([&] {
        posts = g_offerPosts.load();
        pictures = g_offerPictures.load();
        remember = g_offerRemember.load();
        held = SF::ModalCount();
        return true;
    });
    if (posts != 1)
        return Say(RV::Outcome::Fail, "content_offer rebuild: the walked click on Download posted %d answers, expected 1", posts);
    if (pictures != no || remember)
        return Say(RV::Outcome::Fail, "content_offer rebuild: Download posted Pictures=%d remember=%d, expected Pictures=No (%d) "
                   "remember=0: the untick did not survive the rebuild", pictures, remember ? 1 : 0, no);
    if (held != base)
        return Say(RV::Outcome::Fail, "content_offer rebuild: %d surfaces still held after Download, expected %d", held, base);
    UE_LOGI("native_dialog_drill: content_offer rebuild answered by Download -- the untick was kept, Pictures=No, closed");
    return true;
}

// A click made soon after the dialog appeared is aimed at what stood there before and answers nothing. The CONTROL sets the
// window to 0, so a click after the appearance counts: the walked click MUST answer the offer, else the leg is INVALID. The CHECK
// sets it to 5000 ms: the same sequence, and the click comes within it, so the offer must stay open with no answer posted and
// the kit must say it ignored a click, else FAIL (answered) or INVALID (the click never reached the button's handler, or it
// came after the window and rightly answered). Both arm the drill's stale token, so nothing is applied or written.
bool AppearanceLeg(int base) {
    constexpr int32_t kCheckWindowMs = 5000;
    AppearanceProbe probe;
    UE_LOGI("native_dialog_drill: content_offer appearance, control: a walked click at once, window 0");
    if (!AppearanceClick(0, probe)) return false;
    if (!Q([] { return !ND::IsOpen() && g_offerPosts.load() != 0; }))
        return Say(RV::Outcome::Invalid, "the click did not answer the offer with the appearance window 0, so the check proves "
                   "nothing");
    if (!LineIs(kDownloadAsIs)) return false;
    UE_LOGI("native_dialog_drill: content_offer appearance, control: the click answered the offer, so the walked click reaches "
            "Download");
    UE_LOGI("native_dialog_drill: content_offer appearance, check: the same sequence with the window %d ms", kCheckWindowMs);
    if (!AppearanceClick(kCheckWindowMs, probe)) return false;
    bool answered = false;
    uint32_t ignored = 0, elapsed = 0;
    Q([&] {
        answered = !ND::IsOpen() || g_offerPosts.load() != 0;
        ignored = ND::ClicksIgnored() - probe.ignoredBefore;
        elapsed = ::GetTickCount() - probe.openedAt;
        return true;
    });
    if (answered) {
        if (elapsed >= static_cast<uint32_t>(kCheckWindowMs))
            return Say(RV::Outcome::Invalid, "the walked click came more than %d ms after the offer appeared, so it was not early "
                       "and the check proves nothing", kCheckWindowMs);
        return Say(RV::Outcome::Fail, "a click soon after the offer appeared answered it");
    }
    if (ignored == 0)
        return Say(RV::Outcome::Invalid, "the walked click never reached a button's handler, so the check proves nothing");
    UE_LOGI("native_dialog_drill: content_offer appearance, check: the early click was ignored, the offer stayed open");
    if (!KeyAnswer(How::Esc)) return false;   // closes it: Not now
    if (!LineIs(kNotNow)) return false;
    int held = 0;
    Q([&] { held = SF::ModalCount(); return true; });
    if (held != base)
        return Say(RV::Outcome::Fail, "content_offer: %d surfaces still held after the appearance leg, expected %d", held, base);
    return true;
}

}  // namespace coop::dev::native_dialog_drill::detail

namespace coop::dev::native_dialog_drill {

bool WindowTakesPointer() { return detail::g_protection.load(); }

int32_t ClickWindowMs() {
    const int32_t ms = detail::g_clickWindowMs.load();
    return ms != detail::kSystemWindow ? ms : static_cast<int32_t>(::GetDoubleClickTime());
}

}  // namespace coop::dev::native_dialog_drill
