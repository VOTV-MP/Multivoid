// ui/server_browser_filter.h -- the server browser's four include boxes: "No guests yet", "Full", "Locked" and "Other versions".
//
// A checked box shows that class of servers in the list; an unchecked one leaves them out. "Other versions" stands for every
// lobby the join gate would refuse (coop::session_manager::VersionMismatchTier, the gate's own test). Each choice is remembered
// in the ini (browser.include.*), and the status cell says how many are left out, so a filtered list never reads as an empty
// master. The state is here and any surface reads it; the widgets are the native browser's, spawned from the kit, as the
// game's font has no check glyph. Each control is a flat UButton round its box and label, whose click and hover events the
// screen binds (ue_wrap/engine/widget_click).

#pragma once

#include "ue_wrap/engine/widget_click.h"

namespace coop::net::lobby {
struct LobbyRow;
}

namespace ui::server_browser_filter {

enum class Include { NoGuests, Full, Locked, OtherVersions };

// Whether the list shows this class. Any thread.
bool Includes(Include f);

// Whether the include boxes leave this lobby out: the one test every surface filters with.
bool Leaves(const coop::net::lobby::LobbyRow& r);

// The four boxes' state as bits, for a surface that caches its filtered list.
unsigned Mask();

// Builds the boxes at the end of `parent`, a HorizontalBox. False when a widget would not spawn.
bool Build(void* parent);

// The widgets died with their menu: their event rows are dropped too.
void Forget();

// Paints the boxes from the state: a screen just shown.
void Sync();

// Binds each control's OnHovered and OnUnhovered: the pointer's look, and the status cell's explanation of the control
// under it. False when a control is not built or a bind was refused.
bool BindHover();

// Binds each control's OnClicked to `onClicked`, which hands the button it was raised on to Toggle.
bool BindClicked(ue_wrap::widget_click::Handler onClicked);

// The click on `widget`: true when it is one of these controls' buttons, whose state is then flipped and remembered.
bool Toggle(void* widget);

// One whole control, its button, what a click lands on. Null before Build.
void* Box(Include f);

}  // namespace ui::server_browser_filter
