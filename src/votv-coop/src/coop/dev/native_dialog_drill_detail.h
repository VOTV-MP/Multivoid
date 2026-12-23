// coop/dev/native_dialog_drill_detail.h -- what native_dialog_drill.cpp (the dialogs, the world and the walk) shares with
// native_dialog_drill_offer.cpp (the content offer's legs) and native_dialog_drill_reopen.cpp (the offer opened again). Private
// to the drill.

#pragma once

#include "coop/session/rig_verdict.h"
#include "ui/native_dialog.h"

#include <cstdint>
#include <functional>

namespace coop::dev::native_dialog_drill::detail {

// Every wait of the drill ends INVALID at its bound, naming what it waited for; a verdict is never decided by a bound.
inline constexpr uint64_t kBoundMs = 120000;
inline constexpr const char* kMovedText = "the world changed under the drill";

enum class How { Click, Esc, Enter };

// Runs `f` on the game thread and returns what it answered.
bool Q(const std::function<bool()>& f);

// One verdict line, printf-style; false so a step can `return Say(...)`.
bool Say(coop::rig_verdict::Outcome outcome, const char* fmt, ...);

// Game thread: the world changed under the drill. WorldMoved asks it from the drill's thread.
bool MovedNow();
bool WorldMoved();

// Waits until `cond` (asked on the game thread) holds; INVALID, said, on a world change, a shutdown or the bound.
bool WaitUntil(const char* what, const std::function<bool()>& cond, uint64_t boundMs = kBoundMs);

// Two round trips: whatever the game thread was posted before this call has run when it returns.
void Drain();

// Waits until the last left-button press is older than the double-click time, so the next press begins a burst of its own.
bool WaitPressesQuiet();

// Waits until the dialog up takes clicks (ui/native_dialog TakesClicks): its appearance is far enough behind and the last press
// is older than the double-click time.
bool WaitTakesClicks();

// A posted click on the widget `widgetOf` names each tick; `closes` says whether the click must close the dialog; `waitTakes`
// makes it wait first until the dialog takes clicks (the steps that test the appearance rule press at once).
bool ClickOn(const std::function<void*()>& widgetOf, bool closes, bool waitTakes = true);
bool ClickAnswer(ui::native_dialog::Role role);

// A key posted to the game window; KeyAnswer also judges that the dialog closed.
bool PostKey(How how);
bool KeyAnswer(How how);

// The offer's legs (native_dialog_drill_offer.cpp), each said false with its verdict when it could not pass. `shot` names the
// picture OfferLeg takes, null for none.
bool OfferLeg(int base, const wchar_t* shot);
bool HiddenHalfLeg(int base);
bool RebuildLeg(int base);
bool AppearanceLeg(int base);
// The offer opened again (native_dialog_drill_reopen.cpp).
bool ReopenLeg(int base);

// Registers the observer that reads what the offer posts as its answer; once, before the offer's legs.
void InstallOfferObserver();

}  // namespace coop::dev::native_dialog_drill::detail
