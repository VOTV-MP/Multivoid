// ui/server_browser_pane.h -- THE RIGHT PANE of the server browser: About (the picked server's name, whether it needs a
// password, its version) over two folding sections, Players and More info, of which one is open at a time (Players first),
// each with its own game scroll bar. It shows the picked server's LobbyRow and nothing else; every line caches what it last
// wrote, so a repaint costs a dispatch only where the text changed. Game thread only.

#pragma once

#include "ue_wrap/engine/widget_click.h"

namespace ui::server_browser_pane {

enum class Section { Players, MoreInfo };

// The pane's width, in 1080p Slate units.
inline constexpr float kWidthPx = 292.f;

// Builds the pane into `parent`, a HorizontalBox, `heightPx` high. `onHeaderClicked` is bound to the two section headers; null
// leaves them deaf (the self-check's red arm). False when a widget did not spawn.
bool Build(void* parent, void* barDonor, float heightPx, ue_wrap::widget_click::Handler onHeaderClicked);

// The menu instance died and took the widgets with it: drops the pointers and the headers' click rows.
void Forget();

// Repaints from the picked row (or the empty state). Cheap: only a change writes.
void Sync();

// The "Listed Ns ago" row counts seconds, so it repaints on the 1 Hz cadence between fetches; only that row writes. Game thread.
void SyncAge();

// A section header's click: that section opens and the other folds. False when `button` is not a header of this pane.
bool OnHeaderClicked(void* button);

// The open section, and the widgets a self-check or a drill reads or presses (the More info header; the bodies; two lines).
Section Open();
void*   MoreInfoHeader();
void*   PlayersBody();
void*   MoreInfoBody();
void*   ConnectionLine();   // More info's Connection value: "Automatic" or "Open port"
void*   AlreadyInLine();    // More info's count of the players already in, by link; empty when the host reports none

}  // namespace ui::server_browser_pane
