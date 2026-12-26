// coop/dev/sound_device_drill.h -- [dev] the drill of the sound device ids kept for the game (the sound_device_drill row;
// ue_wrap/engine/sound_device_ids).
//
// Every device id the system hands the game lies in a page that is given back when the listing returns. With our copy the
// game gets its list of microphones and the host says 'rig: VERDICT sound-devices PASS'. The red arm hands out no copy,
// and the game must die on its audio thread as the world loads: a list that arrives there is a FAIL. Dev only; game thread.

#pragma once

#include "ue_wrap/engine/sound_device_ids.h"

namespace coop::dev::sound_device_drill {

// What the boot arms, from the row.
ue_wrap::sound_device_ids::Drill Armed();

void Tick();

}  // namespace coop::dev::sound_device_drill
