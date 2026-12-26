// coop/dev/noise_drill.h -- [dev] DOES THE NOISE SUPPRESSION KEEP NOISE OFF THE AIR AND LET SPEECH THROUGH?
//
// One process, `noise_drill` on (env VOTVCOOP_NOISE_DRILL), in the menu or a world; no session and no microphone. The drill owns
// a capture of its own (open mic, threshold -50 dB, not muted) and gives it a clip to play in the test tone's place:
//   noise part   5 s of pink noise from a fixed seed, peak -30 dBFS, with a 5 ms click at -12 dBFS every 400 ms;
//   speech part  the file of `noise_drill_wav` (48 kHz mono 16-bit) over the same noise.
// Checks, each decided at the clip's own frames: n1 no frame of the noise part is sent; n2 the suppressor's output over the
// noise, after its first second, is 15 dB or more under its input (RMS); n3 of the frames where the clean speech is within
// 20 dB of its loudest, at least 80 % are sent, the first within 300 ms of the first such frame; n4 the median time of one
// frame of the suppressor, over 500 frames timed directly, is at most 4 ms. Every number is logged. A file that does not read
// or a model that does not load is INVALID. The verdict is `rig: VERDICT noise PASS|FAIL|INVALID`. Red: `noise_drill_red`
// suppress (the capture's suppression off): the noise opens the microphone, so n1 FAILs.

#pragma once

namespace coop::dev::noise_drill {

// Once per game-thread pump tick, at the menu and in a world. A latched read when the row is off, and nothing once done.
void Tick();

}  // namespace coop::dev::noise_drill
