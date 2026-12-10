// coop/net/bulk/picture_type.cpp -- see coop/net/bulk/picture_type.h.

#include "coop/net/bulk/picture_type.h"

#include <cstring>

namespace coop::net::bulk {

void EncodePictureMeta(const PictureMeta& meta, uint8_t out[kMetaBytes]) {
    PictureMetaWire w{};
    w.key = meta.key;
    w.kind = meta.kind;
    w.flags = meta.flags;
    w.revision = meta.revision;
    std::memcpy(out, &w, sizeof(w));
}

bool DecodePictureMeta(const uint8_t in[kMetaBytes], PictureMeta& out) {
    PictureMetaWire w;
    std::memcpy(&w, in, sizeof(w));
    if ((w.flags & ~kPictureFlagsKnown) != 0) return false;
    for (const uint8_t b : w.zero)
        if (b != 0) return false;
    out.key = w.key;
    out.kind = w.kind;
    out.flags = w.flags;
    out.revision = w.revision;
    return true;
}

TypeSpec PictureSpec(Sink* sink) {
    TypeSpec s;
    s.type = kTypePicture;
    s.maxBytes = kPictureMaxBytes;
    s.maxRawBytes = kPictureMaxBytes;
    s.allowDeflate = false;
    s.directions = kHostToClient | kClientToHost;
    s.emptyAllowed = false;
    s.preWorld = false;
    s.priority = 1;
    s.sink = sink;
    return s;
}

}  // namespace coop::net::bulk
