// ui/native_surface.h -- the ONE owner of "a native widget tree shown over the menu or over gameplay": a root widget put on
// the viewport (not a page of the menu's switcher), pinned for as long as it can show, with the input a modal needs and
// the release every such surface owes the level travel. An owner builds its tree, hands the root to Show, calls Hide when
// it is done; its owners are ui/native_dialog, ui/join_cover and the menu's "Host this game" window
// (ui/host_session_settings). What a Modal restores: the input mode it took over the world, and the keyboard focus of the
// game's menu, which a click in our window moves to the viewport, so the menu's own key handler (the pause menu's and the
// Settings, Help, Credits, Achievements and Stats pages' Escape) hears nothing until it is given back. Hide gives the mode
// back, the last Hide the focus; a release gives nothing. Game thread only (asserted), except where a function says otherwise.

#pragma once

#include "ui/native_keys.h"

#include <cstdint>

namespace ui::native_surface {

// Above every other native surface of ours (the pickers and windows sit at 1000).
inline constexpr int kZDialog = 2000;
// The join's cover: over the windows, under the dialogs.
inline constexpr int kZCover = 1500;

enum class Input : uint8_t {
    None,   // the surface takes no input mode of its own
    Modal,  // it owns the keyboard and the cursor while it shows
    Cover,  // as Modal, and it outlasts a level travel (see below)
};

// The keys a Modal takes: Escape (Back) and Enter (Confirm), and with Callbacks::navKeys the list's.
using Key = ui::native_keys::ModalKey;

// Runs on the game thread when a Modal or Cover surface that is on the viewport takes its key.
using KeyHandler = void (*)(Key key);
// Runs on the game thread after a surface was released by a level travel or by the menu going, taken off for a waiting one
// (Callbacks::yields), or dropped because a waiting one was refused on the viewport; never after Hide, and never for the
// Show call that returned an invalid handle.
using ReleasedFn = void (*)();
// A Cover's builder for a new world: a new root widget, or null for no cover in that world. It runs inside the world-change
// edge, so it must not call Show or Hide.
using RebuildFn = void* (*)();

struct Callbacks {
    KeyHandler onKey = nullptr;
    ReleasedFn onReleased = nullptr;
    bool navKeys = false;          // a Modal with onKey also takes the list's keys and hears the caret's (ui/native_keys)
    bool yields = false;           // a shown Modal that gives way: a waiting Modal takes it off and shows in its place
    uint8_t rootVisibility = 0;    // the root's ESlateVisibility on the viewport; 0 = Visible, which takes the clicks
    RebuildFn onWorld = nullptr;   // a Cover only
    // Asked at each Enter a Modal with onKey would take: true leaves it to Slate, for a box of several lines that holds the
    // keyboard. Null: every Enter is taken. Runs inside the window procedure, on the game thread.
    ui::native_keys::EnterPasses enterPasses = nullptr;
};

struct Handle {
    uint32_t id = 0;
    bool valid() const { return id != 0; }
};

// Takes `rootWidget` (a UUserWidget the caller built, outer: the game instance) under this file's pin: pins it
// (ue_wrap::GcPin, since the viewport holds only the Slate tree and nothing the collector reads), puts it on the viewport
// and, for a Modal when no menu owns the player's input (the world in play, no pause menu, no open interface), sets the
// input mode UI-only with the root focused and the cursor shown. Over the menu, and over an interface of the game that is
// open (the in-game computer), the input mode and the cursor are left alone: the owner of the input already has them, and
// Hide gives back no mode; the last Hide gives the menu's keyboard focus back when the menu held it and is still on the screen.
// An invalid handle when the root is null, cannot be pinned, or the engine refused it on the viewport right away. A Modal
// behind another that does not yield, and any Show before a viewport exists, waits and shows when its turn comes (a Cover
// waits for a world only, and takes a Modal that yields off first); if the engine refuses it then, the surface is dropped
// and its onReleased runs.
Handle Show(void* rootWidget, int zOrder, Input input, Callbacks callbacks = {});

// Takes the surface off the viewport if it is still live, gives back what Show changed (game-only input, cursor off) and, for
// the last Modal or Cover, the menu's keyboard focus (see the file head), and unpins. The input mode is not given back while a
// menu or the game's interface owns the input by then (a pause menu that opened over the surface): its mode stays. Safe for
// an invalid, stale or already hidden handle. Hiding a Modal that was shown also takes the rest of the double click that
// closed it, so its second press lands on nothing beneath (ui/native_keys, ModalClosed); a surface that dies with its
// level does not.
void Hide(Handle handle);

// The release rule: every surface on the viewport except a Cover is hidden and unpinned at a level travel (world_identity's
// change edge) and when the game's menu widget goes (class_ready's gone edge of ui_menu_C), since the pin lives only while
// the surface can show; Callbacks::onReleased tells the owner, who decides whether to build again.
//
// A Cover stays. At a world edge that has a world, Callbacks::onWorld builds its tree again and the new root goes on the
// viewport inside the edge, so no frame of the new world is shown without it; at an edge with no world it waits. One that
// gets no tree there, or whose tree cannot be pinned or shown, is dropped and its onReleased runs. It takes
// the input in a world by CoverTick, opens no dialog's turn, and keys go to a Modal above it, else to the Cover.
//
// Keys: a Modal or Cover with an onKey handler takes Escape and Enter, and a Modal with navKeys the list's keys. native_keys
// consumes the key-down and the sink posts it to the game thread, an event and not a poll; with no such surface nothing
// changes. An Enter that a Modal's enterPasses lets through is not taken.

// The surface is on the viewport now; how many Modal surfaces are held (shown or waiting). For a drill about dialogs and
// windows: "no surface stays pinned".
bool IsShown(Handle handle);
int ModalCount();

// A Modal surface is on the viewport now, whoever owns it: a hotkey that would open another asks first. Game thread, which
// the window procedure runs on.
bool ModalShown();
// A Cover stands over the current world: from a successful AddToViewport to the next world edge or Hide. Any thread.
bool CoverStands();

// Gives a Cover the input mode and the cursor in a world with no menu up, and takes them back when they were changed under
// it: the game sets its own input mode as its world begins play, with no event, so this reads the local controller and its
// cursor flag each call. The Cover's owner calls it each tick while its cover is up.
void CoverTick();

// A viewport exists to show on: a live world and a viewport size.
bool ViewportReady();

// Called on the game thread after the surfaces were released or a viewport may have come up (a world edge, the menu
// class listed): an owner that queues its own work for a surface retries here. Registering one twice is one entry.
using ReadyFn = void (*)();
void AddReadyListener(ReadyFn fn);

// Queues the registration of the world-change and menu-class watches (and, once the menu is up, the brush selftest) on the
// game thread. Any thread, idempotent; the harness calls it at boot so the selftest runs on every launch, and every Show
// makes the same registration itself.
void Init();

}  // namespace ui::native_surface
