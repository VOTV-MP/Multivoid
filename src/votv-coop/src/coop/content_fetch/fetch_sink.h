// coop/content_fetch/fetch_sink.h -- the File type's sink, and the kinds it asks. AdmitBegin (the net thread) asks the
// table whether an ask is out for the stream's id; Validate (a worker) compares the hash, runs the kind's Check and gives
// the bytes that passed to be kept; Apply hands the product to the table, so that there is one place where a product lands,
// one a tick. A stream the sink refuses is no strike and never ends a session. Private to coop/content_fetch.

#pragma once

#include "fetch_table.h"

#include <atomic>
#include <vector>

namespace coop::content_fetch {

// The registered kinds. Written at boot, read from any thread: a row is published once filled and never changes after.
class KindRows {
public:
    // False when the number is out of range or taken, the largest is 0 or past what the File type carries (said in the log:
    // such a kind would ask and never be answered), or check, land, sizeOf or bytesOf is missing.
    bool Set(const KindRow& row);
    const KindRow* Find(uint8_t kind) const;

private:
    KindRow           rows_[kMaxKinds];
    std::atomic<bool> set_[kMaxKinds] = {};
};

class FileSink final : public coop::net::bulk::Sink {
public:
    // Where the bytes that passed go (coop/content_store): from a worker, the id already compared.
    using KeepFn = void (*)(const Id& id, std::vector<uint8_t> bytes);

    FileSink(FetchTable& table, const KindRows& kinds, KeepFn keep) : table_(table), kinds_(kinds), keep_(keep) {}

    // The content drill's red (never set in play): the hash is not compared.
    void SetIdcheckOff(bool off) { idcheckOff_.store(off, std::memory_order_release); }

    coop::net::bulk::Reason AdmitBegin(const coop::net::bulk::StreamRef& ref) override;
    coop::net::bulk::Result Validate(const coop::net::bulk::StreamRef& ref, const coop::net::bulk::Bytes& raw) override;
    bool Apply(const coop::net::bulk::StreamRef& ref, coop::net::bulk::Result& result) override;
    void Aborted(const coop::net::bulk::StreamRef& ref, coop::net::bulk::Reason why, coop::net::bulk::Result* finished) override;

private:
    FetchTable&       table_;
    const KindRows&   kinds_;
    const KeepFn      keep_;
    std::atomic<bool> idcheckOff_{false};
};

}  // namespace coop::content_fetch
