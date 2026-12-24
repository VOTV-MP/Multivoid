// coop/dev/object_index_probe.h -- [dev] the object index's class callbacks reach a second listener beside the scan hub (the
// object_index_probe=classes row, on either peer). At its world-ready the probe adds a listener with class callbacks, counts the
// classes it meets at the add, then spawns one prop whose class has no instance yet (the first such row of the game's prop catalog)
// and reads the hub's counters across the class's appearance. `rig: VERDICT oiprobe-<host|client> PASS|FAIL|INVALID`, decided on
// events. The client says its word in the lobby chat; the host says its line after it has read it. Red arm: object_index_single_slot
// (the one-slot defect, where a later class listener silences every earlier one).
#pragma once

namespace coop::net { class Session; }

namespace coop::dev::object_index_probe {

// From the harness's boot: the index_share_off red arm takes the load's share away.
void OnBoot();

// Per frame. A latched read when the probe is off.
void Tick(coop::net::Session* session);

}  // namespace coop::dev::object_index_probe
