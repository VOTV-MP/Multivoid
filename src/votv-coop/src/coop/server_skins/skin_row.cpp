// coop/server_skins/skin_row.cpp -- see coop/server_skins/skin_row.h.

#include "coop/server_skins/skin_row.h"

#include "coop/skin_file/skin_shape.h"
#include "coop/text/utf8_codec.h"

#include <algorithm>
#include <cstring>

namespace coop::server_skins {

bool AcceptRow(bool isClient, int senderSlot, const void* payload, size_t len, Row& out) {
    coop::net::SkinRowPayload p;
    if (!isClient || senderSlot != 0 || !payload || len != sizeof(p)) return false;
    std::memcpy(&p, payload, sizeof(p));
    if ((p.flags & static_cast<uint8_t>(~coop::net::kSkinRowGone)) != 0) return false;
    const bool gone = (p.flags & coop::net::kSkinRowGone) != 0;
    if (gone ? (p.bytes != 0 || p.titleLen != 0)
             : (p.bytes < 1 || p.bytes > coop::skin_file::kMaxBytes || p.titleLen < 1 ||
                p.titleLen > coop::net::kSkinTitleBytes))
        return false;
    for (size_t i = p.titleLen; i < coop::net::kSkinTitleBytes; ++i)
        if (p.title[i] != 0) return false;
    std::wstring wide;
    if (!coop::text::FromUtf8Strict(p.title, p.titleLen, &wide)) return false;
    Row row;
    std::memcpy(row.id.data(), p.id, row.id.size());
    row.bytes = p.bytes;
    row.gone = gone;
    row.title.assign(p.title, p.titleLen);
    out = std::move(row);
    return true;
}

coop::net::SkinRowPayload RowPayload(const Id& id, uint32_t bytes, const std::string& title) {
    coop::net::SkinRowPayload p{};
    std::memcpy(p.id, id.data(), id.size());
    p.bytes = bytes;
    const std::string cut = coop::text::CapUtf8Bytes(title, coop::net::kSkinTitleBytes);
    p.titleLen = static_cast<uint8_t>(cut.size());
    std::memcpy(p.title, cut.data(), cut.size());
    return p;
}

coop::net::SkinRowPayload GonePayload(const Id& id) {
    coop::net::SkinRowPayload p{};
    std::memcpy(p.id, id.data(), id.size());
    p.flags = coop::net::kSkinRowGone;
    return p;
}

}  // namespace coop::server_skins
