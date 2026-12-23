// coop/content_fetch/content_fetch.h -- a file of custom content, asked of the host by its SHA-256, checked and handed to
// the kind that wanted it. One ask gets exactly one answer, a stream or a denial, and while it has none no second ask goes
// out for that id, whatever the player switches. A kind registers what only it knows (KindRow) and says which ids it
// wants; the states, the four slots over all kinds, the retries, the refused ids and the charge are this module's.
//
// The precedents. MTA names a resource file with its checksum and size and the client asks only for what it lacks
// (CPacketHandler.cpp:5280-5299, CDownloadableResource.cpp:48,63). A file that will not come makes MTA disconnect
// (CResourceFileDownloadManager.cpp:137-147,316); here the game goes on without it, content is decoration. Source keeps
// custom files under their hash across servers (c_te_playerdecal.cpp:182, CRC-32; SHA-256 here, since a second file of
// the same CRC can be made at will) and checks size, header and a full decode before use (custom_texture_cache.cpp:368-383).
// MTA checks a named path lies under its root (CPacketHandler.cpp:5225-5237); here the server never names a path.
//
// Game thread, except where a member of KindRow says otherwise.

#pragma once

#include "coop/content_fetch/fetch_types.h"

#include <cstdint>

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::content_fetch {

// How the two messages leave: a client's ask to the host, and the host's denial to one slot. With none set nothing is
// asked. `want` answers false when the message could not leave.
struct Wire {
    bool (*want)(coop::net::Session& session, uint8_t kind, const Id& id) = nullptr;
    void (*deny)(coop::net::Session& session, int slot, uint8_t kind, const Id& id, DenyWhy why) = nullptr;
};

// ---- the module's life ----

// Once per kind, at boot, before any session.
void Register(const KindRow& row);
void Install(coop::net::Session* session);
void SetWire(const Wire& wire);
// Each tick, after the bulk transfer's drain: what ended is told, the asks go out, one product lands, the host serves.
void Tick();
void OnPeerLeft(int slot);
// The connection ended: everything goes, the refused ids and the charge too.
void OnDisconnect();

// ---- a client's wishes: only for an id the kind does not hold and that does not collide with one it holds ----

// I want this. Free to repeat: on a living entry it does nothing.
void Need(uint8_t kind, const Id& id, uint32_t bytes);
// The host named it (again): Need, and a denied entry is opened.
void Announced(uint8_t kind, const Id& id, uint32_t bytes);
// Nobody here wants it.
void Forget(uint8_t kind, const Id& id);
// One thing of the kind was let go: the oldest entry that found no room may try again.
void RoomCame(uint8_t kind);
bool Refused(uint8_t kind, const Id& id);
Counts CountsOf(uint8_t kind);

// ---- the wire's arrivals ----

void OnWant(int slot, uint8_t kind, const Id& id);   // host
void OnDeny(uint8_t kind, const Id& id, DenyWhy why);   // client

// ---- the host ----

// The id waits in a slot's queue or is on its way to it: its bytes are not to be let go yet.
bool IsServing(uint8_t kind, const Id& id);

// The boot selftest, on its own instances. Once per process; a later call returns the first verdict silently.
bool RunSelftest();

}  // namespace coop::content_fetch
