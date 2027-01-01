// coop/dev/sound_drill.h -- [dev] the sound relay's drill (row sound_drill, on the host and two clients, with
// VOTVCOOP_CAN_DIR). The row is a comma list of parts, run in its order in one launch; the host says the one verdict,
// `rig: VERDICT sound PASS|FAIL|INVALID`, and the drill says each part's end in a line that names it. Each part is
// decided by an event; a bound passing with none is INVALID. In a green run the first FAIL or INVALID part is the
// verdict at once, and PASS follows the last part.
// A run of several reds (the host's sound_table_red holds tools, body or devices) asks whether EVERY part goes red: a
// part that passes or is INVALID ends the run as INVALID, "the red was not seen", and after the last part's FAIL the
// verdict is FAIL naming each. That run, a host red of near, and the near part by itself need one client.

#pragma once

// The parts (a sound played and not sent is a FAIL: red sound_send_off):
//   hit       Client 1 swings a crowbar at the floor: PASS once the host and client 2 have played it; FAIL if refused.
//   knock     The host fires the vent knocker and runs its knock: PASS when both clients have played it.
//   grime     The host scrubs a grime decal with a sponge, by the game's own clean: PASS as for knock.
//   tool      Client 1 loads every held item's sound of the table (FAIL when one does not load, or its path is not found at
//             its place), then saws with the hacksaw's sawSound: PASS as for hit (red sound_table_red=tools).
//   body      As tool, with the body's sounds, then runs breathTimer with no air (red sound_table_red=body).
//   device    As tool, with the devices' sounds, then strikes a crystal (red sound_table_red=devices).
//   near      Client 1 finds the small sounds and no other marked near, then sends a tick at its own place: PASS when the
//             host plays it with the near falloff (red sound_table_red=near on the host, =digest on client 1).
//   far       Client 1 sends a sound far beyond its reach: PASS at the host's `reach` refusal.
//   hostworld Client 1 sends the church's bell: PASS at the host's `caller` refusal.
//   index     Client 1 sends an index past the table: PASS at the host's `index` refusal.
// The raw parts FAIL at the first play of the sound on the host or client 2 (reds sound_judge_off; sound_index_check_off).
// Not driven: a client's own church or knocker cancel, the church's bell, and a cleaning item's own sound.

namespace coop::net { class Session; }

// The parts of a thing in the world that client 1 works on (sound_drill_devices.cpp):
//   repair    Client 1, stood by an ATV, mends its own copy by toolboxFix: PASS as for hit (red sound_table_red=devices).
//   grill     Client 1 lights a grill of the host's, which the host runs for it: PASS when the host and client 2 have played
//             it at the grill; FAIL if client 1 is sent it too, or the host lit it and played none (red as for repair).

namespace coop::dev::sound_drill {

// Per frame. A latched read when the drill is off.
void Tick(coop::net::Session* session);

}  // namespace coop::dev::sound_drill
