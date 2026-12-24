// coop/net/skin_record.cpp -- see coop/net/skin_record.h.

#include "coop/net/skin_record.h"

#include <algorithm>

namespace coop::net {

void AppendSkinRecord(std::vector<uint8_t>& out, const SkinRecord& record) {
    const size_t len = record.tag == 1 ? std::min(record.value.size(), kSkinValueMaxBytes) : 0;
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
    if (tag > 1) return 0;
    if (tag == 0 && len != 0) return 0;
    if (tag == 1 && (len == 0 || len > kSkinValueMaxBytes || backup == 0)) return 0;
    if (kSkinRecordMinBytes + len > n) return 0;
    out->backup = backup;
    out->tag = tag;
    out->value.assign(reinterpret_cast<const char*>(p) + kSkinRecordMinBytes, len);
    return kSkinRecordMinBytes + len;
}

std::string WornName(const SkinRecord& record, const char* (*shippedNameOf)(uint8_t)) {
    if (record.tag == 1) return record.value;
    if (record.backup == 0) return {};
    return shippedNameOf(record.backup);
}

}  // namespace coop::net
