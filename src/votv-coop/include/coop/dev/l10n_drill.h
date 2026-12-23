// coop/dev/l10n_drill.h -- drill: the interface's language, judged on each peer (ini l10n_drill=
// off|translated|english / env VOTVCOOP_L10N_DRILL).
//
// `translated` first asks the loaded pack (l10n::HasTranslation, marking nothing) whether it holds a
// translation of the Myself tab's name and this peer's join line; a pack that lacks one (a fuzzy draft or an
// empty entry shows English) cannot judge, so it prints an INVALID line tagged [L10N-DRILL] naming them
// and stops, no window and no wait. An English interface is not asked: it is the arm's red.
// Once the world is up (the host: the client's) it opens the Tools window, waits until its strip holds the Myself tab
// (whose name the strip looks up), and waits for the join line naming the other peer. `translated`
// passes when the tab's name (l10n::WasFound) and the join line (the form the feed holds) are both translated,
// `english` when the interface is English and none is. Each prints a DONE or FAIL line tagged
// [L10N-DRILL]. Readiness throughout, never a clock.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::l10n_drill {

// Advance this peer's steps. Every pump tick in a world; a latched read when off. Game thread.
void Tick(coop::net::Session* session);

// The session ended: the drill starts over and closes a window it opened.
void OnDisconnect();

}  // namespace coop::dev::l10n_drill
