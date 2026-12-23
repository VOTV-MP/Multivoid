// coop/dev/vidcam_hint_drill.cpp -- see coop/dev/vidcam_hint_drill.h.

#include "coop/dev/vidcam_hint_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/input_stub.h"
#include "coop/dev/drill_cursor.h"
#include "coop/dev/drill_hand.h"
#include "coop/dev/game_window.h"
#include "coop/dev/posted_click.h"
#include "coop/net/session.h"
#include "coop/notice/hint_feed.h"
#include "coop/player/players_registry.h"
#include "coop/session/net_pump.h"  // HasAnnouncedWorldReady
#include "coop/session/rig_verdict.h"
#include "coop/text/utf8_codec.h"

#include "harness/screenshot.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/devices/video_camera.h"
#include "ue_wrap/engine/input_settings.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/world/profile.h"

#include <windows.h>

#include <chrono>
#include <cstdint>
#include <string>

namespace coop::dev::vidcam_hint_drill {
namespace {

namespace VC = ue_wrap::video_camera;
namespace HF = coop::hint_feed;
namespace PC = coop::dev::posted_click;
namespace RV = coop::rig_verdict;
namespace DR = coop::director;
using Clock = std::chrono::steady_clock;

enum class Arm : uint8_t { Off, Host, Client };

Arm ArmNow() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::vidcam_hint_drill);
        return v == "host" ? Arm::Host : v == "client" ? Arm::Client : Arm::Off;
    }();
    return arm;
}

// Armed: waiting for the peer to be in a world with its player. WaitViewfinder: the camera is in the hand. Click: a left
// click on the world is being posted. WaitFirst: it started a recording, or did not. OpenPress, OpenRelease and
// WaitScreen: the right button opens the camera's screen. PressTab and WaitControls: its controls page is turned up when
// another stands. PressRecord: a click on the record button, the first to stop the take and the second to start one.
// WaitStopped: the take's export runs. WaitSecond: the second click started a recording, or did not. EscDown, EscUp and
// WaitClosed: Escape closes the screen. Picture: the row without the screen over it, and then the verdict is said. One
// input step a tick. The latch is per PROCESS: the drill's one verdict is its end.
enum class Phase : uint8_t {
    Armed, WaitViewfinder, Click, WaitFirst,
    OpenPress, OpenRelease, WaitScreen, PressTab, WaitControls,
    PressRecord, WaitStopped, WaitSecond,
    EscDown, EscUp, WaitClosed, Picture, Done
};
Phase g_phase = Phase::Armed;
Clock::time_point g_since{};

PC::Aim g_aim;
int g_clickStep = 0;       // the world click's: 0 move, 1 button down, 2 button up, 3 the release leaves the queue
int g_press = 0;           // a widget click's: 0 aim, 1 button down, 2 the button reads pressed, 3 handled
uint64_t g_afterRow = 0;   // the newest hint row before the first click
uint64_t g_late = 0;       // the feed's late rows then
std::string g_needle;      // the "rotate" key's label, as the row spells it
bool g_second = false;     // the record click that follows starts the second take

// The video camera's list_props row name and its class. Its overlay is shown while the player holds one.
constexpr const wchar_t* kItem = L"vidcam";
constexpr const wchar_t* kClass = L"prop_vidcam_C";

// The "rotate" action, the right button by default, as the player Blueprint takes it: with a camera in the hand its press
// opens the camera's screen.
DR::InputStub g_openPress{L"InpActEvt_rotate_K2Node_InputActionEvent_16"};
DR::InputStub g_openRelease{L"InpActEvt_rotate_K2Node_InputActionEvent_17"};

// Bounds on waits that otherwise end on the game's own state; passing one only says INVALID.
constexpr auto kBound = std::chrono::seconds(15);
constexpr auto kExportBound = std::chrono::seconds(60);
// The closed screen is still in the frame on the window; the picture waits for the next ones.
constexpr auto kDrawn = std::chrono::milliseconds(250);

const char* Me() { return ArmNow() == Arm::Host ? "host" : "client"; }

const char* Name(VC::View v) {
    return v == VC::View::Viewfinder ? "viewfinder" : v == VC::View::Recording ? "recording" : "none";
}

