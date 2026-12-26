// coop/net/bulk/bulk_wire.h -- the three messages of the bulk transfer: one large reliable stream of any
// registered type, in either direction. A BulkBegin announces it (what it is, how big, its checksum), BulkChunks
// carry its bytes in order, and the RECEIVER answers with one BulkEnd that says how it ended there; the sender may
// also end its own stream early with a BulkEnd of its own. All three ride the Transfer lane, in order, and are
// never relayed. The receiver that judges these fields is bulk_receive.h.
//
// MTA's latent transfer is the precedent for a typed header, an id per transfer and an in-order chunk stream
// (CLatentSendQueue.cpp, CLatentReceiver.cpp); divergence: the receiver names how
// every stream ended, and a stream is one of several registered types rather than one per connection.

#pragma once

#include <cstdint>

namespace coop::net::bulk {

// Data bytes of every chunk but a stream's last. 56 KiB plus the 8-byte chunk header stays inside the 16-bit
// payload length of a reliable message (65535).
inline constexpr uint32_t kBulkChunkBytes = 56u * 1024u;

// The Begin's free-form header bytes, read by the type's own sink (the Save's mode and sidecar length, the drill's
// leg and pattern).
inline constexpr unsigned kMetaBytes = 44;

// BulkBeginPayload::flags bit 0: the bytes on the wire are raw deflate, `rawBytes` long once inflated.
inline constexpr uint8_t kFlagDeflated = 0x01;

// BulkEndPayload::whose: the sender ends its own stream early, or the receiver ends one of the sender's.
inline constexpr uint8_t kWhoseSender = 0;
inline constexpr uint8_t kWhoseReceiver = 1;

// How a stream ended, as the receiver says it (and as a sender's handle reads it). Applied is the only success.
enum class Reason : uint8_t {
    Applied = 0,
    UnknownType = 1,
    Direction = 2,
    Bound = 3,
    Busy = 4,
    PreWorld = 5,
    Crc = 6,
    Inflate = 7,
    SinkRefused = 8,
    Abort = 9,
    Leaving = 10,
    World = 11,
    Malformed = 12,
};
inline constexpr uint8_t kReasonMax = 12;

// BulkBeginPayload::type, one number per customer; each registers its own row (bulk_types.h). 3 is the record type: a
// prop's save record or a container's contents past the blob lane's chunk ceiling, its lane named by meta byte 0
// (coop/props/record_feeder.h). 4 is the file type: one file of custom content asked for by its SHA-256, host to client
// only (file_type.h, coop/content_fetch). 5 is the player profile, both ways: meta byte 0 of the host's push is the number
// of containers that came back empty from a conversion, and bytes 1-4 are a hand-over's serial
// (coop/items/player_profile_stream). 8 is the album type: one photograph of the shared album, both ways, its number in
// the meta (coop/photo/album_sync). Type 0 is unused.
inline constexpr uint8_t kTypeSave = 1;
inline constexpr uint8_t kTypePicture = 2;
inline constexpr uint8_t kTypeRecord = 3;
inline constexpr uint8_t kTypeFile = 4;
inline constexpr uint8_t kTypeProfile = 5;
inline constexpr uint8_t kTypeDevHigh = 6;
inline constexpr uint8_t kTypeDevLow = 7;
inline constexpr uint8_t kTypeAlbum = 8;

// Which of the three messages a send callback is handed (the session maps them to its reliable kinds).
enum class WireKind : uint8_t { Begin, Chunk, End };

#pragma pack(push, 1)
// `id`: the sender's counter for this connection, from 1, taken when the transport accepts the Begin. `crc32` is
// over the RAW bytes (an integrity check against accident). Not deflated: rawBytes == totalBytes.
struct BulkBeginPayload {
    uint32_t id;
    uint8_t  type;
    uint8_t  flags;      // kFlagDeflated; every other bit 0
    uint16_t reserved;   // 0
    uint32_t totalBytes; // the bytes the chunks carry
    uint32_t rawBytes;   // the bytes after inflate
    uint32_t crc32;
    uint8_t  meta[kMetaBytes];
};

// A chunk is this header and then up to kBulkChunkBytes of data; `index` counts chunks of the stream from 0.
struct BulkChunkHeader {
    uint32_t id;
    uint32_t index;
};

struct BulkEndPayload {
    uint32_t id;
    uint8_t  whose;      // kWhoseSender or kWhoseReceiver
    uint8_t  reason;     // a Reason
    uint16_t reserved;   // 0
};
#pragma pack(pop)

static_assert(sizeof(BulkBeginPayload) == 64, "BulkBeginPayload must be 64 bytes");
static_assert(sizeof(BulkChunkHeader) == 8, "BulkChunkHeader must be 8 bytes");
static_assert(sizeof(BulkEndPayload) == 8, "BulkEndPayload must be 8 bytes");
static_assert(sizeof(BulkChunkHeader) + kBulkChunkBytes <= 65000, "a chunk must fit one reliable message");

}  // namespace coop::net::bulk
