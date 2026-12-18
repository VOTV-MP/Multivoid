// coop/dev/native_click_probe_aim.h -- WHERE DOES A POSTED CLICK LAND, GIVEN WHERE SLATE SAYS A WIDGET IS?
// The click probe's `aim` arm. A drill aims a posted click by reading the pointer back through
// SlateBlueprintLibrary.ScreenToWidgetAbsolute and correcting until the widget's rect (LocalToAbsolute) holds it. This arm
// logs the mapping's inputs once (the window's client rect, the game viewport's size and UI scale, the viewport widget's
// cached geometry) and the current mapping at three client points, where `identity` reads yes when abs minus the client
// origin equals the client point at all three. It then puts one 16x16 button at its natural place in the browser window's
// column, aims at it as every drill does (posted_click::AimAtWidget) and posts one press and release: `clicked` is 1 when
// Slate completed the click on the button. A point whose hover Slate did not raise is not clicked (a miss would press
// whatever sits under it, in the live browser) and reads as no click. DEV-ONLY, WRITES (a widget added to the live window,
// messages posted into it); run by the click probe. Game thread only.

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

// "identity=<yes|no>, clicked=<0|1>", or "INVALID" when the arm did not reach the end.
void Summary(char* out, size_t size);

}  // namespace coop::dev::native_click_probe_aim
