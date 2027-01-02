// coop/dev/kerfus_wheel_drill.h -- [dev] the two-game drill of the plain kerfur's wheel (coop/creatures/kerfus_wheel), the
// row kerfus_wheel_drill on the host and client 1. The host leads and says 'rig: VERDICT kerfus_wheel PASS|FAIL|INVALID'.
//   jump       the host's Kerfus, on, is set 15 m off: the guest's copy goes there and its wheel with it.
//   host       off, the host takes it by the wheel and walks 4 m: the guest's copy came along.
//   record     on, the guest holds it by the wheel and the host's record of it waits there; the host turns it off, the
//              guest lets go, and at the record's land its copy is still off.
//   guest      the guest takes its copy by the wheel and walks 4 m: the host's came along, and the host knows whose hand has it.
//   guest_on   the same of a Kerfus that is on, which the host drives.
// A take is reached by the director's walk to a stand a route reaches, and the walks with the wheel are its straight
// walks. Reds: kerfus_wheel_red hold, seat; for record, fieldmask_client_keep_off on the guest.

#pragma once

namespace coop::dev::kerfus_wheel_drill {

void Start();  // its thread

}  // namespace coop::dev::kerfus_wheel_drill
