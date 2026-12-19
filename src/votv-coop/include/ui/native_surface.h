// ui/native_surface.h -- the ONE owner of "a native widget tree shown over the menu or over gameplay": a root widget put on
// the viewport (not a page of the menu's switcher), pinned for as long as it can show, with the input a modal needs and
// the release every such surface owes the level travel.
//
// What a surface owner does: build its tree (reflection, ui/native_screen's kit or its own), hand the root to Show, and
// call Hide when it is done. What this file does:
//   Show   pins the root (ue_wrap::GcPin: the viewport holds only the Slate tree, nothing the collector reads), puts it on
//          the viewport and, for a Modal when no menu owns the player's input (the world in play, no pause menu), sets
//          the input mode UI-only with the root focused and the mouse cursor shown. Over the menu it leaves the input mode
//          alone: the menu already owns it.
//   Hide   takes the root off the viewport if it is still live, gives back exactly what Show changed (game-only input,
//          cursor off), and releases the pin. Idempotent.
//   Release rule: every surface on the viewport is hidden and unpinned at a level travel (world_identity's change edge) and
//          when the game's menu widget goes (class_ready's gone edge of ui_menu_C): the pin lives only while the surface
//          can show. The owner is told through Callbacks::onReleased and decides whether to build again.
//   Keys   a Modal with an onKey handler takes Escape and Enter: native_keys consumes the key-down while the surface is up
//          and this file posts it to the game thread, an event and not a poll. With no such surface nothing changes.
//   Order  one Modal is on the viewport at a time; a second Show of a Modal waits and shows when the first hides. A Show
//          before any viewport exists waits too, and shows at the next edge.
//
// The hosts that move onto it: the "Host this game" window of the menu (its own viewport code retires into Show/Hide) and
// ui/native_dialog. Game thread only (asserted), except where a function says otherwise.

#pragma once

#include "ui/native_keys.h"

#include <cstdint>

namespace ui::native_surface {

// Above every other native surface of ours (the pickers and windows sit at 1000).
inline constexpr int kZDialog = 2000;

enum class Input : uint8_t {
    None,   // the surface takes no input mode of its own
    Modal,  // it owns the keyboard and the cursor while it shows
};

// The two keys a Modal takes: Escape (Back) and Enter (Confirm).
using Key = ui::native_keys::ModalKey;

// Runs on the game thread when a Modal surface that is on the viewport takes its key.
using KeyHandler = void (*)(Key key);
// Runs on the game thread after a shown surface was released by a level travel or by the menu going, never after Hide.
using ReleasedFn = void (*)();

struct Callbacks {
    KeyHandler onKey = nullptr;
    ReleasedFn onReleased = nullptr;
};

struct Handle {
    uint32_t id = 0;
    bool valid() const { return id != 0; }
};

// Takes `rootWidget` (a UUserWidget the caller built, outer: the game instance) under this file's pin. An invalid handle
// when the root is null or cannot be pinned. The surface shows now or, for a Modal behind another or with no viewport
// yet, when its turn comes.
Handle Show(void* rootWidget, int zOrder, Input input, Callbacks callbacks = {});

// Takes the surface off, restores what Show changed, unpins. Safe for an invalid, stale or already hidden handle.
void Hide(Handle handle);

// The surface is on the viewport now / is held but not on it yet.
bool IsShown(Handle handle);
bool IsWaiting(Handle handle);

// Surfaces held (shown or waiting), for a drill that asks "no surface stays pinned".
int HeldCount();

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
