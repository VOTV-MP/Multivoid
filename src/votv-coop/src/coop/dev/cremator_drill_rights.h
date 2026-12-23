// coop/dev/cremator_drill_rights.h -- the cremator drill's cremate-rights arms (cremator_drill_rights.cpp): what the
// drill's own file hands over to. Private to coop/dev.

#pragma once

namespace coop::dev::cremator_drill {

// Runs this peer's half, by the role the config says. `burnOnly` leaves out the trip that is let go at the landing and
// runs the burnt one alone (cremate-rights-burn). The drill thread.
void RunRights(bool burnOnly);

}  // namespace coop::dev::cremator_drill
