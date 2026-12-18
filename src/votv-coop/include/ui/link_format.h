// ui/link_format.h -- the ONE renderer for a player's connection facts.
//
// The tilde scoreboard, the host's admin panel and the world nameplate show "how is this player
// connected to the session"; one renderer keeps their words from drifting a panel at a time.
//
// The words, one fact each: "Local network" (a private address), "Direct" (straight to the
// peer), "Relayed" (through the relay), and two that mean no link to name:
//   "n/a"          -- NOT APPLICABLE. The host IS the session: there is no link to measure.
//   "measuring..." -- NOT KNOWN YET. A sample has not landed (a row younger than the host's
//                     ~1 Hz RTT sampler, or a connection that just dropped).
// A ping not known yet is "--" (FormatPing): a number's blank, not a link word. One glyph for
// both would say "empty" where the truth is "nothing to measure". ASCII on purpose: our fonts
// fall back to '?' on missing glyphs, so an em dash is not safe here.

#pragma once

#include "coop/net/link_kind.h"

#include <string>

namespace ui::link_format {

// Short column label for a transport. Never returns nullptr or an empty string:
// a blank cell is the "it's empty" complaint this lane exists to remove.
const char* LinkLabel(coop::net::LinkKind kind);

// Render `pingMs` into `out` ("42ms" / "<1ms" / "--" / "n/a"). `kind` decides
// the not-applicable case, NOT a magic ping value -- the semantics belong to the
// link, and a sentinel ping would have to be a number the renderer then has to
// un-mean. (A published 0 was rejected for exactly this: the cascade turns 0
// into "<1ms", a measured-looking latency nobody measured.)
void FormatPing(int pingMs, coop::net::LinkKind kind, char* out, int outLen);

}  // namespace ui::link_format
