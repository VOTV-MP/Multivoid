// coop/dev/l10n_drill.h -- drill: the interface's language, judged on each peer (ini l10n_drill=
// off|translated|english|atlas / env VOTVCOOP_L10N_DRILL).
//
// `translated` first asks the loaded pack (l10n::HasTranslation, marking nothing) whether it holds a
// translation of the two subs' names and this peer's join line; a pack that lacks one (a fuzzy draft or an
// empty entry shows English) cannot judge, so it prints an INVALID line tagged [L10N-DRILL] naming them
// and stops, no menu and no wait. An English interface is not asked: it is the arm's red.
// Once the world is up (the host: the client's) it opens F1 on World > Rules and Network > Stats, waiting
// until the render thread DREW each pane, and waits for the join line naming the other peer. `translated`
// passes when the subs (l10n::WasFound) and the join line (the form the feed holds) are all translated,
// `english` when the interface is English and none is. `atlas` instead pushes the CJK block into the chat
// a line at a time, an atlas census after each, until a codepoint fails to pack or the block ends. Each
// prints a DONE or FAIL line tagged [L10N-DRILL]. Readiness throughout, never a clock.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::l10n_drill {

// Advance this peer's steps. Every pump tick in a world; a latched read when off. Game thread.
void Tick(coop::net::Session* session);

// The session ended: the drill starts over and closes a menu it opened.
void OnDisconnect();

}  // namespace coop::dev::l10n_drill
