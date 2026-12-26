// coop/dev/voice_engine_drill.h -- drill: voices played by the engine's own audio (ini voice_engine_drill=off|near|latency|far|return|mute|
// switch|camcorder|radio_indoor|echo / env VOTVCOOP_VOICE_ENGINE_DRILL, BOTH peers; host + 2 clients). The speaker is the first client: its capture sends a
// 3 kHz test tone in talk spurts through the real encode and send path; the second client mutes its microphone. The listener is the HOST:
// it reads its own master submix through the engine's spectral analysis every tick, sets the voice range to 1500 cm for the arm, and is
// walked by the director (never a teleport) along a NavMesh bearing from the speaker's puppet to a point inside the range and one beyond
// it. Each arm and its verdict are described by the row voice_engine_drill (config_registry_rows_dev_voice_engine.inc).
// Every verdict is decided at an event (a reading, a spurt's end or open); a clock bound only says INVALID, except where the claim is
// itself a time: heard within 300 ms of the moment it should be, and first decoded frame to mixed within 250 ms.
// Verdicts: `rig: VERDICT voice-engine-<arm> PASS|FAIL|INVALID`. Reds, on the host: voice_engine_feed_off (near), voice_engine_gain_off
// (far, radio_indoor), voice_engine_floor_off (return), voice_class_off and voice_class_ui (radio_indoor), voice_reverb_on (echo).
// radio_indoor alone teleports the host: a radio voice does not depend on where its speaker is. echo: the voice in range leaves nothing
// behind it in the game's outdoor reverb. walls, walls_probe (a host alone): the walls rule, voice_engine_drill_walls.cpp.
// The radio arms (radio, radio_far, radio_jam, jam_ends, jam_proximity, host_radio) are voice_engine_drill_radio.cpp's: the listener says
// `voice-drill: go`, the speaker sends exactly 50 frames and the stop marker and says `voice-drill: burst sent`, the judge decides at the
// stop marker or the first wrong frame. The arms of a player's own jam (jam_notice; radio_away, where nobody is muted) are _jam.cpp's.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::voice_engine_drill {

// Every pump tick in a session. Game thread. A latched enum read when off.
void Tick(coop::net::Session* session);

// A session ended: a rejoin runs the drill again.
void OnDisconnect();

}  // namespace coop::dev::voice_engine_drill
