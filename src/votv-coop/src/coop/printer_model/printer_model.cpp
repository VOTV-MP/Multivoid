// coop/printer_model/printer_model.cpp -- see coop/printer_model/printer_model.h: the registration and the lifecycle.

#include "coop/printer_model/printer_model.h"

#include "printer_model_detail.h"

#include "coop/content_fetch/content_fetch.h"
#include "coop/content_policy/content_lanes.h"
#include "coop/content_policy/host_list.h"
#include "coop/content_policy/host_offer.h"
#include "coop/content_policy/policy.h"
#include "coop/net/refusal_tally.h"
#include "coop/printer_model/model_file.h"
#include "coop/printer_model/model_rows.h"
#include "coop/printer_model/model_worker.h"
#include "ue_wrap/engine/world_identity.h"

#include <climits>

namespace coop::printer_model {
namespace {

namespace CF = coop::content_fetch;
namespace CP = coop::content_policy;

coop::net::RefusalTally g_tally{"printer_model"};  // game thread
bool g_worldListening = false;                     // game thread: taken on the first ticks, not at boot

// A guest's rows go with its world: a join sends them again. A host's stand.
void OnWorldReplaced() noexcept { detail::guest::Clear(); }

void OnPolicyChange(CP::Kind kind) {
    if (kind == CP::Kind::Models) detail::guest::OnPolicyChange();
}

// ---- the kind's lane (coop/content_policy/content_lanes) ----

// Each tick of a running session: results from the worker, rows still to send.
void LaneTick(coop::net::Session& session) {
    detail::SetSess(&session);
    if (!g_worldListening) g_worldListening = ue_wrap::world_identity::AddWorldChangeListener(&OnWorldReplaced);
    worker::Drain();
    detail::host::Tick();
    g_tally.Flush(coop::net::RefusalTally::Clock::now());
}

// The session ended: every row and the work area's files go.
void LaneSessionEnd() {
    detail::host::Clear();
    detail::guest::Clear();
    worker::Post([] { detail::WorkTree().Empty(); });
}

// PrinterModelRow as it arrived, judged here before any use.
void LaneRow(coop::net::ReliableKind, int senderSlot, bool isClient, const void* payload, size_t len) {
    coop::net::PrinterModelRowPayload row{};
    if (!AcceptRow(isClient, senderSlot, payload, len, row)) {
        g_tally.Note(static_cast<uint8_t>(senderSlot >= 0 && senderSlot <= UINT8_MAX ? senderSlot : 0),
                     "a printer model row the wrong way, of the wrong length or out of bounds",
                     coop::net::RefusalTally::Clock::now());
        return;
    }
    detail::guest::OnRow(row);
}

}  // namespace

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
    CP::content_lanes::Lane lane;
    lane.tick = &LaneTick;
    lane.onListEnd = &detail::guest::OnListEnd;  // held while a guest's own model folders are checked, then the policy's
    lane.onSessionEnd = &LaneSessionEnd;
    lane.onLastPeerLeft = &detail::host::OnLastPeerLeft;  // bytes read for a guest go; rows and made files stay
    lane.rowKind = coop::net::ReliableKind::PrinterModelRow;
    lane.onRow = &LaneRow;
    CP::content_lanes::Register(CP::Kind::Models, lane);
    if (const std::filesystem::path root = detail::WorkRoot(); !root.empty())
        worker::Post([root] { Tree::Sweep(root); });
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

}  // namespace coop::printer_model
