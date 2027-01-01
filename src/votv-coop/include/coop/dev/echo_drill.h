// coop/dev/echo_drill.h -- [dev] DOES ECHO CANCELLATION TAKE THE GAME'S OWN SOUND OUT OF THE MICROPHONE? Two peers, `echo_drill=1`
// on both, noise_drill_wav naming the speech (its first half is clip F, its second clip N). Neither peer opens a capture device: the
// capture takes the test tone, or a drill's source, in a microphone's place. The host judges and says
// `rig: VERDICT echo PASS|FAIL|INVALID`; a step ends on what is seen, and a time bound says INVALID only.
//   A  the filter alone, on a thread of its own: an echo of F through a made room goes down, N is kept, and a clock 100 ppm off
//      is followed.
//   B  the tap on the game's mix: it counts 48000 frames a second and holds the client's tone while the client sends one.
//   C  the wiring: the host's microphone is the mix itself, 60 ms late, while the client sends F. Turning echo cancellation on takes
//      12 dB or more off what would be sent; the host's own voice over the echo (N) is sent within 6 dB of what it was; with 3D
//      voice through the game's audio off the filter is gone and the row says why.
// The red run adds `echo_wire_off=1` on the host: the capture passes the filter by, the drill starts at C and FAILs there.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::echo_drill {

// Once per game-thread pump tick. A no-op unless the row is on.
void Tick(coop::net::Session* session);

// The session ended: the rows, the capture and the tap go back, and a rejoin runs the drill again. Game thread.
void OnDisconnect();

}  // namespace coop::dev::echo_drill
