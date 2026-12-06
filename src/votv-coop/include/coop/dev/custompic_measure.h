// coop/dev/custompic_measure.h -- [dev] the custom-picture measure drill (`[dev] content_drill=custompic`; VOTVCOOP_CONTENT_DRILL).
//
// The facts a picture's bytes crossing stands on, read on the HOST alone (a client does nothing), each as `MEASURE cp.<fact> =
// <value>`. M1: up to four photo-sized textures (the gamemode's first poster, then cooked photographs of 1024 px or more on
// the long side) drawn into render targets of 512 to 2048 px on the long side (and the source's own size above that) and
// encoded by the whiteboard's own LowEntry capture: bytes, the draw's and the encode's wall ms apart, CRC, a second capture's
// CRC, the strict PNG walk's answer, the largest size that fits 1,900,000 bytes, and whether the source was still streaming.
// M3: the first source's 1024 px bytes decoded as a client would decode them, appended to
// the gamemode's `posters` under a name of ours, a spawned custom poster told that name and made to paint, its material's
// "tex" read back; then the gamemode's importAssets called, the list read again, the entry re-appended and the poster
// repainted, then each piece class's default picture (its material's parent's "tex") read and written back over the poster's
// host picture (cp.default.*), then a script_gate watch on setPoster read as a cancel, a name swap and a repaint from its POST
// (cp.gate.*).
// It judges nothing: it ends on `MEASURE cp.done = yes` and `rig: VERDICT custompic DONE`; a step that cannot run says
// `MEASURE cp.<step> = skipped (<why>)`. Nothing crosses the wire.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::custompic_measure {

// Per frame. A latched enum read when the drill is off. Game thread.
void Tick(coop::net::Session* session);

}  // namespace coop::dev::custompic_measure
