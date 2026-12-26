// coop/dev/printer_model_drill.h -- drill: the host's 3D printer models cross to a guest and are judged by what the engine
// holds there (ini printer_model_drill=none|print|join|off|bad|late / env VOTVCOOP_PRINTER_MODEL_DRILL; BOTH peers, a fresh host,
// each peer its own rig_asset_folder with the guest's holding none of the host's models). Each arm ends on one
// `rig: VERDICT printer-model-drill PASS|FAIL|INVALID` line (coop/session/rig_verdict.h): the host says PASS, a peer says
// FAIL or INVALID where it is decided. Events and tick counts decide; a time bound only says INVALID. The peers pace each other
// with drill_chat lines and the guest is walked by the director. The drill writes its own models (pmd<process id>...) into the
// host's rig folder and takes them back at its end. Its arms are the row's help (config_registry_rows_dev_printer.inc).

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::printer_model_drill {

// Advance this peer's steps. Every pump tick in a world. Game thread. A latched enum read when off.
void Tick(coop::net::Session* session);

// The guest left or the session ended. The print arm's host keeps its place for the same guest's return.
void OnDisconnect();

}  // namespace coop::dev::printer_model_drill
