// coop/printer_model/printer_model.h -- the 3D printer's models as a kind of custom content: a guest without the host's
// copy of a model is given the host's, as one checked file (coop/printer_model/model_file). The host makes the file of a
// model that a print job or a printed object names, tells every guest its row (PrinterModelRow) and serves it through
// coop/content_fetch; the file work runs on the module's worker. A host with no guest reads and converts nothing.
// Game thread.
#pragma once

#include "coop/printer_model/model_kind.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace coop::printer_model {

// Once, at boot, before any session: registers the kind and its lane (coop/content_policy/content_lanes: the tick, the
// PrinterModelRow message, the end of the host's list, the session's end, the last guest's leaving) and sweeps what dead
// processes left in the work area.
void Install();

// CLIENT: where the model `name` of the folder hash `hash` stands. The first call of a (hash, name) names it: the check of
// the player's own folder starts, and the host's row of the hash is offered for download unless the folder is the host's.
Standing StandingOf(uint64_t hash, const std::wstring& name);
// `fn` is told on the game thread when the standing of a named (hash, name) may have moved: its check ended, its model
// was written out, or the content policy changed what may show. Registering the same function again is a no-op.
void OnStandingChange(StandingFn fn);
// Boot: how this player's own folder of a model name is found, "" when there is none.
void SetOwnFolder(OwnFolderFn fn);

// HOST: a job or a printed object carries `hash`, taken just now or earlier from the folder `dir` of the model `name`,
// while a peer is connected. A hash with no row, not converting and not given up on, is converted.
void Want(uint64_t hash, const std::wstring& name, const std::filesystem::path& dir);
// HOST: every row, to a joiner, ahead of its printed objects.
void SendRows(int slot);

// [dev] The model drill's seams (coop/dev/printer_model_drill).
namespace dev {
void SetForge(ForgeFn fn);
// CLIENT: the rule of each model file refused since the session began, as the log says it. Game thread.
std::vector<std::string> RefusedRules();
}  // namespace dev

}  // namespace coop::printer_model
