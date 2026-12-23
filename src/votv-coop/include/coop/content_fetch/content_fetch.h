// coop/content_fetch/content_fetch.h -- a file of custom content, asked of the host by its SHA-256, checked and handed to
// the kind that wanted it. One ask gets exactly one answer, a stream or a denial, and while it has none no second ask goes
// out for that id in that world, whatever the player switches. A file this PC kept (coop/content_store) is read instead of
// asked for, and judged by the same check. A kind registers what only it knows (KindRow) and says which ids it wants; the
// states, the four slots over all kinds, the retries, the refused ids and the charge are this module's.
// What of the named files may be downloaded is the book's too: a yes to a window covers the files that window listed.
//
// The precedents. MTA names a resource file with its checksum and size and the client asks only for what it lacks
// (CPacketHandler.cpp:5280-5299, CDownloadableResource.cpp:48,63). A file that will not come makes MTA disconnect
// (CResourceFileDownloadManager.cpp:137-147,351); here the game goes on without it, content is decoration. Source keeps
// custom files under their hash across servers (c_te_playerdecal.cpp:182, CRC-32; SHA-256 here, since a second file of
// the same CRC can be made at will) and checks size, header and a full decode before use (custom_texture_cache.cpp:368-383).
// MTA checks a named path lies under its root (CPacketHandler.cpp:5225-5237); here the server never names a path.
//
// Game thread, except where a member of KindRow says otherwise.

#pragma once

#include "coop/content_fetch/fetch_types.h"

#include <cstddef>
#include <cstdint>

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::content_fetch {

// ---- the module's life ----

// Once, at boot: the store of kept files starts, at the bound of the row `content.keep`, and follows the row.
void Init();
// Once per kind, at boot, before any session.
void Register(const KindRow& row);
void Install(coop::net::Session* session);
// Each tick, after the bulk transfer's drain: what was read or ended is taken and told, kept files are read and the asks go
// out, one product lands, the host serves.
void Tick();
void OnPeerLeft(int slot);
// The connection ended: everything goes, the refused ids and the charge too.
void OnDisconnect();

// ---- a client's wishes: only for an id the kind does not hold and that does not collide with one it holds ----

// I want this. Free to repeat: on a living entry it does nothing.
void Need(uint8_t kind, const Id& id, uint32_t bytes);
// The host named it (again): Need, and a denied entry is opened. The file joins the book of what the host named, which
// decides what a yes given to a window's list lets be downloaded.
void Announced(uint8_t kind, const Id& id, uint32_t bytes);
// The host named a file this peer holds already: it joins the book, and nothing is asked.
void Named(uint8_t kind, const Id& id, uint32_t bytes);
// Nobody here wants it, and no row names it.
void Forget(uint8_t kind, const Id& id);
// One thing of the kind was let go: the oldest entry that found no room may try again.
void RoomCame(uint8_t kind);
bool Refused(uint8_t kind, const Id& id);
Counts CountsOf(uint8_t kind);
// No slot is held and nothing moves until something changes: what is wanted was read, downloaded or must wait.
bool Quiet();

// ---- the wire's arrivals ----

void OnWant(int slot, uint8_t kind, const Id& id);   // host
void OnDeny(uint8_t kind, const Id& id, DenyWhy why);   // client
// A FileWant, FileDeny or ContentListEnd dropped at the dispatcher (the wrong way, length or reason), for the module's
// tally. `why` is a static string.
void NoteWireRefusal(int senderSlot, const char* why);

// ---- what the picture drill's judge reads, over all kinds ----

struct Tallies {
    size_t   waiting = 0;        // wanted, no ask out
    size_t   outstanding = 0;    // the slots taken: being read, asked for, or waiting to land
    uint32_t wantsSent = 0;
    uint32_t denialsTaken = 0;   // denials that ended an ask
    uint32_t denialsOwed = 0;    // host: denials decided, sent or not
};
Tallies TalliesNow();

// ---- the host ----

// The id is on its way to a slot: its bytes are not to be let go yet. One that only waits in a queue may go, and its ask is
// then denied as no longer kept, so a guest's queue never holds the host's cache.
bool IsServing(uint8_t kind, const Id& id);

// The boot selftest, on its own instances. Once per process; a later call returns the first verdict silently.
bool RunSelftest();

}  // namespace coop::content_fetch
