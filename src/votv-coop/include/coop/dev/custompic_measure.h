// coop/dev/custompic_measure.h -- [dev] the custom-picture measure drill (`[dev] content_drill=custompic`; VOTVCOOP_CONTENT_DRILL).
//
// The facts a picture's bytes crossing stands on, read on the HOST alone (a client does nothing), each as `MEASURE cp.<fact> =
// <value>`. M1: one game texture (the gamemode's first poster, else a built-in picture) drawn into a render target of 512,
// 1024 and 2048 px on the long side and encoded by the whiteboard's own LowEntry capture: bytes, wall ms, CRC, a second
// capture's CRC, and the strict PNG walk's answer. M3: the 1024 px bytes decoded as a client would decode them, appended to
// the gamemode's `posters` under a name of ours, a spawned custom poster told that name and made to paint, its material's
// "tex" read back; then the gamemode's importAssets called, the list read again, the entry re-appended and the poster
// repainted. It judges nothing: it ends on `MEASURE cp.done = yes` and `rig: VERDICT custompic DONE`; a step that cannot run
// says `MEASURE cp.<step> = skipped (<why>)`. Nothing crosses the wire.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::custompic_measure {

// Per frame. A latched enum read when the drill is off. Game thread.
void Tick(coop::net::Session* session);

}  // namespace coop::dev::custompic_measure
