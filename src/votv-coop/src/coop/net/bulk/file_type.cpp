// coop/net/bulk/file_type.cpp -- see coop/net/bulk/file_type.h.

#include "coop/net/bulk/file_type.h"

#include <cstring>

namespace coop::net::bulk {

void EncodeFileMeta(const FileMeta& meta, uint8_t out[kMetaBytes]) {
    FileMetaWire w{};
    w.kind = meta.kind;
    std::memcpy(w.id, meta.id, sizeof(w.id));
    std::memcpy(out, &w, sizeof(w));
}

bool DecodeFileMeta(const uint8_t in[kMetaBytes], FileMeta& out) {
    FileMetaWire w;
    std::memcpy(&w, in, sizeof(w));
    for (const uint8_t b : w.zero)
        if (b != 0) return false;
    out.kind = w.kind;
    std::memcpy(out.id, w.id, sizeof(w.id));
    return true;
}

TypeSpec FileSpec(Sink* sink) {
    TypeSpec s;
    s.type = kTypeFile;
    s.maxBytes = kFileMaxBytes;
    s.maxRawBytes = kFileMaxBytes;
    s.allowDeflate = false;
    s.directions = kHostToClient;
    s.emptyAllowed = false;
    s.preWorld = false;
    s.priority = 1;
    s.sink = sink;
    return s;
}

}  // namespace coop::net::bulk
