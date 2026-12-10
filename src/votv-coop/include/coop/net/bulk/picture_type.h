// coop/net/bulk/picture_type.h -- the Picture type of the bulk transfer: the numbers of its TypeSpec and the typed meta
// its Begin carries. The type is the one stream of an object's whole content (a whiteboard's picture, a paper's, a
// printed photo, a window); the customer that registers it is coop/object_content, which owns what a stream means.
//
// The meta is the Begin's 44 free-form bytes read as {u64 key; u16 kind; u16 flags; u32 revision; u8 zero[28]}. It is
// CANONICAL or it is malformed: the pad is all zero and no flag outside kPictureFlagsKnown is set, so a reader never
// has to guess what a byte it does not know is for. `revision` is the HOST's number for the object's picture; a client
// sends 0 and the host's judge refuses another value (coop/object_content/content_sink).

#pragma once

#include "coop/net/bulk/bulk_types.h"

#include <cstdint>

namespace coop::net::bulk {

struct PictureMeta {
    uint64_t key = 0;       // the object's wire key
    uint16_t kind = 0;      // the content kind's number
    uint16_t flags = 0;     // every bit 0: no flag is defined yet
    uint32_t revision = 0;  // the host's revision of the object's picture; 0 from a client
};

// The flag bits a reader accepts. None is defined, so a set bit is a meta no honest sender writes.
inline constexpr uint16_t kPictureFlagsKnown = 0;

#pragma pack(push, 1)
struct PictureMetaWire {
    uint64_t key;
    uint16_t kind;
    uint16_t flags;
    uint32_t revision;
    uint8_t  zero[28];
};
#pragma pack(pop)
static_assert(sizeof(PictureMetaWire) == kMetaBytes, "the picture meta fills the Begin's meta exactly");

// Writes `meta` into the Begin's kMetaBytes, the pad zeroed.
void EncodePictureMeta(const PictureMeta& meta, uint8_t out[kMetaBytes]);

// False when the bytes are not canonical (a non-zero pad byte or an unknown flag); `out` is then untouched.
bool DecodePictureMeta(const uint8_t in[kMetaBytes], PictureMeta& out);

// The type's own ceiling on the wire. A kind's bound (the object's own resolution) is checked beneath it by the sink; this
// is the largest any kind may name: the bay window's raw RGB 1645x512x3 plus 1 KiB is 2,527,744 B, so 4 MiB leaves room.
inline constexpr uint32_t kPictureMaxBytes = 4u << 20;

// The Picture type: both ways, needs the world, never empty, priority 1 (behind the Save), and NOT deflated: a picture is
// already a compressed image, so the bytes on the wire are the bytes judged and the bomb bound is the wire bound.
TypeSpec PictureSpec(Sink* sink);

}  // namespace coop::net::bulk
