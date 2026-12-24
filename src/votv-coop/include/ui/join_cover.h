// ui/join_cover.h -- the one black cover of a client join, with one panel, from the press of Join to the
// finished world, and over the way back to the menu when a join ends with a world to leave. It is a native
// widget tree shown as ui/native_surface's Cover, so it stands over the menu and over each new world. It is up
// while a join is active (coop::join_progress) or the join asks for it (coop::join_curtain_state). The panel
// says which of five steps the join is in, the numbers where there are numbers, and offers Cancel (button and
// Escape). The host sending its world again to a player already in the game raises it too; there Cancel shows the
// world and keeps the player in the session. At the lift the panel goes and the black fades. Game thread only.

#pragma once

#include <cstdint>

namespace ui::join_cover {

// The panel's first line, by what the join waits for.
enum class Step {
    None,          // no cover
    Connecting,    // reaching the host
    Saving,        // the host is saving its world
    Downloading,   // the world is coming
    Loading,       // the engine is loading it
    Receiving,     // the host's changes are coming
    Leaving,       // the join is over and its world is being left
};
const char* StepName(Step step);   // in the log's words

// Each tick, from the frame tail (harness/pump.h) and from the world boot around its load: raises, writes,
// fades and drops the cover. Returns at once while no cover is up and nothing asks for one.
void Tick();

bool Up();             // the cover is held
Step CurrentStep();    // the line it shows
void* CancelButton();  // the Cancel button while it can be pressed, else null

// How many times Cancel was taken, by the button or by Escape, since the process started.
uint32_t CancelPresses();

// [dev] What the engine says of a standing cover. False, `inViewport` untouched, when none stands or the engine could
// not be asked; else whether the cover's root is on the viewport. Game thread.
bool ReadInViewport(bool& inViewport);

}  // namespace ui::join_cover
