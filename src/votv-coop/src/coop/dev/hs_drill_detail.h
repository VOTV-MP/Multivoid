// coop/dev/hs_drill_detail.h -- what hs_drill.cpp (the walk) shares with hs_drill_read.cpp (the reads, the callbacks and the log
// lines), hs_drill_host.cpp (the host walk's verdict) and hs_drill_newsave.cpp (the new-save arm). Private to the probe.

#pragma once

#include "coop/session/host_intent.h"

#include <cstdint>
#include <optional>
#include <string>

namespace coop::dev::hs_drill::detail {

// Registers, once the script gate is installed: the POST callback on lib_C::loadLevel, the class_ready group that puts a
// post-observer on ui_saveSlots_C::Construct as soon as the class is loaded, and the world-change listener. False when the gate
// refused the loadLevel watch (logged); true again on later calls.
bool InstallWatches();

// One line of the game's own state around a Play: GameInstance.save_gameInst (pointer), slotName and loadObjects, and the
// visibility of the slot screen's CanvasPanel_48 (the Launch-anyways panel). `when` names the moment.
void LogState(const char* when, void* saveScreen);

// The slot screen's widgets by their real geometry (M2): the parent chain of `playButton` and of the save list, then the named
// canvases, each with its slot's offsets and anchors when it is a canvas slot, and the Construct count.
void LogSlotScreen(void* saveScreen, void* playButton);

// What may cover `target` at its centre: the target's visibility chain, then the live widgets that read Visible, hold that point in
// their cached rect and are not the target, its ancestors or its descendants, smallest first, each with its owning screen. A
// scan of every live widget: said once a second at most, while a press waits on a covered target. `what` names the target.
void LogCover(const char* what, void* target);

// What the game's mode choice says about its own lock. The Story button starts disabled and the game enables it when the main save
// lists the achievement `tutorial09`; storyKnown is false when the button could not be read.
struct ModeLock {
    bool storyKnown = false;
    bool storyEnabled = false;
    bool achievementsRead = false;
    bool tutorial09 = false;
};

// The lock, read quietly (the poll while the game applies it).
ModeLock ReadModeLock(void* menu);

// The lock once, said: each mode button's enabled flag and visibility, the label TextBlock_2 of the mode screen with its text, and
// the achievements the main save lists (name and completed flag). Returns the same as ReadModeLock.
ModeLock LogModeLock(void* menu);

// The game's own main-menu test, read where the probe stands: the level name, the world kind, the generation.
void LogLevel(const char* when);

// The script gate's matched-body counter (M7), the one figure the gate counts always (the per-call counter runs only while the
// perf probe asks it to, so it is not read here): Begin takes the baseline when the drill starts; Log says the watched bodies
// that ran since then and since the Play call, with the milliseconds. The world's Gameplay edge, which is where the host intent
// is consumed, is logged by the drill itself (InstallWatches), so the arm-to-consume figure is read at the consume.
void GateBegin(uint64_t nowMs);
void GateLog(const char* when, uint64_t nowMs);

// The one bound-event stub of `owner`'s class whose name starts with `prefix` and holds `needle` (ue_wrap::engine::
// FindBoundEventStub, which the product's Play call uses too), the stub's name in `out`; `label` names it in the log. False, with
// `why`, when none or more than one matches.
bool FindStub(void* owner, const wchar_t* prefix, const wchar_t* needle, const char* label, std::wstring& out, std::wstring& why);

// How an arm that has its own tick (the new-save arm) answers the walk each frame: still going, or its verdict with the reason.
// An INVALID is an arm that could not take its own steps; a FAIL is a decided answer of the product.
enum class ArmEnd { Going, Pass, Fail, Invalid };
struct ArmResult {
    ArmEnd      end = ArmEnd::Going;
    std::string reason;
};

// The arms' rows, each read once per process. HostMode: after the slot row the walk presses the product's host bar and the window's
// Host, and the verdict is the intent's end (without it the Play is the game's plain one). SpRed: the plain-Play red arms an intent
// before the game's plain Play, as if the product left one standing. ForcedDrop: the intent's Play returns without loading, so the
// witness drops it, as the verdict expects. ExpectFallback: the dead-master arm. VersionBack: the Launch-anyways panel's Back.
// Rehost: hosted, back to the menu through the pause menu's Menu, hosted again. PortRowArm: the line under the window's
// answers is read as they change, and the hosted session's open port against it.
bool PortRowArm();
bool HostMode();
bool SpRed();
bool ForcedDrop();
bool ExpectFallback();
bool RelayArm();   // the dead-master arm under net.ice=relay: the start is refused, nothing hosts and no announce is kept
bool VersionBack();
bool Rehost();

// The screens' reads. SwitcherIndex: a WidgetSwitcher's active index (-1 unread); ActiveIndex: the menu's `switcher_widgets` index.
// FindRow: the slot screen's row for `slot` from its allSaveSlots, `listed` collecting the names the list holds. NoticeOpen: whether
// the game's save notice (canvas_saveMessage of the slot screen) stands; nullopt when it cannot be read.
int SwitcherIndex(void* switcher);
int ActiveIndex(void* menu);
void* FindRow(void* screen, const std::wstring& slot, std::wstring& listed);
std::optional<bool> NoticeOpen(void* menu);

// The host walk's verdict (hs_drill_host.cpp). `HostWalk` is what it keeps between ticks. HostTick answers each tick of the wait after
// the window's Host: Wait, or an end the walk acts on (Pass, Fail, Invalid: the verdict; Plain: the intent dropped as the arm expects,
// so the walk plays a slot plain; Return: a round is hosted and the rehost arm leaves for the menu). `waitedSinceMs` is when the wait
// began, for the bound that ends INVALID only. HostStartFailed: a start was refused, failed or discarded (host_notice said a failure),
// with its text. HostBegin: counts `rig: READY hosting` from here.
struct HostWalk {
    unsigned round = 1;           // the hosting round (hs_drill_rehost makes two)
    unsigned consumeChecked = 0;  // the consumes whose gate hold was read
    bool     backPressed = false; // the version panel's Back was pressed
};
enum class HostEnd { Wait, Pass, Fail, Invalid, Plain, Return };
struct HostVerdict {
    HostEnd     end = HostEnd::Wait;
    std::string reason;
};
void HostBegin();
bool HostStartFailed(std::string& text);

// A failed notice that is a verdict by itself, asked at every tick of the walk: the play-alone notice in any arm but the one that
// expects it, and, with `beforeArm`, a start the window's Host had refused before anything armed. The FAIL's reason, or empty.
std::string NoticeFail(bool beforeArm);
HostVerdict HostTick(HostWalk& walk, const coop::host_intent::Tally& tally, uint64_t frame, uint64_t nowMs, uint64_t waitedSinceMs);

// The host window's key steps (hs_drill_window.cpp), run once with the window open before the Host press: a posted Enter and a
// posted Escape in the name box leave the box, keep its text and the window, and host nothing; an Escape with no box focused closes
// the window and does not reach the game's menu (a count of the menu's ui_menu_C::OnKeyDown calls with Escape; the main menu's save
// page answers Escape with nothing, so the count is what is read). With the menu's keyboard give-back skipped once (ui/native_surface's
// drill seam) a posted Escape must not reach the menu (the control); the walk presses the bar again (Press), Escape leaves the name
// box, Escape closes the window with the give-back made, and one more Escape must reach the menu exactly once; the bar is pressed
// a last time and the window opened again reads the answers it first opened with; with PortRowArm the line under
// the answers is then read as they change. Going: asked again next tick. Press: the window is closed and the walk presses the bar again. Done: on to the Host press. Fail is a decided answer of the product, Invalid a step
// that could not be taken. `WindowDone` is true once Done was said. InstallKeyWatch registers the count's observer (drill on only).
// SurfaceHeld: whether ui/native_surface holds more surfaces than the other owners held (`before`) when the Host window first stood; the walk asks after the travel, when the window's own
// must be gone.
enum class WindowEnd { Going, Done, Press, Fail, Invalid };
struct WindowVerdict {
    WindowEnd   end = WindowEnd::Going;
    std::string reason;
};
bool WindowStarted();
bool WindowDone();
WindowVerdict WindowTick(void* menu);
void InstallKeyWatch();
bool SurfaceHeld(int& held, int& before);

// The leg over the window's two drop-downs (hs_drill_rows.cpp, the row hs_drill_rows), in place of the key steps above when its row
// is on: WindowTick hands each tick to RowsTick, with the same ends. RowsHostHolds: asked once the session is hosting, whether Host
// wrote the picked limit and connection type and the session runs with them; `why` says what does not.
bool RowsArm();
WindowVerdict RowsTick();
// RowsPutBack: at the walk's end, the stored limit and connection type the leg began with go back into the settings file.
bool RowsHostHolds(std::string& why);
void RowsPutBack();

// The busy-port arm (hs_drill_port_busy.cpp). PortBusyArm: its row. PortBusyHold: at the walk's start, binds a plain IPv4 UDP
// socket on net.port and keeps it for the process's life; false with `why` when the run cannot measure with it. PortBusyTick:
// asked each tick from the walk's turn to the window's Host: Going until the status line says a refusal, then Pass when it names
// the held port and Fail when it does not. A refusal that never comes is the host walk's to judge.
bool PortBusyArm();
bool PortBusyHold(std::string& why);
ArmResult PortBusyTick();

// The new-save arm (hs_drill_newsave, hs_drill_newsave_red): whether it is on, and its one tick, asked with the main menu once the
// walk stands on the slot screen after Story. Its cleanup (the stale files, the save it made) runs at every end.
bool NewSaveOn();
ArmResult NewSaveTick(void* menu);

// The probe's frame count, told at every tick, so a world change the identity reports from inside its refresh is dated by it.
void NoteFrame(uint64_t frame);

// The Play call was made at `frame`, `nowMs`: the world watch starts from here.
void NotePlay(uint64_t frame, uint64_t nowMs);

// Asked once per frame after the Play call: logs each kind the world reads as it changes and a heartbeat each 2 s; true, with
// a summary, once the kind reads Gameplay in a world that changed after the Play.
bool WatchWorld(uint64_t frame, uint64_t nowMs, std::string& summary);

unsigned Constructs();
unsigned LoadLevels();

// A widget pointer in the log's shape and a visibility byte as its word.
const char* VisWord(int vis);

}  // namespace coop::dev::hs_drill::detail
