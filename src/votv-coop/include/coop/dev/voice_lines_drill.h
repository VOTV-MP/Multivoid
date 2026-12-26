// coop/dev/voice_lines_drill.h -- [dev] DO THE VOICE LINES SAY WHO SPEAKS, AND WHAT THE PLAYER'S OWN VOICE IS DOING?
//
// Both players of a two-player session, `voice_lines_drill` on or red (env VOTVCOOP_VOICE_LINES_DRILL), one launch, with
// voice.enabled=1, voice.test_tone=1 and voice.mode=ptt on both. Each peer reads ui/voice_lines' lines back from the
// engine; a talk, whisper or radio key is held by a developer burst. Steps pass between the peers by chat lines.
//   host    muted while alone: nothing shows. The client joins: the muted line stands. Unmuted: gone. A talk burst, a
//           whisper burst and a radio burst: each its own line, gone after it. Muted: the line; pause menu open: gone;
//           closed: back; unmuted: gone. Then it says it is done.
//   client  from the start: no line until a radio frame of the host's arrives, then `<host> (radio)`. After the host is
//           done: with no microphone and a talk key held, the no microphone line; key let go: gone; microphone back.
//   both    on the radio at once: two lines each, the other player's over its own, and each looks at the other, whose plate
//           shows the walkie-talkie. A picture of each peer's screen. The two must stand near each other (mp.py --host-fresh).
//           The client's voice stops first: its own line goes and the host's stays.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::voice_lines_drill {

// A line "stands" when the surface is on the viewport with exactly the lines expected, each with its text and picture,
// inside the game's window, 10 units from its left edge, the last one's bottom 150 units over the window's bottom, none
// over another. A burst's line not standing when the burst ends is FAIL; "gone" is judged 5 ticks after the state fell;
// a time bound says INVALID. `red`: a line a voice raised stays after it, so the first talk step must FAIL. The verdict
// is `rig: VERDICT voice_lines PASS|FAIL|INVALID`; only the host says PASS, the client logs
// `[VOICE-LINES-DRILL] client: steps done, all held`. Pictures: coop-screenshots/voicelines-<role>.png.

// Once per game-thread pump tick, after ui::voice_lines::Tick. A no-op unless the row is on or red, and once done.
void Tick(const coop::net::Session* session);

// `rig: READY <milestone>`: `hosting` starts the host's steps, `joined` the client's. Any thread (atomics only).
void OnMilestone(const char* milestone);

}  // namespace coop::dev::voice_lines_drill