VC::View Shown() {
    VC::View v = VC::View::None;
    return VC::ReadView(v) ? v : VC::View::None;
}

void Go(Phase next) {
    g_since = Clock::now();
    g_phase = next;
}

bool Late(std::chrono::seconds bound = kBound) { return Clock::now() - g_since > bound; }

void Finish(RV::Outcome outcome, const std::string& why) {
    const char* const word = outcome == RV::Outcome::Pass ? "PASS" : outcome == RV::Outcome::Fail ? "FAIL" : "INVALID";
    PC::Release();  // the pointer, when a click still holds it
    UE_LOGI("[VIDCAM-HINT-DRILL] %s %s: %s", Me(), word, why.c_str());
    RV::Say("vidcam-hint", outcome, "%s", why.c_str());
    g_phase = Phase::Done;
}

void Invalid(const std::string& why) { Finish(RV::Outcome::Invalid, why); }

bool Ready(coop::net::Session& s) {
    if (coop::players::Registry::Get().Local() == nullptr) return false;
    if (ue_wrap::world_identity::CurrentWorldKind() != ue_wrap::world_identity::WorldKind::Gameplay) return false;
    return s.role() == coop::net::Role::Host || coop::net_pump::HasAnnouncedWorldReady();
}

// What the run needs before its first step: the row has somewhere to go and keys to name, and the click a held pointer.
bool Prepare() {
    bool popups = true;
    if (!ue_wrap::profile::ReadSettingsEnablePopups(popups)) popups = true;  // as the feed reads it
    if (!popups || HF::PlaceNow(HF::Kind::Notice) != HF::Place::Popup) {
        Invalid("hint rows are off on this machine (the game's popups or ui.messages.answers)");
        return false;
    }
    g_needle = coop::text::ToUtf8(ue_wrap::input_settings::KeyLabelOf("rotate"));
    if (g_needle.empty()) {
        Invalid("the game's table gives no key label for rotate");
        return false;
    }
    coop::dev::drill_cursor::EnsureInstalled();
    if (!coop::dev::drill_cursor::Installed()) {
        Invalid("the drill cursor is not installed: run with drill_cursor=1");
        return false;
    }
    return true;
}

void StartClick() {
    g_aim = PC::Aim{};
    g_clickStep = 0;
    Go(Phase::Click);
}

// One step of the left click a tick: the pointer to the middle of the window, the button down, the button up, and then
// the release leaving the window's queue.
void ClickStep() {
    switch (g_clickStep) {
    case 0:
        if (!PC::MoveToWindowCentre(g_aim)) return Invalid("the game window was not found to click");
        break;
    case 1:
        if (PC::PostDown(g_aim, nullptr) != PC::Pressed::Sent) return Invalid("the left click could not be posted");
        break;
    case 2:
        if (!PC::PostUp(g_aim)) return Invalid("the left click's release could not be posted");
        break;
    default:
        if (!PC::ClickHandled(g_aim)) {
            if (Late()) Invalid("the posted click never left the window's queue");
            return;
        }
        PC::Release();
        Go(Phase::WaitFirst);
        return;
    }
    ++g_clickStep;
}

// Judged the tick the overlay reads Recording and the feed holds no row still waiting: the watch ran at the end of the
// updUI that started the recording, so its row, if it said one, is raised by then, and nothing later adds it.
bool RowsRaised(int& rows) {
    const HF::Totals t = HF::Read();
    if (t.waiting > 0) return false;
    if (t.late != g_late) {
        Invalid("a row waited past its bound and went to the chat, so the count cannot be judged");
        return false;
    }
    rows = HF::CountEmitted(g_needle, g_afterRow);
    return true;
}

void StartPress(Phase phase) {
    g_aim = PC::Aim{};
    g_press = 0;
    Go(phase);
}

