// coop/server_skins/server_skins.cpp -- see coop/server_skins/server_skins.h: the registration and the lifecycle.

#include "coop/server_skins/server_skins.h"

#include "server_skins_detail.h"

#include "coop/content_fetch/content_fetch.h"
#include "coop/content_policy/content_lanes.h"
#include "coop/content_policy/host_list.h"
#include "coop/content_policy/host_offer.h"
#include "coop/content_policy/policy.h"
#include "coop/net/refusal_tally.h"
#include "coop/player/file_skin_source.h"
#include "coop/player/local_body.h"
#include "coop/skin_file/skin_library.h"
#include "coop/skin_file/skin_maker.h"
#include "coop/skin_file/skin_shape.h"
#include "ue_wrap/engine/world_identity.h"

#include <climits>

namespace coop::server_skins {
namespace {

namespace CF = coop::content_fetch;
namespace CP = coop::content_policy;
namespace FS = coop::file_skins;

bool g_worldListening = false;                     // game thread: taken on the first ticks, not at boot

// A guest's row goes with its world: a join sends it again. A host's offer stands.
void OnWorldReplaced() noexcept { detail::guest::WorldReplaced(); }

void OnPolicyChange(CP::Kind kind) {
    if (kind != CP::Kind::Skins) return;
    if (!CP::MayShow(kind)) coop::skin_file::maker::ForgetServer();  // a build queued and not started is let go
    FS::ServerSkinChanged(FS::ServerChange::Row);                     // whether it may be shown moved
}

// ---- the kind's lane (coop/content_policy/content_lanes) ----

// Each tick: hosting's start, a row still to send and the tally.
void LaneTick(coop::net::Session& session) {
    if (!g_worldListening) g_worldListening = ue_wrap::world_identity::AddWorldChangeListener(&OnWorldReplaced);
    detail::host::Tick(session);
    detail::guest::Tally().Flush(coop::net::RefusalTally::Clock::now());
}

// The session ended, on either side: the offer, the row and the skin received go.
void LaneSessionEnd() {
    detail::host::Clear();
    detail::guest::Clear();
    detail::guest::Tally().Clear();
    coop::local_body::RemakeRecord();  // the file is given out no more
}

// SkinRow as it arrived, judged here before any use.
void LaneRow(coop::net::ReliableKind, int senderSlot, bool isClient, const void* payload, size_t len) {
    Row row;
    if (!AcceptRow(isClient, senderSlot, payload, len, row)) {
        detail::guest::Tally().Note(static_cast<uint8_t>(senderSlot >= 0 && senderSlot <= UINT8_MAX ? senderSlot : 0),
                     "a skin row the wrong way, of the wrong length or out of bounds",
                     coop::net::RefusalTally::Clock::now());
        return;
    }
    detail::guest::OnRow(row);
}

// The host's offer is judged again when the folder has been walked.
void OnSkinNews(coop::skin_file::library::News news) {
    if (news == coop::skin_file::library::News::WalkEnd) detail::host::OnWalkEnd();
}

}  // namespace

void Install() {
    CF::KindRow row;
    row.number = detail::kKind;
    row.largest = static_cast<uint32_t>(coop::skin_file::kMaxBytes);
    row.check = &detail::guest::Check;
    row.land = &detail::guest::Land;
    row.told = &detail::guest::Told;
    row.sizeOf = &detail::host::SizeOf;
    row.bytesOf = &detail::host::BytesOf;
    row.holds = &detail::guest::Holds;
    row.readyOf = &detail::host::ReadyOf;
    CF::Register(row);
    CP::host_offer::RegisterHostOffer(CP::Kind::Skins, &detail::host::HasOffer);
    CP::host_list::Register(CP::Kind::Skins, &detail::host::AllAnnounced);
    CP::OnChange(&OnPolicyChange);
    CP::content_lanes::Lane lane;
    lane.tick = &LaneTick;
    lane.sendJoin = &detail::host::SendJoin;              // the row that stands
    lane.onSessionEnd = &LaneSessionEnd;
    lane.onLastPeerLeft = &detail::host::OnLastPeerLeft;  // what the host offers stays
    lane.rowKind = coop::net::ReliableKind::SkinRow;
    lane.onRow = &LaneRow;
    CP::content_lanes::Register(CP::Kind::Skins, lane);
    FS::InstallServer({&detail::host::SharedId, &detail::host::OnlyMine, &detail::guest::RowTitle,
                       &detail::guest::RowStands, &detail::guest::Ask});
    coop::local_body::SetPickListener({&detail::host::OnPicked, &detail::host::OnAnnounced});
    coop::skin_file::library::Subscribe(&OnSkinNews);
}

namespace dev {
bool HostEntry(coop::content_fetch::Id& id) { return detail::host::Entry(id); }
bool GuestRow(coop::content_fetch::Id& id, bool& held) { return detail::guest::StandingRow(id, held); }
std::string DeniedRule() { return detail::guest::DeniedRule(); }
std::string RefusedRule() { return detail::guest::RefusedRule(); }
bool RefusedAsAdult() { return detail::guest::RefusedAsAdult(); }
uint32_t SaidShared() { return detail::host::SaidShared(); }
uint32_t SaidAdult() { return detail::host::SaidAdult(); }
}  // namespace dev

}  // namespace coop::server_skins
