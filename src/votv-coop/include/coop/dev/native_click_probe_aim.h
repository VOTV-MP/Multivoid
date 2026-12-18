// coop/dev/native_click_probe_aim.h -- WHERE DOES A POSTED CLICK LAND, GIVEN WHERE SLATE SAYS A WIDGET IS?
// The click probe's `aim` arm. A drill aims a posted click by reading the pointer back through
// SlateBlueprintLibrary.ScreenToWidgetAbsolute and correcting until the widget's rect (LocalToAbsolute) holds it; on a small
// rig window that aim was seen to land at the edge of a 15 px button and miss. This arm measures the mapping instead of
// guessing it. It logs the mapping's inputs once (the window's client rect, the game viewport's size and UI scale, the
// viewport widget's cached geometry), then puts one 16x16 button at nine places over the browser window's column and, at each,
// posts a press and release at three client points and counts which ones Slate completes as a click on the button:
//   current  the aim every drill uses (posted_click::AimAtWidget, until the readback is inside the rect);
//   B        the rect's centre mapped to client pixels by the viewport widget's own rect and the client size;
//   C        the rect's centre through SlateBlueprintLibrary.AbsoluteToViewport, scaled from viewport to client pixels.
// A point whose hover Slate did not raise is not clicked (a miss would press whatever sits under it, in the live browser) and
// reads as no click. DEV-ONLY, WRITES (a widget added to the live window, messages posted into it); run by the click probe.
// Game thread only.

#pragma once

#include <cstddef>

namespace coop::dev::native_click_probe_aim {

enum class Result { Running, Done, Abandoned, Invalid };

// Builds the button inside `panel` and starts the measure. False, with `why`, when a step refused.
bool Begin(void* panel, const char** why);

// One step per tick of the panel's owner, with the panel the arm was begun in (null when the screen is closed). Abandoned
// when it is not that panel any more; Invalid (see Why) when the instrument could not do its work.
Result Tick(void* panel);
const char* Why();

// Takes the widget out of the panel and releases what the arm bound. Safe to call at any time, and twice.
void End();

// The panel's screen is gone or rebuilt: only what we own is let go, nothing is written to the dead tree.
void Forget();

// "<current>/<B>/<C> of 9": how many of the nine places each point completed a click on the button ("n/a" for one that could not
// be computed), or `INVALID (<k> of 9 places)` when the arm did not reach the end.
void Summary(char* out, size_t size);

}  // namespace coop::dev::native_click_probe_aim
