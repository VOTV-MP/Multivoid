// coop/content_fetch/fetch_types.h -- what a file asked for by its hash is called and how an ask can end: the types a
// kind registers with, shared by the module's public face (content_fetch.h) and its parts.

#pragma once

#include "coop/net/bulk/bulk_types.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>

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

// How an ask ended without landing, or a stream nobody asked for. Denied: over with nothing failed, the host denied it or
// downloads were switched off before its stream began.
enum class Told : uint8_t { Retried, Denied, Refused, Unasked };

// Whether the host can hand a given-out file's bytes over now. Reading: it is still being read, ask again later. Gone: it
// cannot be had any more.
enum class Ready : uint8_t { Yes, Reading, Gone };

// What a kind registers.
struct KindRow {
    uint8_t  number = 0;    // the content policy kind's number, also on the wire
    uint32_t largest = 0;   // the largest file of the kind: a larger one is never asked for
    // A worker, or the store's thread for a kept file. Pure; the bytes hash to the id already.
    Checked (*check)(const Id& id, const uint8_t* bytes, size_t len) = nullptr;
    // Game thread. Gets the product, never the bytes.
    Landed (*land)(const Id& id, void* product) = nullptr;
    // Game thread: the kind's tally and its drill. `rule` is a static string.
    void (*told)(Told what, const Id& id, const char* rule) = nullptr;
    // Game thread, on the host: the size of the file the kind gives out for the id, 0 when it does not give it out. Cheap:
    // asked at each ask, at each try to start a stream and when the repeat memory is pruned.
    uint32_t (*sizeOf)(const Id& id) = nullptr;
    // Game thread, on the host: the file's bytes, asked for once, when its stream may go. Null: gone since.
    coop::net::bulk::BytesPtr (*bytesOf)(const Id& id) = nullptr;
    // Game thread, on a client: the kind has the file. Null: only the store of kept files knows.
    bool (*holds)(const Id& id) = nullptr;
    // Game thread, on the host: asked when the file's turn comes, before the upload share and bytesOf, and again while it
    // says Reading; the kind starts whatever read it needs by itself. Null: always Yes.
    Ready (*readyOf)(const Id& id) = nullptr;
};

// Why the host will not answer an ask.
enum class DenyWhy : uint8_t { NeverAnnounced = 0, NoLongerKept = 1, SendFailed = 2 };
inline constexpr uint8_t kDenyWhyMax = static_cast<uint8_t>(DenyWhy::SendFailed);

// A kind's counts since the last world change, for the transfer line.
struct Counts {
    uint32_t asked = 0;    // asks sent and not denied
    uint32_t landed = 0;   // arrived whole
    uint32_t failed = 0;   // refused or broken after the ask
    uint64_t bytesAsked = 0;
    uint64_t bytesLanded = 0;
};

}  // namespace coop::content_fetch
