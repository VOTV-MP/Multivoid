// coop/dev/pack_probe.h -- [dev] four measurements of what putting on a backpack does on a live world (pack_probe=1 on
// both peers, a fresh host world). The host stands filled backpacks before the client's puppet: A with two drives, B
// with a gem box of three floppies, C with one drive, D with one floppy. The CLIENT measures, one `pack_probe: M<n>`
// line each:
//   M1  B's record with its contents, captured from the client's mirror, given back through PlaceNested and
//       AddEquipment once the host has ended B, then taken off by the game's RemoveEquipment.
//   M2  whether a script_gate watch sees equip() by the pack's "equip" option (C) and by its "open" option with the
//       run key down (D), and which function called it.
//   M4  A's equip() cancelled by the gate and A ended by the host: how soon the client's copy goes, whether it is made
//       again in ten seconds, and the mod's warnings and errors.
//   M3  B's record written into a full inventory the way the join's apply writes it: kept for ten seconds, and after
//       the player's own updateEquipment.
// `rig: VERDICT pack-probe PASS` when all four have an answer, whatever it is; INVALID at the step not measured.
// Run: mp.py smoke --host-fresh --config pack_probe=1 --done-marker "rig: VERDICT pack-probe PASS".

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::pack_probe {

// Advances this peer's steps; a latched read when off. Game thread.
void Tick(coop::net::Session* s);

// The session ended: the steps start over and the equip() watch is retired.
void OnDisconnect();

}  // namespace coop::dev::pack_probe
