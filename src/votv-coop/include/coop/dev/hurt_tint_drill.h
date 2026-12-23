// coop/dev/hurt_tint_drill.h -- [dev] the hurt tint judged on the other player's body. Row `hurt_tint_drill`
// (VOTVCOOP_HURT_TINT_DRILL) = off | on | red; two players. The HOST does and judges everything on its puppet of the
// guest, hitting it through the puppet's own SetVitals; the guest only stands there and no signal crosses the wire.
// It records every slot of both body meshes, hits, reads what each slot shows and the pixels of the targets, and reads
// the slots again once the red fell; then a skin changed under the red, a picture that is not square, a skin with holes,
// a white skin, and night. Red: the tint leaves the picture parameter alone, so the first slot check fails. A wrong state is FAIL the
// moment it is read; a step's own bound is INVALID. Verdict `rig: VERDICT hurt-tint ...`; pictures as
// `rig: SHOT-READY hurttint-N`. Game thread.
#pragma once

namespace coop::net { class Session; }

namespace coop::dev::hurt_tint_drill {

// One step per frame tail; nothing while the row is off, or on a guest.
void Tick(const coop::net::Session* session);

}  // namespace coop::dev::hurt_tint_drill
