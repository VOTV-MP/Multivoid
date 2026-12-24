// coop/printer_model/printer_model_detail.h (the src tree, private) -- what the kind's files share: printer_model (the
// registration and the lifecycle), model_work (the work area and the session), printer_model_host (the files the host
// makes and gives out) and printer_model_guest (the files a guest takes). Nothing outside coop/printer_model includes it.

#pragma once

#include "coop/content_fetch/fetch_types.h"
#include "coop/net/protocol.h"
#include "coop/printer_model/model_kind.h"
#include "coop/printer_model/model_tree.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::printer_model::detail {

using coop::content_fetch::Id;

// The work area, <mod data>/printer_models/<process>/: the module's worker alone touches it.
Tree& WorkTree();
// <mod data>/printer_models, "" with no data folder. Game thread.
std::filesystem::path WorkRoot();
// The session of the last tick, null before one. Game thread.
coop::net::Session* Sess();
// The kind's tick hands its session in. Game thread.
void SetSess(coop::net::Session* session);

namespace host {
void SetForge(coop::printer_model::dev::ForgeFn fn);
void Want(uint64_t hash, const std::wstring& name, const std::filesystem::path& dir);
void SendRows(int slot);
void Tick();
void OnLastPeerLeft();
void Clear();
uint32_t SizeOf(const Id& id);
coop::net::bulk::BytesPtr BytesOf(const Id& id);
coop::content_fetch::Ready ReadyOf(const Id& id);
bool HasOffer();
bool AllAnnounced();
}  // namespace host

namespace guest {
Standing StandingOf(uint64_t hash, const std::wstring& name);
void OnStandingChange(StandingFn fn);
void SetOwnFolder(OwnFolderFn fn);
void OnPolicyChange();
void OnRow(const coop::net::PrinterModelRowPayload& row);
void OnListEnd();
coop::content_fetch::Checked Check(const Id& id, const uint8_t* bytes, size_t len);  // a worker or the store's thread
coop::content_fetch::Landed Land(const Id& id, void* product);
void Told(coop::content_fetch::Told what, const Id& id, const char* rule);
bool Holds(const Id& id);
std::vector<std::string> RefusedRules();
void Clear();
}  // namespace guest

}  // namespace coop::printer_model::detail
