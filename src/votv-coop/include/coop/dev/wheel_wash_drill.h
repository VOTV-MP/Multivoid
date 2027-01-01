// coop/dev/wheel_wash_drill.h -- [dev] a loose ATV wheel is washed and repaired for every player (`[dev] wheel_wash_drill=1` on the host and
// slot 1; coop/props/prop_act_wheel). The host lays a wheel on open ground, dirties it and sends slot 1 to it. Slot 1 washes it with
// a sponge's own press (made stronger, so a few strokes do), then runs the wash with an empty hand, which the host must refuse; then
// the host washes it. Then the wheel is worn and repaired the same way: by slot 1 with no toolbox, which the host must refuse, by slot 1
// with one, and by the host. After each act both copies must show the same value, changed or, for the refused one, not. The host says
// `rig: VERDICT wheelwash PASS|FAIL|INVALID`. Reds: wheel_wash_red. MUTATES the world. Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::wheel_wash_drill {

void Tick(coop::net::Session* session);

}  // namespace coop::dev::wheel_wash_drill
