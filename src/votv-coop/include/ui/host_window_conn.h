// ui/host_window_conn.h -- the hosting window's connection cards: Automatic and Direct, the one choice of how the
// session will be reachable, handed on with Next. Split from ui/host_window_native, which keeps the shell; this half
// owns the cards, their hover and the chosen mode. Game thread only.

#pragma once

namespace ui::host_window_conn {

// Builds the framed column of cards at the bottom of `rightCol`, a UVerticalBox. False when a widget could not be
// spawned: a build failure to retry, with nothing half-kept.
bool Build(void* rightCol);

// The cards' widgets, forgotten with their menu instance; the chosen mode survives, as the player's answer.
void Forget();

// The screen became live: the old pointer position is not evidence of a hover.
void BecameLive();

// The chosen mode: 0 Automatic, 1 Direct.
int Mode();

// Every card's skin; ResolveHover reads what is under the pointer (`resolved` false when the cursor conversion
// refused) and repaints only the cards whose state changed.
void Repaint();
void ResolveHover(bool resolved, long hx, long hy);

// A release at (hx, hy): chooses the card under it. True when it did.
bool HandleClick(long hx, long hy);

// The box of card `index`; null for none. For the host-window drill to aim at.
void* CardBox(int index);

}  // namespace ui::host_window_conn
