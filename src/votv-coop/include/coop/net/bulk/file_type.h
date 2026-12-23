// coop/net/bulk/file_type.h -- the File type of the bulk transfer: the numbers of its TypeSpec and the typed meta its Begin
// carries. A stream of it is one whole file of custom content that a client asked the host for by its SHA-256
// (coop/content_fetch owns what a stream means). The host sends it and a client never does.
//
// The meta is the Begin's 44 free-form bytes read as {u8 kind; u8 id[32]; u8 zero[11]}. It is CANONICAL or it is
// malformed: every byte of the pad is zero.

#pragma once

#include "coop/net/bulk/bulk_types.h"

#include <cstdint>

namespace coop::net::bulk {

struct FileMeta {
    uint8_t kind = 0;      // the content kind's number
    uint8_t id[32] = {};   // the file's SHA-256
};

#pragma pack(push, 1)
struct FileMetaWire {
    uint8_t kind;
    uint8_t id[32];
    uint8_t zero[11];
};
#pragma pack(pop)
static_assert(sizeof(FileMetaWire) == kMetaBytes, "the file meta fills the Begin's meta exactly");

// Writes `meta` into the Begin's kMetaBytes, the pad zeroed.
void EncodeFileMeta(const FileMeta& meta, uint8_t out[kMetaBytes]);

// False when a pad byte is not zero; `out` is then untouched.
bool DecodeFileMeta(const uint8_t in[kMetaBytes], FileMeta& out);

// The type's own ceiling on the wire; a kind's largest file is checked beneath it.
inline constexpr uint32_t kFileMaxBytes = 16u << 20;

// The File type: host to client only, needs the world, never empty, never deflated, priority 1 (behind the Save).
TypeSpec FileSpec(Sink* sink);

}  // namespace coop::net::bulk
