// coop/dev/host_window_drill_read.h -- what the hosting window's drill reads of the screen before and after it presses: the
// private half of coop/dev/host_window_drill (co-located, not in include/), split from it for size. These are readers: they
// hold no drill state, post nothing and say no verdict; the drill keeps the steps, the presses and the verdicts. Game thread.

#pragma once

#include <cstdint>
#include <string>

namespace coop::dev::host_window_drill::read {

// Whether `widget` has been laid out with a real size: a rect of at least one pixel each way.
bool LaidOut(void* widget);

// The first listed save whose file stores a screenshot, read the way the window reads it: the file's own answer decides what
// the window must show, and the size its header names is what the preview image must come to hold. Each file is read once,
// before any click, and the first hit ends the walk (a dev drill: the read is a whole save file per row).
struct PreviewPick {
    std::wstring slot;
    int32_t      w = 0, h = 0;
};
// The row of that save and its screenshot, or -1 when no listed save stores one.
int PickSaveWithPreview(PreviewPick& out);

// What the scroll step sees of the row and the list, the four things that say why a row does or does not come into
// view: the list's own offset and its end (the scrollable travel, the box's last arranged extent), the row's rect against
// the list's (the last PAINTED geometry: a row that was never inside the view has none, a zero rect), and whether each
// was laid out at all.
struct ScrollSeen {
    float offset = 0.f, end = 0.f;
    float rowTop = 0.f, rowBottom = 0.f, viewTop = 0.f, viewBottom = 0.f;
    bool  rowLaidOut = false, listLaidOut = false, inView = false;
};
ScrollSeen SeeScroll(void* row, void* list);

// One line each time the state of the step changes (the row or the list laid out, the row in view, the first step taken
// (`asked`), the travel read), not on every step of the scroll, so a run that fails to scroll says why.
void LogScrollChange(const ScrollSeen& s, bool asked);

// The first backup row of the chosen save, or -1: the rows are the game's folder order, the main save's own among them.
int FirstBackupRow(std::wstring& slot);

}  // namespace coop::dev::host_window_drill::read