// One step of a click on a widget of the screen a tick. True once the click has been handled to its end.
bool Press(void* widget, const char* what) {
    switch (g_press) {
    case 0:
        switch (PC::AimAtWidget(g_aim, widget)) {
        case PC::Aimed::Wait:
            if (Late()) Invalid(std::string("the pointer never settled on ") + what);
            break;
        case PC::Aimed::NoWindow: Invalid("the game window was not found to click"); break;
        case PC::Aimed::Covered: Invalid(std::string(what) + ": " + PC::kCoveredText); break;
        case PC::Aimed::On: g_press = 1; break;
        }
        return false;
    case 1:
        switch (PC::PostDown(g_aim, widget)) {
        case PC::Pressed::Sent: g_press = 2; break;
        case PC::Pressed::Moved: g_press = 0; break;
        case PC::Pressed::NoWindow: Invalid("the game window was not found to click"); break;
        }
        return false;
    case 2:
        switch (PC::AwaitPress(g_aim, widget, what)) {
        case PC::Landing::Wait: break;
        case PC::Landing::Lost: g_press = 0; break;
        case PC::Landing::GaveUp: Invalid(std::string(what) + ": " + PC::kNeverPressedText); break;
        case PC::Landing::Landed:
            if (!PC::PostUp(g_aim)) Invalid("the click's release could not be posted");
            else g_press = 3;
            break;
        }
        return false;
    default:
        if (!PC::ClickHandled(g_aim)) {
            if (Late()) Invalid(std::string("the click on ") + what + " never left the window's queue");
            return false;
        }
        if (const char* const lost = PC::LostClick(false)) {
            Invalid(std::string(what) + ": " + lost);
            return false;
        }
        PC::Release();
        return true;
    }
}

// The camera's screen, opened by the right button and worked by clicks on its own buttons.
void TickScreen(void* player) {
    if (g_phase == Phase::OpenPress || g_phase == Phase::OpenRelease) {
        const bool press = g_phase == Phase::OpenPress;
        if (!DR::PressInputEvent(player, press ? g_openPress : g_openRelease))
            return Invalid("the right button's input did not run");
        Go(press ? Phase::OpenRelease : Phase::WaitScreen);
        return;
    }
    VC::Screen screen;
    if (!VC::ReadScreen(screen)) return Invalid("the camera's screen does not read");
    switch (g_phase) {
    case Phase::WaitScreen:
        if (screen.open) StartPress(screen.controlsUp ? Phase::PressRecord : Phase::PressTab);
        else if (Late()) Invalid("the right button did not open the camera's screen");
        return;
    case Phase::PressTab:
        if (!screen.open) return Invalid("the camera's screen closed");
        if (Press(screen.controlsTab, "the controls tab")) Go(Phase::WaitControls);
        return;
    case Phase::WaitControls:
        if (screen.controlsUp) StartPress(Phase::PressRecord);
        else if (Late()) Invalid("the controls tab did not turn up its page");
        return;
    default:  // Phase::PressRecord
        if (!screen.open) return Invalid("the camera's screen closed");
        if (Press(screen.recordButton, "the record button")) Go(g_second ? Phase::WaitSecond : Phase::WaitStopped);
        return;
    }
}

// Both counts held: closes the screen as a player does, saves the picture and says PASS.
void TickClose() {
    switch (g_phase) {
    case Phase::EscDown:
        if (!coop::dev::game_window::PostKeyDown(VK_ESCAPE)) return Invalid("Escape could not be posted");
        Go(Phase::EscUp);
        return;
    case Phase::EscUp:
        if (!coop::dev::game_window::PostKeyUp(VK_ESCAPE)) return Invalid("Escape's release could not be posted");
        Go(Phase::WaitClosed);
        return;
    case Phase::Picture:
        if (Clock::now() - g_since < kDrawn) return;
        UE_LOGW("rig: SHOT-READY vidcam-hint -> coop-screenshots/vidcam-hint.png saved=%d",
                harness::screenshot::CaptureNamed(L"vidcam-hint.png") ? 1 : 0);
        Finish(RV::Outcome::Pass, "a recording's start raised one row naming " + g_needle +
                                      ", and a second recording raised no more");
        return;
    default: {  // Phase::WaitClosed
        VC::Screen screen;
        if (VC::ReadScreen(screen) && !screen.open) Go(Phase::Picture);
        else if (Late()) Invalid("Escape did not close the camera's screen");
        return;
    }
    }
}

}  // namespace

