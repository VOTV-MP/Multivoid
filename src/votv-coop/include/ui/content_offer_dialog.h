// ui/content_offer_dialog.h -- "This server has custom content": the window a client under `ask` answers once per
// session (still an ImGui overlay surface; it moves onto the native dialog kit, ui/native_dialog, with package B). One checkbox
// per offered kind, ticked by default, "Remember for this server" unticked, and two buttons: Download (the ticked kinds
// become yes, the unticked no) and Not now (every offered kind no). Nothing is fetched before an answer.
//
// The server is shown by its nick, drawn as plain text (a `%` or `##` in it is inert), and the first 8 hex of its key,
// since a nick can be claimed and the key cannot. The window keeps the host key it was armed for: a click after a
// reconnect is discarded by the policy. It captures input while open, as every dialog does, and is armed only after the
// world is up (coop::content_policy::offer's events), so it never covers a world the player cannot yet move in.
//
// The window holds no state of the offer: what is on offer and whether it is open are
// coop::content_policy::offer_prompt's, which the policy writes and this window reads, and the click goes back through
// offer_prompt::PostAnswer. Render thread.

#pragma once

namespace ui::content_offer_dialog {

void Render();

}  // namespace ui::content_offer_dialog
