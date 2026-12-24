// coop/dev/pose_forge.h -- [dev] A CLIENT CLAIMS A PLACE IT IS NOT AT (helper_pose_forge=under|air; off unless set, and
// only in a process the test rig started). What this client sends is moved 500 m down or 50 m up while the forgery is
// on; its body stays where it is. The changed client the host's test of a guest's place (coop/player/firm_ground) is
// for, as coop/dev/helper_drill plays it.

#pragma once

#include <string>

namespace coop::net { struct PoseSnapshot; }

namespace coop::dev::pose_forge {

// The row's kind in this process: "under", "air", or "off" (unset, or not a rig process).
const std::string& Kind();

// The forgery of the row's kind on or off. False when asked on while the kind is off. Game thread.
bool Set(bool on);

// The pose to send: `real` itself while no forgery is on, else a copy at the claimed height with no base. Game thread.
const coop::net::PoseSnapshot& Claimed(const coop::net::PoseSnapshot& real);

}  // namespace coop::dev::pose_forge
