// coop/dev/radio_haunt_drill.h -- [dev] the radio's hauntings on two peers (ini radio_haunt_drill / env VOTVCOOP_RADIO_HAUNT_DRILL),
// with the voice's test tone. Both carry a walkie-talkie and talk; the host sends each haunting by hand. `rig: VERDICT radio-haunt` is
// the client's and `radio-haunt-host` the host's. Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::radio_haunt_drill {

// Once per frame tail; one latched read when off.
void Tick(coop::net::Session* session);

}  // namespace coop::dev::radio_haunt_drill
