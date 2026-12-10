// coop/world/salt_rocket_ignite.h -- the salt rocket's second light verb. A rocket is a prop, so its `ignite` is every prop's
// (coop/props/prop_act_fire_ask: a client's light on it is asked of the host, which performs it); the rocket alone has a second
// verb, `attemptIgnite`, which the lighter calls before its `ignite` and which arms the fuse. A client's `attemptIgnite` on a
// rocket is the host's too: its PRE here hands the call to the same ask with verb 0, and the host runs the verb on its own copy,
// where the rocket's fire() claims the flight (coop/world/salt_rocket_flight). Game thread.

#pragma once

namespace coop::salt_rocket_ignite {

// Registers the watch on the rocket's `attemptIgnite` once for the process. Idempotent; called every load tick.
void Install();

// Whether `obj` is a salt rocket: its class is the loaded prop_saltrocket_C, compared by pointer. The class is looked
// up once and held under its listing identity. Game thread.
bool IsRocket(void* obj);

// A new world: the class held is dropped.
void OnWorldChange();

}  // namespace coop::salt_rocket_ignite
