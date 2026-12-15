// coop/dev/radar_mods_drill.h -- [dev] the radar panel's module slots are the host's (coop/interactables/radar_mods_sync).
//
// Three peers, the same row on each (radar_mods_drill). The host plugs a colour module into its radar's first slot by the radar's
// own setUpgSlot once the first client (the asker) is world ready; the asker's copy must show it at the host's word, and the second
// client (the witness), joining after, must show it from its connect replay. The asker then sends a pull of the module from where it
// stands, at least 15 m off, which the host must refuse as out of reach; it walks to the radar with the director and presses the
// game's own pull, which its gate cancels and asks: the host runs it, its slot empties, and both clients' copies must empty. The host
// plugs a second module between the witness's save cut and its world-ready, which the witness must show from its connect replay
// alone. Last, the host drops a module before the radar; the asker grabs it, turns its view to the third slot and lets it go, and
// the host's copy must plug it while no client copy plugs it itself. The host says rig: VERDICT radar-mods. Reds:
// radar_mods_state_off (the asker misses the plug), radar_mods_snapshot_off (the witness misses the join's plug),
// radar_mods_reach_off (the forged pull runs), radar_mods_ask_off (the asker's pull asks nothing) and radar_mods_plug_off (the
// asker's copy plugs the dropped module itself). Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::radar_mods_drill {

void Tick(coop::net::Session* session);
void OnDisconnect();

}  // namespace coop::dev::radar_mods_drill
