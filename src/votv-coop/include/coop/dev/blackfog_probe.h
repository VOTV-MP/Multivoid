// coop/dev/blackfog_probe.h -- [dev] the black fog drill (the blackfog_drill row and VOTVCOOP_CAN_DIR on both peers): the
// host rolls a black fog, and `rig: VERDICT blackfog PASS|FAIL|INVALID` says whether the client holds one too.
#pragma once

namespace coop::net { class Session; }

namespace coop::dev::blackfog_probe {

// Per frame. A latched read when the probe is off.
void Tick(coop::net::Session* session);

}  // namespace coop::dev::blackfog_probe
