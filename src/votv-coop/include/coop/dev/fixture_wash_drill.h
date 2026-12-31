// coop/dev/fixture_wash_drill.h -- [dev] how clean a sink, a shower and a toilet are is one for every player (`[dev]
// fixture_wash_drill=wash|join`; coop/interactables/surface_wash). wash, on the host and slot 1: the host sends slot 1 to the base
// bathroom's three in turn; it washes each with a sponge's own press (made stronger, so a few strokes do), runs the toilet's wash
// with an empty hand, which the host must refuse, and uses the toilet; then the host uses it. After each act both copies must
// agree. join, on all three: the host uses the toilet while slot 2 loads, and slot 2 must show its value. The host says
// `rig: VERDICT fixturewash PASS|FAIL|INVALID`. Reds: fixture_wash_red. MUTATES the world. Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::fixture_wash_drill {

void Tick(coop::net::Session* session);

}  // namespace coop::dev::fixture_wash_drill
