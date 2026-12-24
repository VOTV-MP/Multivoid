// coop/printer_model/printer_model.h -- the 3D printer's models as a kind of custom content: a guest without the host's
// copy of a model is given the host's, as one checked file (coop/printer_model/model_file). The host makes the file of a
// model that a print job or a printed object names, tells every guest its row (PrinterModelRow) and serves it through
// coop/content_fetch; the file work runs on the module's worker. A host with no guest reads and converts nothing.
// Game thread.
#pragma once

#include "coop/content_policy/content_kind.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::printer_model {

inline constexpr uint8_t kFileKind = static_cast<uint8_t>(coop::content_policy::Kind::Models);

// Once, at boot, before any session: registers the kind and sweeps what dead processes left in the work area.
void Install();
// Each tick of a running session, before the content policy's host list: results from the worker, rows still to send.
void Tick(coop::net::Session& session);
// The session ended: every row and the work area's files go. A host whose last guest left keeps them.
void OnSessionEnd();

// HOST: a job or a printed object carries `hash`, taken just now or earlier from the folder `dir` of the model `name`,
// while a peer is connected. A hash with no row, not converting and not given up on, is converted.
void Want(uint64_t hash, const std::wstring& name, const std::filesystem::path& dir);
// HOST: every row, to a joiner, ahead of its printed objects.
void SendRows(int slot);

// CLIENT: a PrinterModelRow as it arrived; judged here before any use.
void OnRow(int senderSlot, bool isClient, const void* payload, size_t len);

}  // namespace coop::printer_model
