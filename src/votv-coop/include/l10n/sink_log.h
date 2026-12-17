// l10n/sink_log.h -- the dev log of interface text that did not come through the catalogue.
//
// Under the pseudo-locale (ui.language=en_XA) every looked-up line reaches a sink wrapped in `[[ ]]`,
// so a drawn text without the brackets was not looked up: the log names it once, with the sink it
// reached and the return address of the code that wrote it. Data (a server name, a player name, a
// version line) shows too, and a human reads the list. Off by default (the dev row l10n_sink_log): off
// costs one relaxed load at the feed and one pointer load at the UMG choke. Game thread.
#pragma once

namespace l10n::sink_log {

// Turn the log on (the harness, once, after l10n::Init). Says which locale is active, since the
// recognition holds only under en_XA.
void Enable();

// A UMG text write: the shape of ue_wrap::engine::TextSinkObserver, installed by the harness.
void ObserveWide(const wchar_t* text, void* caller);

// A line pushed into the chat feed (UTF-8), with the return address of its caller. Wire chat is
// never passed here.
void ObserveFeed(const char* utf8, void* caller);

}  // namespace l10n::sink_log
