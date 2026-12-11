// coop/dev/window_probe.h -- [dev] the bay window's measure probe (the window_probe row, both peers): how many d_window_C a world
// holds, whether two overlapping dabs leave the same pixels in either order, what every draw on the window's render target
// carries for 60 s (brush, place, size, rotation, the brush's "opac" by a direct read of its parameter array, the BP function
// that drew), and whether a draw's brush is a sponge this peer simulates. Reads only; nothing on the wire. Each measure ends
// `window_probe: MEASURE <n> <result>`, and the peer says `window_probe: DONE` when all four have.
#pragma once

namespace coop::net { class Session; }

namespace coop::dev::window_probe {

// Per frame, game thread. A latched read when the probe is off.
void Tick(coop::net::Session* session);

}  // namespace coop::dev::window_probe
