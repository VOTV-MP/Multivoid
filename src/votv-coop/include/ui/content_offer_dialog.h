// ui/content_offer_dialog.h -- "This server has custom content": the dialog a client under `ask` answers once per session,
// a native one (ui/native_dialog). One tick box per offered kind, ticked by default, "Remember for this server" unticked, and
// two buttons: Download (the ticked kinds become yes, the unticked no) and Not now (every offered kind no). Nothing is
// fetched before an answer. Enter answers nothing: a download is consent, and a stray key must not give it; Escape is Not now.
// Opened again from the Players page, the left button is Back and answers nothing, and a kind answered No starts unticked.
//
// The server is shown by its nick, as a literal (a `%` in it is inert), with a (?) that gives the first 8 hex of its key,
// since a nick can be claimed and the key cannot. The dialog keeps the host key it was armed for: a click after a reconnect
// is discarded by the policy. It owns the input while it shows, as every dialog does, and is armed only after the world is up
// (coop::content_policy::offer's events), so it never covers a world the player cannot yet move in. A level travel that takes
// it unanswered opens it again while the offer stands.
//
// The dialog holds no state of the offer: what is on offer and whether it is open are
// coop::content_policy::offer_prompt's, which the policy writes and whose change listener this registers; the click goes
// back through offer_prompt::PostAnswer or Leave. Game thread.

#pragma once

namespace ui::content_offer_dialog {

// Registers the model's change listener (idempotent; the harness calls it at boot).
void Init();

}  // namespace ui::content_offer_dialog
