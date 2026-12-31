// coop/dev/skin_muffle_drill.h -- [dev] a skin's body muffles no sound (the skin_muffle_drill row, on the host and slot 1).
// The HOST, once slot 1's world is ready, puts on a kerfur skin and, when its body shows the new mesh, takes the driver's
// seat of an ATV beside it and turns the view five ways. At each, once the camera has turned and stands, it traces from the
// camera to the ATV's engine sound and asks what stands there whether it blocks the sound occlusion channel. SLOT 1 reads
// the same of the host's body, once the host is seated and its puppet wears the skin, and sends the host that one word.
// `rig: VERDICT skin-muffle`, said by the host alone: PASS after five looks and the word when no body blocks the channel,
// FAIL at the first that does. A state that did not come within its bound, a view that did not turn, or a line the driver's
// body never stood on is INVALID. Red: skin_muffle_red, the body left as the game made it: FAIL only when a look of the
// host's and slot 1's word both block, else INVALID. The host gets off and takes its own skin back at every ending.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::skin_muffle_drill {

// Game thread, once per pump tick; a single latched read when off.
void Tick(coop::net::Session* session);

// Back to the first step.
void OnDisconnect();

}  // namespace coop::dev::skin_muffle_drill
