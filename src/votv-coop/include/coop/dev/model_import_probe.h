// coop/dev/model_import_probe.h -- probe: what the game's importer does with a printer model (ini model_import_probe=off|on /
// env VOTVCOOP_MODEL_IMPORT_PROBE; the host alone, a fresh game). Needs rig_asset_folder (outside a rig it says INVALID) and
// the Custom Content rule (new_game_rules=customContent=1). Every model it reads is one it wrote under its own folder,
// <mod data>\dev\import_probe, named to the game by ue_wrap/devices/asset_folder_scope; it removes those files at the end.
// Its answers are the `model_import_probe: [case] ...` lines. It ends on `rig: VERDICT model_import_probe PASS` when every
// case was measured (a failed load is a measurement), else INVALID naming the unmeasured ones. A canon case whose two loads
// differ makes it FAIL, naming the first such case; the run still goes on to its end.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::model_import_probe {

// Advance the case in progress by one step. Every pump tick in a world. Game thread. A latched enum read when off.
void Tick(coop::net::Session* session);

// The session ended mid-run: the files written are removed and the probe starts over.
void OnDisconnect();

}  // namespace coop::dev::model_import_probe
