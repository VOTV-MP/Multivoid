// coop/dev/skin_muffle_drill.h -- [dev] a skin's body muffles no sound (the skin_muffle_drill row, on the host and slot 1).
// The HOST, 20 s after slot 1's world is ready, puts on a kerfur skin, takes the driver's seat of an ATV beside it and
// turns the view five ways. At each it traces from the camera to the ATV's engine sound and asks what stands there whether
// it blocks the sound occlusion channel. SLOT 1 reads the same of the host's body as it sees it, once the host is seated.
// `rig: VERDICT skin-muffle`, said by each: PASS when no body blocks the channel, FAIL when one does. A seat, a skin or a
// body that did not come, a view that did not turn, or a line the driver's body never stood on is INVALID. Red:
// skin_muffle_red, the body left as the game made it. The host's own skin choice is put back at the end.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::skin_muffle_drill {

// Game thread, once per pump tick; a single latched read when off.
void Tick(coop::net::Session* session);

// Back to the first step.
void OnDisconnect();

}  // namespace coop::dev::skin_muffle_drill
