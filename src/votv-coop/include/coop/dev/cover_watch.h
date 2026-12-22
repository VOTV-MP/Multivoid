// coop/dev/cover_watch.h -- [dev] counts the frames the game presents with no join cover standing, for the drills that
// judge the cover. A frame is counted as uncovered when ui::native_surface::CoverStands() is false as it is presented.
// That is our own flag, so a drill also calls CheckViewport at each of its ticks: a cover that stands by the flag while
// the engine says its root is not on the viewport counts as uncovered too. The count runs from Start until Stop. One
// drill uses it in a run. A window that presents nothing counts nothing, so a drill reads `presents` before it judges.

#pragma once

#include <cstdint>

namespace coop::dev::cover_watch {

struct Count {
    uint32_t presents = 0;           // frames presented while counting
    uint32_t uncovered = 0;          // of them, with no cover standing; plus the ticks of `offViewport`
    uint32_t offViewport = 0;        // drill ticks that found a standing cover off the viewport
    uint32_t firstUncovered = 0;     // which counted frame was the first of those
    bool     firstAfterWorld = false;// a new world had come up by then
    uint32_t worlds = 0;             // new worlds that came up while counting
};

// Count from now, from zero. `endAtMenu` stops the count as the next menu world is first read, where a cover over a
// way out has done its work. Game thread.
void Start(bool endAtMenu);
void Stop();

// Every presented frame, from coop::dev::worldless_frames. Render thread; one relaxed load while not counting.
void NotePresent();

// Asks the engine about the standing cover, while counting. From a drill's tick. Game thread.
void CheckViewport();

// Any thread.
Count Read();

}  // namespace coop::dev::cover_watch
