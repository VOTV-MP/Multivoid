// coop/world/ground_hose_wire.cpp -- what a hose record on the wire may be: its key, its record, its blob. See
// coop/world/ground_hose_sync.h.
// Adapted from Watchers of the Void (ElvardFIC/WatchersOfTheVoid, MIT); see THIRD-PARTY-NOTICES.md.

#include "ground_hose_internal.h"

#include "coop/items/save_record_wire.h"
#include "coop/net/blob_chunks.h"
#include "coop/net/protocol.h"

#include "ue_wrap/actors/ground_hose.h"
#include "ue_wrap/core/log.h"

#include <cmath>
#include <unordered_map>

namespace coop::ground_hose_sync::detail {
namespace {

namespace H = ue_wrap::ground_hose;
namespace W = coop::save_record_wire;

// A record's points leave the blob bound (blob_chunks::MaxBlobBytes) less this headroom, at three floats each: the record's
// own header, the two keys and the empty groups around them.
constexpr size_t kBlobHeadroomBytes = 2048;
constexpr size_t kMaxPoints = (coop::blob_chunks::MaxBlobBytes() - kBlobHeadroomBytes) / (3 * sizeof(float));

// A record the wire could not carry, by key: its print, so the same record is refused once.
std::unordered_map<std::wstring, uint64_t> g_unsendable;

bool InWorld(float v) { return std::isfinite(v) && std::fabs(v) <= coop::net::kMaxCoord; }

}  // namespace

bool ValidKey(const std::wstring& k) {
    if (k.empty() || k == L"None" || k.size() > 128) return false;
    for (wchar_t c : k)
        if (c < 32 || c > 126) return false;
    return true;
}

size_t MaxPoints() { return kMaxPoints; }

bool RecordSane(const SaveRecord& r) {
    if (r.className != L"groundHose_C" || r.vectors.empty() || r.vectors[0].size() < 2 || r.vectors[0].size() > kMaxPoints)
        return false;
    std::wstring f, s;
    if (!H::RecordKeys(r, f, s)) return false;
    for (size_t i = 0; i < r.xform.size(); ++i)
        if (!std::isfinite(r.xform[i]) || (i >= 4 && i <= 6 && !InWorld(r.xform[i]))) return false;
    for (const auto& grp : r.vectors)
        for (const auto& v : grp)
            if (!InWorld(v[0]) || !InWorld(v[1]) || !InWorld(v[2])) return false;
    return true;
}

// Not its transform, which a load and a read round by a bit, nor the base record, which each peer fills its own.
uint64_t Print(const SaveRecord& r) {
    std::vector<uint8_t> b;
    W::AppWStr(b, r.key);
    if (!r.vectors.empty())
        for (const auto& p : r.vectors[0])
            for (float v : p) W::AppF32(b, v);
    if (!r.names.empty())
        for (const auto& n : r.names[0]) W::AppWStr(b, n);
    return coop::blob_chunks::Fnv64(b);
}

std::vector<uint8_t> Blob(uint8_t op, const std::wstring& key, const SaveRecord* rec) {
    std::vector<uint8_t> b;
    W::AppU8(b, op);
    W::AppWStr(b, key);
    if (rec) W::SerSave(b, *rec);
    return b;
}

bool PeekKey(const std::vector<uint8_t>& b, uint8_t& op, std::wstring& key) {
    size_t o = 0;
    return W::RdU8(b, o, op) && W::RdWStr(b, o, key) && ValidKey(key);
}

bool Parse(const std::vector<uint8_t>& b, uint8_t& op, std::wstring& key, SaveRecord& rec, bool fromHost) {
    size_t o = 0;
    if (!W::RdU8(b, o, op) || !W::RdWStr(b, o, key) || !ValidKey(key)) return false;
    if (op == kOpGone) return o == b.size();
    if (op != kOpState && !(fromHost && op == kOpAnswer)) return false;
    return W::DeSave(b, o, rec) && o == b.size() && rec.key == key && RecordSane(rec);
}

bool Sendable(const SaveRecord& rec, const std::vector<uint8_t>& blob, const std::wstring& key, uint64_t print) {
    if (RecordSane(rec) && blob.size() <= coop::blob_chunks::MaxBlobBytes()) return true;
    auto it = g_unsendable.find(key);
    if (it == g_unsendable.end() || it->second != print) {
        g_unsendable[key] = print;
        UE_LOGW("ground_hose: '%ls' cannot cross (%zu points, %zu bytes; at most %zu points and %zu bytes) -- not sent",
                key.c_str(), rec.vectors.empty() ? size_t{0} : rec.vectors[0].size(), blob.size(), kMaxPoints,
                coop::blob_chunks::MaxBlobBytes());
    }
    return false;
}

void ForgetUnsendable() { g_unsendable.clear(); }

void* HoseByKey(const std::wstring& key) {
    std::vector<void*> hoses;
    H::ListHoses(hoses);
    for (void* h : hoses)
        if (H::KeyOf(h) == key) return h;
    return nullptr;
}

}  // namespace coop::ground_hose_sync::detail
