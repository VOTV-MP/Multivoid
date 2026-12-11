// ui/host_window_rules.h -- the world's rules in the hosting window: a tab beside the details, and
// under it the rules of the world about to be hosted, in the game's own categories, order and
// labels (ue_wrap/world/game_rules_pane), each row a bool to toggle or an enum to cycle, a rule the
// game's menu locks shown locked with its reason. Split from ui/host_window_native, which keeps the
// shell; this half owns the tab row, the rules panel, the edited values and what Next hands on.
//
// What is hosted is what the rules say: a New game's changed rules go into its fresh save, an
// existing save's into that save's file before the world loads from it (the game's own rules editor
// does the same, ui_saveSlots.rulesSaved), so a joiner receives them with the captured save. Game
// thread only: reading a save's rules is a LoadGameFromSlot, so it waits for the rules tab to be
// opened and is kept per chosen save.

#pragma once

#include "coop/session/session_manager.h"
#include "ue_wrap/engine/save_browser.h"

namespace ui::host_window_rules {

// Builds the tab row, the overview column and the rules panel into `detailCol`, a UVerticalBox.
// Returns the overview column, which the caller fills with the details panels; null when a widget
// could not be spawned: a build failure to retry, with nothing half-kept.
void* Build(void* detailCol);

// The panel's widgets and every edit, forgotten with their menu instance. Touches no engine object.
void Forget();

// The screen became live: the old pointer position is not evidence of a hover.
void BecameLive();

// The world the rules belong to: the save Next would host (the chosen backup when one is chosen), or
// null for New game. A change of world is noted at once; the rules are read when the tab is shown.
void Sync(const ue_wrap::save_browser::SaveInfo* target);

// True while the rules tab is the one showing, which hides the overview column.
bool Shown();

// Every skin of this half: the tabs, the reset button and the rows.
void Repaint();

// The rules list's own hover, as the backup list's: Poll says whether the list moved under the pointer
// or the pointer moved. Resolve reads what is under the pointer, `resolved` false when the cursor
// conversion refused, and repaints only the controls whose state changed.
bool PollHover();
void ResolveHover(bool resolved, long hx, long hy);

// A release at (hx, hy): a tab, the reset button, or a rule row. None when it is none of them;
// Relayout when the panel switched, so the window's fit is measured again.
enum class Click { None, Done, Relayout };
Click HandleClick(long hx, long hy);

// Adds to `c` the rules the player changed in the world about to be hosted: only those that differ from
// what that world holds now (the new-game default, or the save's file), none until the rules were read.
void FillChoice(const ue_wrap::save_browser::SaveInfo* target, coop::session_manager::SaveChoice& c);

}  // namespace ui::host_window_rules
