// coop/printer_model/printer_model.cpp -- see coop/printer_model/printer_model.h: the registration and the lifecycle.

#include "coop/printer_model/printer_model.h"

#include "printer_model_detail.h"

#include "coop/content_fetch/content_fetch.h"
#include "coop/content_policy/host_list.h"
#include "coop/content_policy/host_offer.h"
#include "coop/content_policy/policy.h"
#include "coop/net/refusal_tally.h"
#include "coop/printer_model/model_file.h"
#include "coop/printer_model/model_rows.h"
#include "coop/printer_model/model_worker.h"
#include "ue_wrap/core/paths.h"
#include "ue_wrap/engine/world_identity.h"

#include <climits>

namespace coop::printer_model {
namespace {

namespace CF = coop::content_fetch;
namespace CP = coop::content_policy;

coop::net::Session* g_session = nullptr;       // game thread
coop::net::RefusalTally g_tally{"printer_model"};  // game thread
bool g_worldListening = false;                     // game thread: taken on the first ticks, not at boot

// A guest's rows go with its world: a join sends them again. A host's stand.
void OnWorldReplaced() noexcept { detail::guest::Clear(); }

void OnPolicyChange(CP::Kind kind) {
    if (kind == CP::Kind::Models) detail::guest::OnPolicyChange();
}

}  // namespace

namespace detail {

Tree& WorkTree() {
    // Never destroyed: the worker may still use it as the process ends, and the lock goes with the process.
    static Tree* const tree = new Tree;
    return *tree;
}

std::filesystem::path WorkRoot() {
    const std::wstring& data = ue_wrap::paths::ModDataDir();
    return data.empty() ? std::filesystem::path() : std::filesystem::path(data) / L"printer_models";
}

coop::net::Session* Sess() { return g_session; }

}  // namespace detail

void Install() {
    CF::KindRow row;
    row.number = kFileKind;
    row.largest = kFileMaxBytes;
    row.check = &detail::guest::Check;
    row.land = &detail::guest::Land;
    row.told = &detail::guest::Told;
    row.sizeOf = &detail::host::SizeOf;
    row.bytesOf = &detail::host::BytesOf;
    row.holds = &detail::guest::Holds;
    row.readyOf = &detail::host::ReadyOf;
    CF::Register(row);
    CP::host_offer::RegisterHostOffer(CP::Kind::Models, &detail::host::HasOffer);
    CP::host_list::Register(CP::Kind::Models, &detail::host::AllAnnounced);
    CP::OnChange(&OnPolicyChange);
    if (const std::filesystem::path root = detail::WorkRoot(); !root.empty())
        worker::Post([root] { Tree::Sweep(root); });
}

void Tick(coop::net::Session& session) {
    g_session = &session;
    if (!g_worldListening) g_worldListening = ue_wrap::world_identity::AddWorldChangeListener(&OnWorldReplaced);
    worker::Drain();
    detail::host::Tick();
    g_tally.Flush(coop::net::RefusalTally::Clock::now());
}

void OnLastPeerLeft() { detail::host::OnLastPeerLeft(); }

void OnSessionEnd() {
    detail::host::Clear();
    detail::guest::Clear();
    worker::Post([] { detail::WorkTree().Empty(); });
}

void Want(uint64_t hash, const std::wstring& name, const std::filesystem::path& dir) {
    detail::host::Want(hash, name, dir);
}

namespace dev {
void SetForge(ForgeFn fn) { detail::host::SetForge(fn); }
std::vector<std::string> RefusedRules() { return detail::guest::RefusedRules(); }
}  // namespace dev

void SendRows(int slot) { detail::host::SendRows(slot); }

Standing StandingOf(uint64_t hash, const std::wstring& name) { return detail::guest::StandingOf(hash, name); }
void OnStandingChange(StandingFn fn) { detail::guest::OnStandingChange(fn); }
void SetOwnFolder(OwnFolderFn fn) { detail::guest::SetOwnFolder(fn); }
void OnListEnd() { detail::guest::OnListEnd(); }

void OnRow(int senderSlot, bool isClient, const void* payload, size_t len) {
    coop::net::PrinterModelRowPayload row{};
    if (!AcceptRow(isClient, senderSlot, payload, len, row)) {
        g_tally.Note(static_cast<uint8_t>(senderSlot >= 0 && senderSlot <= UINT8_MAX ? senderSlot : 0),
                     "a printer model row the wrong way, of the wrong length or out of bounds",
                     coop::net::RefusalTally::Clock::now());
        return;
    }
    detail::guest::OnRow(row);
}

}  // namespace coop::printer_model
