// coop/server_skins/server_skins_detail.h (the src tree, private) -- what the module's files share: server_skins (the
// registration and the lifecycle), server_skins_host (the file given out) and server_skins_guest (the row and the file
// received). Nothing outside coop/server_skins includes it.

#pragma once

#include "coop/content_fetch/fetch_types.h"
#include "coop/content_policy/content_kind.h"
#include "coop/net/refusal_tally.h"
#include "coop/player/file_skin_source.h"
#include "coop/server_skins/skin_row.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::server_skins::detail {

inline constexpr uint8_t kKind = static_cast<uint8_t>(coop::content_policy::Kind::Skins);

namespace host {
void Tick(coop::net::Session& session);
void SendJoin(int slot);
void OnLastPeerLeft();
void Clear();
// coop/player/local_body's two calls about a pick, and the library's about a walk that ended.
void OnPicked(const std::string& name);
void OnAnnounced();
void OnWalkEnd();
// The seam's answers about this player's own file.
std::string SharedId(const std::string& name);
bool OnlyMine(const std::string& name);
// The content modules' answers.
uint32_t SizeOf(const Id& id);
coop::content_fetch::Ready ReadyOf(const Id& id);
coop::net::bulk::BytesPtr BytesOf(const Id& id);
bool HasOffer();
bool AllAnnounced();
// [dev]
bool Entry(Id& id);
uint32_t SaidShared();
uint32_t SaidAdult();
}  // namespace host

namespace guest {
void OnRow(const Row& row);
void WorldReplaced();
void Clear();
// The seam's answers about the server's skin.
std::string RowTitle(const std::string& name);  // any thread
bool RowStands(std::span<const uint8_t> id);
coop::file_skins::Answer Ask(const std::string& name);
// The content modules' answers.
coop::content_fetch::Checked Check(const Id& id, const uint8_t* bytes, size_t len);  // a worker or the store's thread
coop::content_fetch::Landed Land(const Id& id, void* product);
void Told(coop::content_fetch::Told what, const Id& id, const char* rule);
bool Holds(const Id& id);
// [dev]
bool StandingRow(Id& id, bool& held);
coop::net::RefusalTally& Tally();  // the module's tally of what is only counted; game thread
std::string DeniedRule();
std::string RefusedRule();
bool RefusedAsAdult();
}  // namespace guest

}  // namespace coop::server_skins::detail
