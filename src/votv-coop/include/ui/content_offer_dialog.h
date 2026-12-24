// ui/content_offer_dialog.h -- "This server has custom content": the dialog a client under `ask` answers about a host's files,
// a native one (ui/native_dialog). One tick box per offered kind, ticked by default, "Remember, also for what the host adds
// later" unticked, and two buttons: Download (the ticked kinds become yes, the unticked no; Show where every listed file is
// on this PC) and Not now (every offered kind no). Nothing is fetched before an answer, and a yes without Remember covers
// the files listed. Enter answers nothing: a download is consent, and a stray key must not give it; Escape is Not now.
// Opened again from the Players page, the left button is Back and answers nothing, a kind answered No starts unticked, and
// Remember starts ticked where any kind has a kept yes; a tick left as it started keeps its kind's answer
// (coop/content_policy/answer_rule.h).
//
// The server is shown by its nick, as a literal, with a (?) that gives the first 8 hex of its key, since a nick can be claimed
// and the key cannot. A click after a reconnect is discarded by the policy, and a level travel that takes the dialog
// unanswered opens it again (coop::content_policy::offer arms it, only once the world is up).
//
// The dialog holds no state of the offer: coop::content_policy::offer_prompt does, and the click goes back through its
// PostAnswer or Leave. Game thread.

#pragma once

#include <string>

namespace ui::content_offer_dialog {

// Registers the model's change listener (idempotent; the harness calls it at boot).
void Init();

// [dev] The line logged for the last answered window, for a drill to judge: empty when none since the last call. Game
// thread.
std::string TakeAnswerLine();

}  // namespace ui::content_offer_dialog
