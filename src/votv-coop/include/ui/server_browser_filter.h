// ui/server_browser_filter.h -- the server browser's two checkboxes in its top strip: "Hide incompatible" and "Hide locked".
//
// Checked, the first leaves out every lobby the join gate would refuse (coop::session_manager::VersionMismatchTier, the gate's
// own test) and the second every lobby that asks for a password; unchecked, they show with their red mark or padlock. Each
// choice is remembered in the ini (browser.hide_incompatible, browser.hide_locked), and the status pane says how many are
// hidden, so a filtered list never reads as an empty master. The state is here and any surface reads it; the widgets are the
// native browser's, spawned from the kit, as the game's font has no check glyph. Each control is a flat UButton round its box
// and label, whose click and hover events the screen binds (ue_wrap/engine/widget_click).

#pragma once

#include "ue_wrap/engine/widget_click.h"

namespace coop::net::lobby {
struct LobbyRow;
}

namespace ui::server_browser_filter {

enum class Filter { Incompatible, Locked };

// Whether the list leaves these lobbies out. Any thread.
bool Hides(Filter f);

// What the box does, in a sentence, through l10n: the fallback's `(?)` tooltip and the native status pane's hover line.
const char* Explain(Filter f);

// Sets it and remembers it in the ini. Repaints the box if it is built, so a game-thread call.
void SetHides(Filter f, bool hide);

// Whether a checked box leaves this lobby out: the one test both surfaces filter with.
bool Leaves(const coop::net::lobby::LobbyRow& r);

// Builds the checkboxes at the end of `parent`, a HorizontalBox. False when a widget would not spawn.
bool Build(void* parent);

// The widgets died with their menu: their event rows are dropped too.
void Forget();

// Paints the boxes from the state: a screen just shown.
void Sync();

// Binds each control's OnHovered and OnUnhovered: the pointer's look, and the status pane's explanation of the control
// under it. False when a control is not built or a bind was refused.
bool BindHover();

// Binds each control's OnClicked to `onClicked`, which hands the button it was raised on to Toggle.
bool BindClicked(ue_wrap::widget_click::Handler onClicked);

// The click on `widget`: true when it is one of these controls' buttons, whose state is then flipped (SetHides).
bool Toggle(void* widget);

// One whole control, its button, what a click lands on. Null before Build.
void* Box(Filter f);

// Whether the pointer was last found on this control, by the hover event that also sets the status pane's explanation of it.
bool Hovered(Filter f);

}  // namespace ui::server_browser_filter
