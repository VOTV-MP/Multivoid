// coop/net/skin_record.cpp -- see coop/net/skin_record.h.

#include "coop/net/skin_record.h"

#include <algorithm>

namespace coop::net {

void AppendSkinRecord(std::vector<uint8_t>& out, const SkinRecord& record) {
    const bool valued = record.tag == kSkinTagPak || record.tag == kSkinTagServer;
    const size_t len = valued ? std::min(record.value.size(), kSkinValueMaxBytes) : 0;
    out.push_back(record.backup);
    out.push_back(record.tag);
    out.push_back(static_cast<uint8_t>(len));
    out.insert(out.end(), record.value.begin(), record.value.begin() + static_cast<std::ptrdiff_t>(len));
}

size_t ReadSkinRecord(const uint8_t* p, size_t n, SkinRecord* out) {
    if (n < kSkinRecordMinBytes) return 0;
    const uint8_t backup = p[0];
    const uint8_t tag = p[1];
    const size_t len = p[2];
    if (tag > kSkinTagOwn) return 0;
    if ((tag == kSkinTagShipped || tag == kSkinTagOwn) && len != 0) return 0;
    if (tag == kSkinTagPak && (len == 0 || len > kSkinValueMaxBytes)) return 0;
    if (tag == kSkinTagServer && len != kSkinIdBytes) return 0;
    if (tag != kSkinTagShipped && backup == 0) return 0;
    if (kSkinRecordMinBytes + len > n) return 0;
    out->backup = backup;
    out->tag = tag;
    out->value.assign(reinterpret_cast<const char*>(p) + kSkinRecordMinBytes, len);
    return kSkinRecordMinBytes + len;
}

std::string WornName(const SkinRecord& record, const char* (*shippedNameOf)(uint8_t),
                     std::string (*serverNameOf)(std::span<const uint8_t>)) {
    if (record.tag == kSkinTagPak) return record.value;
    if (record.tag == kSkinTagServer)
        return serverNameOf({reinterpret_cast<const uint8_t*>(record.value.data()), record.value.size()});
    if (record.tag == kSkinTagOwn) return kSkinOwnWorn;
    if (record.backup == 0) return {};
    return shippedNameOf(record.backup);
}

}  // namespace coop::net
