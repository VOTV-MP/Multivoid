// coop/dev/away_drill_guest.cpp -- see coop/dev/away_drill_detail.h. The guest: away behind other windows, the host's mark
// read once, back, the pause menu by a real Escape, the menu kept through a minimised window, back, then two of the reds.

#include "away_drill_detail.h"

#include "coop/dev/game_window.h"
#include "coop/input/input_owner.h"
#include "coop/player/away_state.h"
#include "coop/player/local_streams.h"
#include "coop/player/plate_style.h"
#include "coop/player/puppet_drive.h"
#include "ui/pause_menu_state.h"

#include "ue_wrap/engine/ui_menu.h"

#include <windows.h>

#include <optional>

namespace coop::dev::away_drill::detail {
namespace {

namespace RV   = coop::rig_verdict;
namespace IO   = coop::input::input_owner;
namespace away = coop::away_state;
namespace UIM  = ue_wrap::ui_menu;

constexpr uint64_t kEscapeBoundMs = 30000;   // from a posted Escape to the menu's own answer
constexpr uint64_t kMinimisedMs = 1000;      // how long the window stays minimised
constexpr int kHostSlot = 0;

enum class Step {
    Start, OwnAway, HostAwayWord, StoodWord, SeenAway, ReadHost, Back, SeenBack, MenuUp, MenuClock, SeenMenuAway, Minimised,
    Restored, MenuDown, SeenMenuBack, BitHeldBack, SeenRedNoBit, IgnoreBack, IgnoreOpen, IgnoreClock, IgnoreClose, SeenRedBack,
    Finished
};

Step     g_step = Step::Start;
uint64_t g_t0 = 0;              // when this step's condition was first read
uint32_t g_hostPoses = 0;       // the host's poses taken when it said it stands
bool     g_paintClosed = false; // the menu's paint stamp read closed while the window was minimised

// The steps in which away_state asks Windows about this window; in the rest a seam answers for it. None comes after the
// pause menu: the game takes its input back as the menu closes, which can bring the window in front.
bool ReadsRealWindow(Step s) {
    switch (s) {
        case Step::Start:
        case Step::OwnAway:
        case Step::HostAwayWord:
        case Step::StoodWord:
        case Step::SeenAway:
        case Step::ReadHost: return true;
        default:             return false;
    }
}

void Go(Step s, const char* missing, uint64_t boundMs = kStepBoundMs) {
    g_step = s;
    g_t0 = 0;
    Advance(missing, boundMs);
}

void Escape() {
    if (!coop::dev::game_window::PostKeyPress(VK_ESCAPE))
        Verdict(RV::Outcome::Invalid, "the Escape could not be posted to this window");
}

// The guest's next word to the host, and the wait for the host's answer.
void Tell(Word word, Step next, const char* missing) {
    Send(word);
    Go(next, missing);
}

// The clock's own rule, seen from outside: the answer is true at the first tick kAwayAfterMs after the step's first. Where the
// drill knows when the window left the front (`startSeen`: a seam moves it in that step), an answer true sooner fails too.
bool AwayBehind(uint64_t nowMs, bool startSeen, const char* what) {
    if (g_t0 == 0) g_t0 = nowMs;
    if (nowMs - g_t0 < away::kAwayAfterMs) {
        if (startSeen && away::Away())
            Verdict(RV::Outcome::Fail, "%s: the guest is away %llu ms after its window left the front, before 3 s", what,
                    static_cast<unsigned long long>(nowMs - g_t0));
        return false;
    }
    if (!away::Away()) {
        Verdict(RV::Outcome::Fail, "%s: the guest's window has been behind others for 3 s and the guest is not away", what);
        return false;
    }
    return true;
}

// The host's plate, read once after fresh poses of it: it was away before this guest came, so its mark must stand.
void ReadHostPlate() {
    LookAtPlate(kHostSlot);
    if (coop::puppet_drive::PosesTaken(kHostSlot) - g_hostPoses < kFreshPoses) return;
    const char* why = "";
    const Mark mark = ReadMark(kHostSlot, why);
    if (mark == Mark::NotInView) return;
    if (mark == Mark::Unreadable) { Verdict(RV::Outcome::Invalid, "%s", why); return; }
    if (mark == Mark::Wrong) { Verdict(RV::Outcome::Fail, "the host's plate: %s", why); return; }
    if (mark == Mark::Absent) {
        Verdict(RV::Outcome::Fail, "the host was away before this guest came and its plate shows no mark");
        return;
    }
    Say("read: the host was away before this guest came, its plate shows the mark");
    away::DevFront(IO::Front::Ours);
    Go(Step::Back, "tick after the seam put this window in front");
}

}  // namespace

void GuestTick(uint64_t nowMs) {
    const bool menuUp = UIM::PauseMenuUp();
    if (ReadsRealWindow(g_step) && IO::ForegroundNow() == IO::Front::Ours) {
        Verdict(RV::Outcome::Invalid, "the guest's game window %s",
                g_step == Step::Start ? "is in front at the start" : "came in front during the drill");
        return;
    }
    switch (g_step) {
    case Step::Start:
        if (!coop::plate_style::Current().away) {
            Verdict(RV::Outcome::Invalid, "the guest's plate style shows no away mark, so it can read none");
            return;
        }
        Send(Word::Ready);
        Go(Step::OwnAway, "3 s of this window behind others");
        return;
    case Step::OwnAway:
        if (!AwayBehind(nowMs, false, "at the start")) return;
        Say("is away: its window has been behind others for 3 s");
        Go(Step::HostAwayWord, "word of the host's own state", kJoinBoundMs);
        return;
    case Step::HostAwayWord: {
        uint32_t wasAway = 0;
        if (!Expect(Word::HostAway, &wasAway)) return;
        if (!wasAway) {
            Verdict(RV::Outcome::Invalid, "the host was not away before the guest came, so a joiner's mark was not measured");
            return;
        }
        Go(Step::StoodWord, "word that the host stands beside this guest", kJoinBoundMs);
        return;
    }
    case Step::StoodWord:
        if (!Expect(Word::Stood)) return;
        g_hostPoses = coop::puppet_drive::PosesTaken(kHostSlot);
        Tell(Word::Away, Step::SeenAway, "host's reading of this guest away");
        return;
    case Step::SeenAway:
        if (!Expect(Word::Seen)) return;
        Go(Step::ReadHost, "plate of the host in view with fresh poses of it");
        return;
    case Step::ReadHost:
        ReadHostPlate();
        return;
    case Step::Back:
        if (away::Away()) { Verdict(RV::Outcome::Fail, "with this window in front again the guest is still away"); return; }
        Tell(Word::Back, Step::SeenBack, "host's reading of this guest back");
        return;
    case Step::SeenBack:
        if (!Expect(Word::Seen)) return;
        Go(Step::MenuUp, "pause menu up after Escape", kEscapeBoundMs);
        Escape();
        return;
    case Step::MenuUp:
        if (!menuUp) return;
        Go(Step::MenuClock, "3 s of the pause menu");
        g_t0 = nowMs;
        if (away::Away()) Verdict(RV::Outcome::Fail, "the guest is away the moment its pause menu comes up");
        return;
    case Step::MenuClock:
        if (!menuUp) { Verdict(RV::Outcome::Invalid, "the pause menu went down by itself"); return; }
        if (nowMs - g_t0 < away::kAwayAfterMs) {
            if (away::Away())
                Verdict(RV::Outcome::Fail, "the guest is away %llu ms after its pause menu came up, before 3 s",
                        static_cast<unsigned long long>(nowMs - g_t0));
            return;
        }
        if (!away::Away()) {
            Verdict(RV::Outcome::Fail, "the pause menu has been up for 3 s and the guest is not away");
            return;
        }
        Say("is away: its pause menu has been up for 3 s");
        Tell(Word::MenuAway, Step::SeenMenuAway, "host's reading of this guest away in its menu");
        return;
    case Step::SeenMenuAway:
        if (!Expect(Word::Seen)) return;
        Go(Step::Minimised, "1 s with the window minimised");
        g_t0 = nowMs;
        g_paintClosed = false;
        MinimiseWindow();
        return;
    case Step::Minimised:
        if (!away::Away()) { Verdict(RV::Outcome::Fail, "the guest dropped its away state while its window was minimised"); return; }
        if (!ui::pause_menu_state::IsPauseMenuOpen()) g_paintClosed = true;
        if (nowMs - g_t0 < kMinimisedMs) return;
        RestoreWindow();
        Go(Step::Restored, "pause menu painting again after the window came back");
        return;
    case Step::Restored:
        if (!away::Away()) { Verdict(RV::Outcome::Fail, "the guest dropped its away state when its window came back"); return; }
        if (!ui::pause_menu_state::IsPauseMenuOpen()) { g_paintClosed = true; return; }
        if (!g_paintClosed) {
            Verdict(RV::Outcome::Invalid, "the menu's paint stamp never read closed while the window was minimised");
            return;
        }
        Say("stayed away: its pause menu stopped painting while the window was minimised");
        Go(Step::MenuDown, "pause menu down after Escape", kEscapeBoundMs);
        Escape();
        return;
    case Step::MenuDown:
        if (menuUp) return;
        if (away::Away()) {
            Verdict(RV::Outcome::Fail, "the pause menu is down and the guest is still away on that tick");
            return;
        }
        Tell(Word::MenuBack, Step::SeenMenuBack, "host's reading of this guest back from its menu");
        return;
    case Step::SeenMenuBack:
        if (!Expect(Word::Seen)) return;
        coop::local_streams::DevNoAwayBit(true);
        away::DevFront(IO::Front::Other);
        Go(Step::BitHeldBack, "3 s behind others with the away bit held back");
        return;
    case Step::BitHeldBack:
        if (!AwayBehind(nowMs, true, "with the away bit held back")) return;
        Say("red: is away with its away bit held back");
        Tell(Word::RedNoBit, Step::SeenRedNoBit, "host's reading of the guest under the red");
        return;
    case Step::SeenRedNoBit:
        if (!Expect(Word::Seen)) return;
        coop::local_streams::DevNoAwayBit(false);
        away::DevFront(IO::Front::Ours);
        Go(Step::IgnoreBack, "tick after the seam put this window in front");
        return;
    case Step::IgnoreBack:
        if (away::Away()) { Verdict(RV::Outcome::Fail, "with this window in front again the guest is still away"); return; }
        away::DevIgnoreMenu(true);
        Go(Step::IgnoreOpen, "pause menu up after Escape", kEscapeBoundMs);
        Escape();
        return;
    case Step::IgnoreOpen:
        if (!menuUp) return;
        Go(Step::IgnoreClock, "3 s of the pause menu under the red");
        g_t0 = nowMs;
        return;
    case Step::IgnoreClock:
        if (!menuUp) { Verdict(RV::Outcome::Invalid, "the pause menu went down by itself under the red"); return; }
        if (away::Away()) {
            Verdict(RV::Outcome::Fail, "the red did not bite: the guest is away with its menu's answer ignored");
            return;
        }
        if (nowMs - g_t0 < away::kAwayAfterMs) return;
        Say("red: the menu's answer ignored, the guest is not away 3 s into its pause menu, so the reading refuses it");
        Go(Step::IgnoreClose, "pause menu down after Escape", kEscapeBoundMs);
        Escape();
        return;
    case Step::IgnoreClose:
        if (menuUp) return;
        away::DevIgnoreMenu(false);
        Tell(Word::RedBack, Step::SeenRedBack, "host's red on this guest back");
        return;
    case Step::SeenRedBack:
        if (!Expect(Word::Seen)) return;
        away::DevFront(std::nullopt);
        Send(Word::Done);
        Say("has nothing left");
        Go(Step::Finished, "end of the run", ~0ull);
        return;
    case Step::Finished:
        return;
    }
}

}  // namespace coop::dev::away_drill::detail