void Tick(coop::net::Session* s) {
    const Arm arm = ArmNow();
    if (arm == Arm::Off || g_phase == Phase::Done || !s || !s->running()) return;
    if ((s->role() == coop::net::Role::Host) != (arm == Arm::Host)) return;
    switch (g_phase) {
    case Phase::Armed:
        if (!Ready(*s) || !Prepare()) return;
        if (!coop::dev::drill_hand::TakeIntoHandNow(kItem, kClass))
            return Invalid("the video camera could not be put into the hand");
        UE_LOGI("[VIDCAM-HINT-DRILL] %s: camera in hand, the right button's key is %s", Me(), g_needle.c_str());
        Go(Phase::WaitViewfinder);
        return;
    case Phase::WaitViewfinder: {
        const VC::View v = Shown();
        if (v != VC::View::Viewfinder) {
            if (Late()) Invalid(std::string("with the camera in hand the game's overlay never showed the viewfinder "
                                            "(it reads ") + Name(v) + ")");
            return;
        }
        g_afterRow = HF::NewestSeq();
        g_late = HF::Read().late;
        UE_LOGI("[VIDCAM-HINT-DRILL] %s: the viewfinder shows; left click", Me());
        StartClick();
        return;
    }
    case Phase::Click:
        ClickStep();
        return;
    case Phase::WaitFirst: {
        int rows = 0;
        if (Shown() != VC::View::Recording) {
            if (Late()) Invalid("the left click started no recording");
            return;
        }
        if (!RowsRaised(rows)) {
            if (g_phase != Phase::Done && Late()) Invalid("the hint feed's rows never stopped waiting");
            return;
        }
        if (rows != 1)
            return Finish(RV::Outcome::Fail, "the recording started and " + std::to_string(rows) + " hint rows name " +
                                                 g_needle + " (want 1)");
        UE_LOGI("[VIDCAM-HINT-DRILL] %s: one row names %s; opening the camera's screen", Me(), g_needle.c_str());
        Go(Phase::OpenPress);
        return;
    }
    case Phase::OpenPress:
    case Phase::OpenRelease:
    case Phase::WaitScreen:
    case Phase::PressTab:
    case Phase::WaitControls:
    case Phase::PressRecord: {
        void* const player = coop::players::Registry::Get().Local();
        if (!player) return Invalid("the local player is gone");
        TickScreen(player);
        return;
    }
    case Phase::WaitStopped: {
        const VC::View v = Shown();
        float seconds = 0.f;
        if (v != VC::View::Recording && VC::ReadTakeSeconds(seconds) && seconds == 0.f) {
            UE_LOGI("[VIDCAM-HINT-DRILL] %s: the take is stopped and exported; the record button again", Me());
            g_second = true;
            StartPress(Phase::PressRecord);
        } else if (v == VC::View::Recording && Late()) {
            Invalid("the record button did not stop the recording");
        } else if (Late(kExportBound)) {
            Invalid(std::string("the stopped take's export never ended (the overlay reads ") + Name(v) + ")");
        }
        return;
    }
    case Phase::WaitSecond: {
        int rows = 0;
        if (Shown() != VC::View::Recording) {
            if (Late()) Invalid("the record button's second click started no recording");
            return;
        }
        if (!RowsRaised(rows)) {
            if (g_phase != Phase::Done && Late()) Invalid("the hint feed's rows never stopped waiting");
            return;
        }
        if (rows != 1)
            return Finish(RV::Outcome::Fail, "after a second recording " + std::to_string(rows) + " hint rows name " +
                                                 g_needle + " (want 1)");
        Go(Phase::EscDown);
        return;
    }
    case Phase::EscDown:
    case Phase::EscUp:
    case Phase::WaitClosed:
    case Phase::Picture:
        TickClose();
        return;
    case Phase::Done:
        return;
    }
}

void OnDisconnect() {
    if (g_phase == Phase::Armed || g_phase == Phase::Done) return;  // the pointer may be another drill's
    PC::Release();
    g_phase = Phase::Done;
}

}  // namespace coop::dev::vidcam_hint_drill
