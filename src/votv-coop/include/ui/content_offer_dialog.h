// ui/content_offer_dialog.h -- "This server has custom content": the window a client under `ask` answers once per
// session (ImGui overlay surface, the game-build dialog's shape). One checkbox per offered kind, ticked by default,
// "Remember for this server" unticked, and two buttons: Download (the ticked kinds become yes, the unticked no) and Not
// now (every offered kind no). Nothing is fetched before an answer.
//
// The server is shown by its nick, drawn as plain text (a `%` or `##` in it is inert), and the first 8 hex of its key,
// since a nick can be claimed and the key cannot. The window keeps the host key it was armed for: a click after a
// reconnect is discarded by the policy. It captures input while open, as every dialog does, and is armed only after the
// world is up (coop::content_policy::offer's events), so it never covers a world the player cannot yet move in.
//
// Threading: Arm and Merge on the game thread; IsOpen, Render and Clear on the render thread. One mutex holds the
// snapshot, so a merge never meets a half-drawn frame.

#pragma once

#include "coop/content_policy/offer.h"

#include <cstddef>
#include <string>

namespace ui::content_offer_dialog {

// Opens the window for `hostKey` / `nick` with the offered kinds as they stand now. Replaces a window already up. `token` is
// the arming counter's value (it moves on at each Arm): a click is submitted with the token of the window it was made in.
void Arm(uint64_t token, const std::string& hostKey, const std::string& nick,
         const coop::content_policy::offer::Entry* entries, size_t count);

// A kind that first showed up while the window is open: added ticked, the others' ticks kept.
void Merge(const coop::content_policy::offer::Entry* entries, size_t count);

bool IsOpen();
void Render();

// Drops the window without an answer: the session ended, or the overlay's re-fault guard.
void Clear();

}  // namespace ui::content_offer_dialog
