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

#include "coop/net/bulk/bulk_types.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::content_fetch {

// A file's id: the SHA-256 of its bytes.
inline constexpr size_t kIdBytes = 32;
using Id = std::array<uint8_t, kIdBytes>;

struct IdHash {
    size_t operator()(const Id& id) const {
        uint64_t head = 0;
        std::memcpy(&head, id.data(), sizeof(head));
        return static_cast<size_t>(head * 0x9E3779B97F4A7C15ull);
    }
};

// An id as one kind knows it: the same bytes under two kinds are two files, each checked by its own.
struct FileKey {
    uint8_t kind = 0;
    Id      id{};
    bool operator==(const FileKey& o) const { return kind == o.kind && id == o.id; }
};
struct FileKeyHash {
    size_t operator()(const FileKey& k) const { return IdHash{}(k.id) ^ k.kind; }
};

// What a kind's Check made of the bytes: the product Land gets, or the rule they broke (a static string).
struct Checked {
    std::shared_ptr<void> product;
    const char*           refusal = nullptr;
};

// What Land did with a product: it holds it, it has no room for it now (RoomCame), or it will never take it.
enum class Landed : uint8_t { Kept, NoRoom, Refuse };

// How an ask ended without landing, or a stream nobody asked for.
enum class Told : uint8_t { Retried, Denied, Refused, Unasked };

// What the host's kind gives out for an id.
enum class Source : uint8_t { Bytes, NeverAnnounced, NoLongerKept };
struct Given {
    Source                   source = Source::NeverAnnounced;
    coop::net::bulk::BytesPtr bytes;   // set with Source::Bytes
};

// What a kind registers.
struct KindRow {
    uint8_t  number = 0;    // the content policy kind's number, also on the wire
    uint32_t largest = 0;   // the largest file of the kind: a larger one is never asked for
    // A worker. Pure; the bytes hash to the id already.
    Checked (*check)(const Id& id, const uint8_t* bytes, size_t len) = nullptr;
    // Game thread. Gets the product, never the bytes.
    Landed (*land)(const Id& id, void* product) = nullptr;
    // Game thread: the kind's tally and its drill. `rule` is a static string.
    void (*told)(Told what, const Id& id, const char* rule) = nullptr;
    // Game thread, on the host.
    Given (*bytesOf)(const Id& id) = nullptr;
};

// Why the host will not answer an ask.
enum class DenyWhy : uint8_t { NeverAnnounced = 0, NoLongerKept = 1, SendFailed = 2 };
inline constexpr uint8_t kDenyWhyMax = static_cast<uint8_t>(DenyWhy::SendFailed);

// How the two messages leave: a client's ask to the host, and the host's denial to one slot. With none set nothing is
// asked. `want` answers false when the message could not leave.
struct Wire {
    bool (*want)(coop::net::Session& session, uint8_t kind, const Id& id) = nullptr;
    void (*deny)(coop::net::Session& session, int slot, uint8_t kind, const Id& id, DenyWhy why) = nullptr;
};

// A kind's counts since the last world change, for the transfer line.
struct Counts {
    uint32_t asked = 0;    // asks sent and not denied
    uint32_t landed = 0;   // arrived whole
    uint32_t failed = 0;   // refused or broken after the ask
    uint64_t bytesAsked = 0;
    uint64_t bytesLanded = 0;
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
