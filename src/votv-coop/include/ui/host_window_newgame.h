// ui/host_window_newgame.h -- the New game panel of the hosting window: the world's name, the game mode the new world
// runs under, and the card that says what the mode is. Split from ui/host_window_native, which keeps the shell; this
// half owns the name field, the mode pills and what Next takes from them. Game thread only.
//
// The modes offered are the game's own: the mode screen's buttons (ui_gamemode_C, button_g_*), as the game left them
// visible and enabled when the panel was shown. Where that screen or one of its buttons cannot be read, only Story is
// offered and the panel says why; no table of ours stands in for what the game could not be asked. Sandbox takes a map,
// one of the game's own list (ue_wrap/world/sandbox_maps, read each time the panel is shown, the first entry the default).

#pragma once

#include "coop/session/session_manager.h"

#include <string>

namespace ui::host_window_newgame {

// Builds the name field, the mode pills and the mode card into `panel`, a UVerticalBox under the New game heading.
// False when a widget could not be spawned: a build failure to retry, with nothing half-kept.
bool Build(void* panel);

// The panel's widgets, forgotten with their menu instance (the name field's handle released without touching the
// engine). The chosen mode survives, as the player's answer.
void Forget();

// The screen became live: the old pointer position is not evidence of a hover.
void BecameLive();

// Reads the game's mode buttons off `switcher`'s ui_gamemode_C and shows the pills that are offered: called each time
// the window is shown, since what the game enables follows the player's progress.
void Refresh(void* switcher);

// Per menu tick: the name field's focus dropped on the tick the panel goes from the one on screen to hidden (`shown` true
// then false), so a hidden field does not keep the keyboard. Nothing is asked of the engine on the other ticks.
void Tick(bool shown);

// The name field lets go of the keyboard.
void Blur();

// What Enter means in the name field, as an event: the owner's callback, run on the game thread outside the field's own
// dispatch (ui/native_text_field). The caller means Next by it. Applied to the field when it is built, and at once when
// it already is. (Escape in the field only leaves it: the field records the press, ui/native_text_field.)
using Handler = void (*)(void* ctx);
void SetSubmitHandler(Handler onSubmit);

// Every skin of this half: the pills and the mode card.
void Repaint();

// The pills' hover, as the connection cards': `resolved` is false when the cursor conversion refused.
void ResolveHover(bool resolved, long hx, long hy);

// A release at (hx, hy): chooses the offered pill under it. True when it did.
bool HandleClick(long hx, long hy);

// Sets what Next hands on for a new game: the typed name tidied (a blank one falls back to the derived "Coop") and
// the chosen mode, and for Sandbox the chosen map.
void FillChoice(coop::session_manager::SaveChoice& c);

// ---- seams, for the host-window drill (coop/dev/host_window_drill) to aim at and assert on ----
//
// The mode chosen (an enum_gamemode ordinal), and the box of the pill of `ordinal` (null when it was not built).
int   Mode();
void* PillBox(int ordinal);
// The first pill the game offers, lets be chosen, and that is not Story; false when there is none.
bool  FirstClickableNonStory(int& ordinal);
// Sets the mode as a click would, whether or not the game lets a player choose it (a locked mode must still prove its boot),
// and types `utf8` into the name field.
void  ChooseForDrill(int ordinal);
// The Sandbox map of the game's list at `index` (false when the list is shorter), and the map chosen now.
bool  ChooseMapForDrill(int index);
// The same for the map of that name in the game's list, compared without case (false when the list holds none).
bool  ChooseMapByNameForDrill(const std::wstring& name);
std::string MapName();
void  SetNameForDrill(const std::string& utf8);

}  // namespace ui::host_window_newgame
