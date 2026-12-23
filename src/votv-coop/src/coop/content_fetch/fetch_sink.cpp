// coop/content_fetch/fetch_sink.cpp -- see fetch_sink.h.

#include "fetch_sink.h"

#include "coop/net/bulk/file_type.h"
#include "coop/net/net_clock.h"
#include "coop/net/sha256.h"
#include "ue_wrap/core/log.h"

#include <cstring>

namespace coop::content_fetch {
namespace {

namespace B = coop::net::bulk;

constexpr const char* kHashRule = "the bytes do not hash to the id asked for";
constexpr const char* kNoHashRule = "the hash did not run";
constexpr const char* kNoProductRule = "the kind's check gave no product";

uint64_t StreamKey(const B::StreamRef& ref) { return (static_cast<uint64_t>(ref.connection) << 32) | ref.id; }

}  // namespace

bool KindRows::Set(const KindRow& row) {
    if (row.number >= kMaxKinds || row.largest == 0 || !row.check || !row.land || !row.sizeOf || !row.bytesOf) return false;
    if (row.largest > B::kFileMaxBytes) {
        UE_LOGE("content_fetch: kind %u names files of up to %u bytes, the File type carries at most %u",
                static_cast<unsigned>(row.number), row.largest, B::kFileMaxBytes);
        return false;
    }
    if (set_[row.number].load(std::memory_order_acquire)) return false;
    rows_[row.number] = row;
    set_[row.number].store(true, std::memory_order_release);
    return true;
}

const KindRow* KindRows::Find(uint8_t kind) const {
    return kind < kMaxKinds && set_[kind].load(std::memory_order_acquire) ? &rows_[kind] : nullptr;
}

// Net thread, under the receiver's table lock: no log, no engine object, no call back into the bulk transfer.
B::Reason FileSink::AdmitBegin(const B::StreamRef& ref) {
    B::FileMeta m;
    if (!B::DecodeFileMeta(ref.meta, m)) {
        table_.NoteMalformed();
        return B::Reason::SinkRefused;
    }
    Id id{};
    std::memcpy(id.data(), m.id, id.size());
    return table_.Admit(StreamKey(ref), m.kind, id, ref.totalBytes) ? B::kAdmitted : B::Reason::SinkRefused;
}

// Worker: a refusal writes its rule into the stream's record, which Aborted reads.
B::Result FileSink::Validate(const B::StreamRef& ref, const B::Bytes& raw) {
    const uint64_t stream = StreamKey(ref);
    FileKey file;
    bool unasked = false;
    if (!table_.Record(stream, file, unasked)) return {};
    const KindRow* const row = kinds_.Find(file.kind);
    if (!row) return {};
    const auto refuse = [this, stream](const char* why) {
        table_.Verdict(stream, why);
        return B::Result{};
    };
    Id digest{};
    if (!coop::net::Sha256(raw.data(), raw.size(), digest.data())) return refuse(kNoHashRule);
    const bool idcheckOff = idcheckOff_.load(std::memory_order_acquire);
    if (!idcheckOff && digest != file.id) return refuse(kHashRule);
    Checked checked = row->check(file.id, raw.data(), raw.size());
    if (checked.refusal || !checked.product) return refuse(checked.refusal ? checked.refusal : kNoProductRule);
    // Kept, wanted or not: it was downloaded. With a red that switches the hash or the ask off, nothing unproven is kept.
    if (!idcheckOff && !unasked) keep_(file.id, std::vector<uint8_t>(raw.begin(), raw.end()));
    return B::Result{true, std::move(checked.product), false};
}

bool FileSink::Apply(const B::StreamRef& ref, B::Result& result) {
    return table_.Arrived(StreamKey(ref), std::move(result.data));
}

void FileSink::Aborted(const B::StreamRef& ref, B::Reason why, B::Result*) {
    table_.Aborted(StreamKey(ref), why == B::Reason::World || why == B::Reason::Leaving, coop::net::NowMs());
}

}  // namespace coop::content_fetch
