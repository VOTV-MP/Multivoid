// coop/dev/browser_resize_drill.cpp -- see coop/dev/browser_resize_drill.h.

#include "coop/dev/browser_resize_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_cursor.h"
#include "coop/dev/posted_click.h"
#include "coop/session/rig_verdict.h"
#include "ui/multiplayer_menu.h"
#include "ui/native_pointer.h"
#include "ui/native_screen.h"
#include "ui/server_browser_native.h"
#include "ui/server_browser_surface.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/world_identity.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>

namespace coop::dev::browser_resize_drill {
namespace {

namespace RV = coop::rig_verdict;
namespace PC = coop::dev::posted_click;
namespace N  = ui::server_browser_native;
namespace NS = ui::native_screen;
namespace U  = ue_wrap::umg;

constexpr const char* kTag = "browser-resize";
// Every wait of the drill is bounded by this, counted from the step's own start: a step that waits on something that never comes
// ends INVALID and names it.
constexpr uint64_t kBoundMs = 90000;
// The least room, in Slate units, a drag needs on an axis to mean anything.
constexpr float kMinRoomUnits = 60.f;
// The pointer's stops between the press and the release.
constexpr int kSteps = 8;
// The arithmetic's own floor and rounding, in units.
constexpr float kSlackUnits = 4.f;
// How far past the least size the drag back goes, in widget-space pixels.
constexpr long kOvershootPx = 100;
// Menu ticks with the posted button down and no drag begun before the press is judged to have started none: the grip button's
// press event is raised inside the message that carries it, so a tick settles it, and a third leaves no doubt.
constexpr int kPressTicks = 3;

enum class Arm { Off, Green, RedReleased };

Arm WhichArm() {
    static const Arm a = [] {
        const std::string s = coop::config::ResolveEnum(::coop::config_registry::rows::browser_resize_drill);
        if (s == "green") return Arm::Green;
        if (s == "red_released") return Arm::RedReleased;
        return Arm::Off;
    }();
    return a;
}

enum class Step {
    WaitReady, WaitShown, AimGrip, Down, WaitDrag, WaitLetGo, Walk, Follow, WaitEnded, WaitClosed, WaitReopened, Cleanup, Done
};

// Which drag of the run is under way.
enum class Leg { Grow, Back };

const char* StepWaits(Step s) {
    switch (s) {
    case Step::WaitReady:    return "the MULTIPLAYER button to be injected";
    case Step::WaitShown:    return "the browser to show with its grip laid out";
    case Step::AimGrip:      return "the posted pointer to be on the grip";
    case Step::Down:         return "the button-down message to be posted";
    case Step::WaitDrag:     return "the browser to start a drag from the press on the grip";
    case Step::WaitLetGo:    return "the browser to end the drag the button's release cut short";
    case Step::Walk:         return "the posted pointer to reach its next stop";
    case Step::Follow:       return "the window to follow the pointer";
    case Step::WaitEnded:    return "the browser to end the drag and save the size";
    case Step::WaitClosed:   return "the browser to close";
    case Step::WaitReopened: return "the browser to show again with its grip laid out";
    case Step::Cleanup:      return "the drag to end before the rows are put back";
    case Step::Done:         return "nothing";
    }
    return "?";
}

// Game thread only: Tick is called from the menu tick.
Step     g_step = Step::WaitReady;
Leg      g_leg = Leg::Grow;
uint64_t g_stepMs = 0;   // when the current step began
PC::Aim  g_aim;
N::WindowReading g_r0;   // the window as the current drag found it, at the press
long     g_startX = 0, g_startY = 0;   // the pointer at the press, in the screens' own widget space
long     g_dragX = 0, g_dragY = 0;     // the drag the leg plans, in the same space
int      g_stop = 0;                   // the stops of the walk reached
uint32_t g_steps0 = 0;                 // the drag's updates when the last stop was reached
long     g_travelX = 0, g_travelY = 0; // the pointer's travel when the last stop was reached
float    g_roomUx = 0.f, g_roomUy = 0.f;
bool     g_rowsTouched = false;
long     g_origW = 0, g_origH = 0;
int      g_pressTicks = 0;             // the ticks the press has been down with no drag begun
bool     g_down = false;               // the drill's own state: its posted button-down has no button-up yet

void Go(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
}

// The posted button-down and button-up, with the drill's own record of whether the button is down.
bool PostDown() {
    if (!PC::PostDown(g_aim)) return false;
    g_down = true;
    return true;
}

bool PostUp() {
    if (!PC::PostUp(g_aim)) return false;
    g_down = false;
    return true;
}

long SavedW() { return coop::config::ResolveInt(::coop::config_registry::rows::browser_width); }
long SavedH() { return coop::config::ResolveInt(::coop::config_registry::rows::browser_height); }
long MinWl() { return ::coop::config_registry::rows::browser_width.row->defI; }
long MinHl() { return ::coop::config_registry::rows::browser_height.row->defI; }
float MinW() { return static_cast<float>(MinWl()); }
float MinH() { return static_cast<float>(MinHl()); }

void PutRowsBack() {
    if (!g_rowsTouched) return;
    char b[16];
    std::snprintf(b, sizeof(b), "%ld", g_origW);
    if (g_origW == MinWl()) coop::config::ResetValue(::coop::config_registry::rows::browser_width);
    else coop::config::SetValue(::coop::config_registry::rows::browser_width, b);
    std::snprintf(b, sizeof(b), "%ld", g_origH);
    if (g_origH == MinHl()) coop::config::ResetValue(::coop::config_registry::rows::browser_height);
    else coop::config::SetValue(::coop::config_registry::rows::browser_height, b);
    g_rowsTouched = false;
    N::ReloadWindowSize();   // the open window held the drill's last size, which the rows no longer say
    UE_LOGI("browser-resize: rows put back to %ldx%ld", g_origW, g_origH);
}

// Says the verdict at once, then gives the pointer back and puts the rows back: the button may still be down on the grip, in
// which case it is let go and the browser's own end of the drag (which writes the rows) is waited for before the rows go back.
void Finish(RV::Outcome o, const char* what) {
    RV::Say(kTag, o, "%s", what);
    if (g_down) PostUp();
    Go(Step::Cleanup);
}

bool Reading(N::WindowReading& r) { return N::ReadWindow(r); }

bool GripLaidOut() {
    ue_wrap::FVector2D tl{}, sz{};
    void* g = N::GripBox();
    return g && U::WidgetScreenRect(g, tl, sz) && sz.X >= 1.f && sz.Y >= 1.f;
}

// The size the window takes when the pointer has travelled (dx, dy) in widget space from a press made at `r`: twice the travel,
// the window being kept centred, held between the least and the largest.
void Expected(const N::WindowReading& r, long dx, long dy, float& w, float& h) {
    w = std::floor(std::clamp(r.w + 2.f * static_cast<float>(dx) / r.pxPerUnit, MinW(), r.maxW));
    h = std::floor(std::clamp(r.h + 2.f * static_cast<float>(dy) / r.pxPerUnit, MinH(), r.maxH));
}

// The pointer is on the grip: where it is, in the screens' own widget space, and the window as the drag finds it. False when
// either cannot be read yet.
bool BeginWalk() {
    if (!NS::CursorInWidgetSpace(g_startX, g_startY) || !Reading(g_r0)) return false;
    g_stop = 0;
    return true;
}

std::string Sized(float w, float h) {
    char b[64];
    std::snprintf(b, sizeof(b), "%.0fx%.0f", static_cast<double>(w), static_cast<double>(h));
    return b;
}

// Judges the rows against the window the drag ended at. False after saying FAIL.
bool RowsHold(const N::WindowReading& r, const char* leg) {
    if (SavedW() == std::lround(r.w) && SavedH() == std::lround(r.h)) return true;
    char what[160];
    std::snprintf(what, sizeof(what), "%s: the window is %s and browser.width and browser.height hold %ldx%ld", leg,
                  Sized(r.w, r.h).c_str(), SavedW(), SavedH());
    Finish(RV::Outcome::Fail, what);
    return false;
}

}  // namespace

void OnMenuGone() {
    // Before the hold nothing leaks, and the run waits on its own bound; held, no tick will come to give it back.
    if (WhichArm() == Arm::Off || g_step == Step::Done || !ui::native_pointer::Held()) return;
    ui::native_pointer::Release();
    g_down = false;
    PutRowsBack();
    RV::Say(kTag, RV::Outcome::Invalid, "the menu was destroyed while waiting for %s", StepWaits(g_step));
    Go(Step::Done);
}

namespace {

// A world loading under a held pointer: the menu is destroyed with no menu tick to say so, and the pointer would stay held for
// the whole game that follows.
void OnWorldChange() noexcept {
    if (WhichArm() == Arm::Off || g_step == Step::Done || !ui::native_pointer::Held()) return;
    ui::native_pointer::Release();
    g_down = false;
    PutRowsBack();
    RV::Say(kTag, RV::Outcome::Invalid, "the world changed while the drill held the pointer");
    Go(Step::Done);
}

}  // namespace

void Tick(void* menu, bool browserShown) {
    if (WhichArm() == Arm::Off || g_step == Step::Done || !menu) return;
    static const bool listening = ue_wrap::world_identity::AddWorldChangeListener(&OnWorldChange);
    (void)listening;
    if (g_stepMs == 0) g_stepMs = ::GetTickCount64();

    if (g_step != Step::Cleanup && ::GetTickCount64() - g_stepMs > kBoundMs) {
        char what[128];
        std::snprintf(what, sizeof(what), "timed out waiting for %s (step %d)", StepWaits(g_step), static_cast<int>(g_step));
        Finish(RV::Outcome::Invalid, what);
        return;
    }

    N::WindowReading r;
    switch (g_step) {
    case Step::WaitReady:
        // The button is part of the way a player opens the browser, so it must exist before the browser opens.
        if (!coop::multiplayer_menu::IsInjectedInto(menu)) return;
        // The grip is a UButton, which raises its press and release only while Slate reads the held pointer through the
        // drill's cursor.
        coop::dev::drill_cursor::EnsureInstalled();
        if (!coop::dev::drill_cursor::Installed()) {
            Finish(RV::Outcome::Invalid, "the drill cursor is not installed: run with drill_cursor=1");
            return;
        }
        UE_LOGI("browser-resize: arm %d -- opening the browser the way the MULTIPLAYER button does", static_cast<int>(WhichArm()));
        ui::server_browser_surface::Open();
        Go(Step::WaitShown);
        return;

    case Step::WaitShown: {
        if (!browserShown || !GripLaidOut() || !Reading(r)) return;
        g_origW = SavedW();
        g_origH = SavedH();
        g_rowsTouched = true;
        // Half the room the window has to grow on each axis: the window stays centred, so its edge reaches the screen's when the
        // pointer has gone half the difference, and a pointer that goes half of that stays well inside it.
        g_roomUx = (r.maxW - r.w) / 2.f;
        g_roomUy = (r.maxH - r.h) / 2.f;
        g_dragX = std::lround(g_roomUx * r.pxPerUnit / 2.f);
        g_dragY = std::lround(g_roomUy * r.pxPerUnit / 2.f);
        UE_LOGI("browser-resize: window %.0fx%.0f units (largest %.0fx%.0f, %.3f px a unit), rows %ldx%ld, room %.0fx%.0f units, "
                "drag (%ld,%ld) px",
                static_cast<double>(r.w), static_cast<double>(r.h), static_cast<double>(r.maxW), static_cast<double>(r.maxH),
                static_cast<double>(r.pxPerUnit), g_origW, g_origH, static_cast<double>(g_roomUx),
                static_cast<double>(g_roomUy), g_dragX, g_dragY);
        if (g_roomUx < kMinRoomUnits && g_roomUy < kMinRoomUnits) {
            char why[160];
            std::snprintf(why, sizeof(why), "no room to drag: the window is %s units of the largest %s", Sized(r.w, r.h).c_str(),
                          Sized(r.maxW, r.maxH).c_str());
            Finish(RV::Outcome::Invalid, why);
            return;
        }
        PC::Forget(g_aim);
        Go(Step::AimGrip);
        return;
    }

    case Step::AimGrip:
        switch (PC::AimAtWidget(g_aim, N::GripBox())) {
        case PC::Aimed::Wait:     return;
        case PC::Aimed::NoWindow: Finish(RV::Outcome::Invalid, "the game window was not found to post to"); return;
        case PC::Aimed::On:
            if (BeginWalk()) Go(Step::Down);
            return;
        }
        return;

    case Step::Down:
        if (!PostDown()) {
            Finish(RV::Outcome::Invalid, "the game window was not found to post to");
            return;
        }
        g_pressTicks = 0;
        Go(Step::WaitDrag);
        return;

    case Step::WaitDrag:
        // The grip button's press starts the drag inside the message that carries the press, once that message is delivered.
        // A press the browser has had its ticks to handle and that started no drag is the feature failing, and is said now:
        // the bound below is for a message that never arrives.
        if (!Reading(r) || !r.dragging) {
            if (g_down && ++g_pressTicks >= kPressTicks)
                Finish(RV::Outcome::Fail, "the press on the grip started no drag");
            return;
        }
        if (WhichArm() == Arm::RedReleased && g_leg == Leg::Grow) {
            // The red arm: the press ends before the pointer moves.
            if (!PostUp()) {
                Finish(RV::Outcome::Invalid, "the game window was not found to post to");
                return;
            }
            Go(Step::WaitLetGo);
            return;
        }
        Go(Step::Walk);
        return;

    case Step::WaitLetGo:
        if (!Reading(r) || r.dragging) return;
        Go(Step::Walk);
        return;

    case Step::Walk: {
        // Stop by stop, each confirmed by the screens' own read of the pointer, so the travel the window is judged against is
        // the one the browser saw.
        if (g_stop < kSteps) {
            const long tx = g_startX + g_dragX * (g_stop + 1) / kSteps;
            const long ty = g_startY + g_dragY * (g_stop + 1) / kSteps;
            switch (PC::AimAtPoint(g_aim, static_cast<float>(tx), static_cast<float>(ty))) {
            case PC::Aimed::Wait:     return;
            case PC::Aimed::NoWindow: Finish(RV::Outcome::Invalid, "the game window was not found to post to"); return;
            case PC::Aimed::On:       ++g_stop; return;
            }
            return;
        }
        long ex = 0, ey = 0;
        if (!NS::CursorInWidgetSpace(ex, ey) || !Reading(r)) return;
        g_travelX = ex - g_startX;
        g_travelY = ey - g_startY;
        g_steps0 = r.dragSteps;
        UE_LOGI("browser-resize: pointer travelled (%ld,%ld) of the (%ld,%ld) planned", g_travelX, g_travelY, g_dragX, g_dragY);
        Go(Step::Follow);
        return;
    }

    case Step::Follow: {
        if (!Reading(r)) return;
        // A drag under way is read once more with the pointer where it ended, so the window is final: one update after the last
        // stop. With no drag (the red arm's, or one that ended on its own) nothing more will change the window.
        if (r.dragging && r.dragSteps == g_steps0) return;
        float wantW = 0.f, wantH = 0.f;
        Expected(g_r0, g_travelX, g_travelY, wantW, wantH);
        char detail[160];
        if (g_leg == Leg::Grow) {
            const bool grewW = g_roomUx < kMinRoomUnits || r.w > g_r0.w;
            const bool grewH = g_roomUy < kMinRoomUnits || r.h > g_r0.h;
            if (!grewW || !grewH) {
                std::snprintf(detail, sizeof(detail), "the window did not grow: %s, it was %s", Sized(r.w, r.h).c_str(),
                              Sized(g_r0.w, g_r0.h).c_str());
                Finish(RV::Outcome::Fail, detail);
                return;
            }
        }
        if (std::fabs(r.w - wantW) > kSlackUnits || std::fabs(r.h - wantH) > kSlackUnits) {
            std::snprintf(detail, sizeof(detail), "%s: the window is %s and twice the pointer's travel gives %s",
                          g_leg == Leg::Grow ? "grow" : "drag back", Sized(r.w, r.h).c_str(), Sized(wantW, wantH).c_str());
            Finish(RV::Outcome::Fail, detail);
            return;
        }
        UE_LOGI("browser-resize: %s ok -- the window is %s, twice the pointer's travel gives %s",
                g_leg == Leg::Grow ? "grow" : "drag back", Sized(r.w, r.h).c_str(), Sized(wantW, wantH).c_str());
        if (!PostUp()) {
            Finish(RV::Outcome::Invalid, "the game window was not found to post to");
            return;
        }
        Go(Step::WaitEnded);
        return;
    }

    case Step::WaitEnded: {
        // The browser saves the size in the grip's release event: once the drag is over the rows hold what it left.
        if (!Reading(r) || r.dragging) return;
        if (!RowsHold(r, g_leg == Leg::Grow ? "grow" : "drag back")) return;
        if (g_leg == Leg::Back) {
            if (std::fabs(r.w - MinW()) >= 1.f || std::fabs(r.h - MinH()) >= 1.f) {
                char what[160];
                std::snprintf(what, sizeof(what), "dragged past the least size the window is %s, not %s", Sized(r.w, r.h).c_str(),
                              Sized(MinW(), MinH()).c_str());
                Finish(RV::Outcome::Fail, what);
                return;
            }
            Finish(RV::Outcome::Pass, "grew, saved, reopened at the saved size, clamped at the least");
            return;
        }
        UE_LOGI("browser-resize: rows hold %ldx%ld -- closing and reopening the browser", SavedW(), SavedH());
        N::CloseNow();
        Go(Step::WaitClosed);
        return;
    }

    case Step::WaitClosed:
        if (browserShown) {
            // A hide held for want of a read of the switcher is asked again.
            N::CloseNow();
            return;
        }
        ui::server_browser_surface::Open();
        Go(Step::WaitReopened);
        return;

    case Step::WaitReopened: {
        if (!browserShown || !GripLaidOut() || !Reading(r)) return;
        if (std::fabs(r.w - static_cast<float>(SavedW())) >= 1.f || std::fabs(r.h - static_cast<float>(SavedH())) >= 1.f) {
            char what[160];
            std::snprintf(what, sizeof(what), "the reopened browser is %s and the rows hold %ldx%ld", Sized(r.w, r.h).c_str(),
                          SavedW(), SavedH());
            Finish(RV::Outcome::Fail, what);
            return;
        }
        UE_LOGI("browser-resize: reopened at %s, the saved size", Sized(r.w, r.h).c_str());
        // The drag back: past the least size, by the distance the corner has to travel to reach it and a margin.
        g_leg = Leg::Back;
        g_dragX = -std::lround((r.w - MinW()) / 2.f * r.pxPerUnit) - kOvershootPx;
        g_dragY = -std::lround((r.h - MinH()) / 2.f * r.pxPerUnit) - kOvershootPx;
        PC::Forget(g_aim);
        Go(Step::AimGrip);
        return;
    }

    case Step::Cleanup:
        // The verdict is said. The button let go, the browser's end of the drag (which writes the rows) comes first; then the
        // rows go back and the pointer is the OS's again.
        if (Reading(r) && r.dragging) return;
        PutRowsBack();
        ui::native_pointer::Release();
        Go(Step::Done);
        return;

    case Step::Done:
        return;
    }
}

}  // namespace coop::dev::browser_resize_drill
