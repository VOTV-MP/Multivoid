// coop/dev/content_measure.h -- [dev] the whiteboard measure drill (`[dev] content_drill=measure`; VOTVCOOP_CONTENT_DRILL).
//
// The host spawns whiteboards and a pen, strokes some of them by the game's own path (initDraw, then the camera swept over
// the board so the board's tick draws), first draws one segment on fresh boards a few frames after their render target
// appears to find when a new board can be drawn on, replays the recorded segments on others through our own canvas, and prints one
// `MEASURE <fact> = <value>` line per finding: whether the script gate sees makeTris and our own call of it, whether two
// replays of the same record read back the same (the control: a pixel fact after a differing pair says "readback noisy"),
// whether a replay from the full float record, from the points alone and from points rounded to u16 gives the same pixels,
// every pixel comparison counting the pixels that differ (the readback is decoded from its PNG) and the largest channel
// delta, a board being read only a fixed number of game frames after its last draw, whether a
// canvas opened and closed on another board inside a stroke harms it, what a render-target read mid-stroke holds, and what
// a segment costs. It judges nothing: it ends on `rig: VERDICT measure DONE`, or INVALID when a board never became ready.
// The boards stand 150 uu around the host's camera, which the drill turns with the control rotation. Nothing crosses the wire.
// Its other arms: `firstdraw` (CLIENT, content_measure_firstdraw.cpp, `MEASURE fd.*`) and `formats` (HOST, content_measure_formats.cpp, `MEASURE fmt.*`).
// `content_drill=custompic` (HOST, a picture file's crossing facts, `MEASURE cp.*`) is its own drill: coop/dev/custompic_measure.h.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::content_measure {

// Per frame. A latched read when the drill is off. Game thread.
void Tick(coop::net::Session* session);

}  // namespace coop::dev::content_measure
