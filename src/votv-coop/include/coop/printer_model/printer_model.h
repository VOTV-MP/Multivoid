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
#include <vector>

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::printer_model {

class Tree;
struct Converted;

inline constexpr uint8_t kFileKind = static_cast<uint8_t>(coop::content_policy::Kind::Models);

// Once, at boot, before any session: registers the kind and sweeps what dead processes left in the work area.
void Install();
// Each tick of a running session, before the content policy's host list: results from the worker, rows still to send.
void Tick(coop::net::Session& session);
// The session ended: every row and the work area's files go.
void OnSessionEnd();
// HOST: the last guest left. Bytes read for a guest go and queued conversions are not started; rows and made files stay.
void OnLastPeerLeft();

// Where a model a job or a printed object names stands on this guest.
struct Standing {
    enum class Where : uint8_t {
        Own,   // the player's own folder is the host's
        Host,  // the host's file is written out: the game loads `name` with `root` as its asset folder
        Box,   // neither, or not known yet
    };
    Where where = Where::Box;
    std::filesystem::path root;
};
using StandingFn = void (*)(uint64_t hash, const std::wstring& name);
using OwnFolderFn = std::filesystem::path (*)(const std::wstring& name);

// CLIENT: where the model `name` of the folder hash `hash` stands. The first call of a (hash, name) names it: the check of
// the player's own folder starts, and the host's row of the hash is offered for download unless the folder is the host's.
Standing StandingOf(uint64_t hash, const std::wstring& name);
// `fn` is told on the game thread when the standing of a named (hash, name) may have moved: its check ended, its model
// was written out, or the content policy changed what may show. Registering the same function again is a no-op.
void OnStandingChange(StandingFn fn);
// Boot: how this player's own folder of a model name is found, "" when there is none.
void SetOwnFolder(OwnFolderFn fn);
// CLIENT: the host's ContentListEnd: passed on to the content policy once no own folder is being checked.
void OnListEnd();

// HOST: a job or a printed object carries `hash`, taken just now or earlier from the folder `dir` of the model `name`,
// while a peer is connected. A hash with no row, not converting and not given up on, is converted.
void Want(uint64_t hash, const std::wstring& name, const std::filesystem::path& dir);
// HOST: every row, to a joiner, ahead of its printed objects.
void SendRows(int slot);

// CLIENT: a PrinterModelRow as it arrived; judged here before any use.
void OnRow(int senderSlot, bool isClient, const void* payload, size_t len);

// [dev] The model drill's seams (coop/dev/printer_model_drill).
namespace dev {
// HOST: told each made file on the worker, before its row; it may put other bytes in its place. Game thread sets it once.
using ForgeFn = void (*)(const std::wstring& name, Tree& tree, Converted& made);
void SetForge(ForgeFn fn);
// CLIENT: the rule of each model file refused since the session began, as the log says it. Game thread.
std::vector<std::string> RefusedRules();
}  // namespace dev

}  // namespace coop::printer_model
