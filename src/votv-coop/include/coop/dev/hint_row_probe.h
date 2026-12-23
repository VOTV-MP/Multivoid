// coop/dev/hint_row_probe.h -- [dev] where each row of the game's hint feed stands and when it was measured (ini
// hint_row_probe=1 / env VOTVCOOP_HINT_ROW_PROBE). A row (ui_hint_C) reads the desired width of its retainer once, two
// latent frames after it is begun, sets `pos` = 2048 - (width + 64) from it, and springs towards `pos` from off screen.
// The probe watches each child of the hint panel from first sight to gone, logs the events (`hint-row: <n> ...`) and one
// line every half second, and one summary per row: MISMEASURED (the width was read before the row was laid out), SLOW
// (the spring took over two seconds) or OK, with a total at the session's end. It reads and changes nothing, and says no
// rig verdict: it rides other drills' runs. A "frame" here is one look from the frame tail, which the pump posts at about
// 60 Hz and one at a time: a long frame shows whole in `dt`, and shorter frames read as about 16 ms.
//
// Game thread.

#pragma once

namespace coop::dev::hint_row_probe {

// Once per frame tail; one latched bool read when off.
void Tick();

// The session ended: the rows still watched are summed up and the totals said.
void OnSessionEnd();

}  // namespace coop::dev::hint_row_probe
