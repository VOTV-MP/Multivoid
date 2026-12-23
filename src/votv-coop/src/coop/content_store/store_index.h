// coop/content_store/store_index.h -- what the store holds, in memory: each id's size and date, which ids were used since the
// game started, and which files go to make room. Pure: no disk, no clock, no lock (the store guards it). The totals are kept
// as files come and go, never summed anew. Private to coop/content_store.

#pragma once

#include "coop/content_store/store_types.h"  // Id

#include <cstring>
#include <set>
#include <unordered_map>
#include <utility>
#include <vector>

namespace coop::content_store {

struct IdHash {
    size_t operator()(const Id& id) const {
        uint64_t head = 0;
        std::memcpy(&head, id.data(), sizeof(head));
        return static_cast<size_t>(head * 0x9E3779B97F4A7C15ull);
    }
};

class Index {
public:
    // What a file counts against the bound, at the least.
    static constexpr uint64_t kLeastCost = 64u << 10;
    static uint64_t CostOf(uint64_t bytes) { return bytes < kLeastCost ? kLeastCost : bytes; }

    // The file of `id`, in place of any it had; its mark of use stays. `date` is larger for a newer file.
    void Put(const Id& id, uint64_t bytes, uint64_t date);
    void Remove(const Id& id);
    // A good read or a write: the id is not pushed out for a new file from now on.
    void Use(const Id& id);
    // A file that could not be deleted: still held and counted, and never named to go.
    void Stick(const Id& id);
    bool Holds(const Id& id, uint64_t bytes) const;
    bool Has(const Id& id) const { return rows_.count(id) != 0; }

    // What goes, the oldest first, so that a new file of `bytes` under `id` fits `bound`. A used id never goes: false, with
    // nothing named, when those leave no room.
    bool RoomFor(const Id& id, uint64_t bytes, uint64_t bound, std::vector<Id>& go) const;
    // What goes, the oldest first, used ids too, so that the whole fits `bound`.
    void Over(uint64_t bound, std::vector<Id>& go) const;
    // Every id, the oldest first.
    void All(std::vector<Id>& out) const;

    size_t Files() const { return rows_.size(); }
    uint64_t Bytes() const { return bytes_; }

private:
    struct Row {
        uint64_t bytes = 0;
        uint64_t date = 0;
        bool     used = false;
        bool     stuck = false;
    };

    std::unordered_map<Id, Row, IdHash> rows_;
    std::set<std::pair<uint64_t, Id>>   byAge_;   // (date, id)
    uint64_t bytes_ = 0;
    uint64_t cost_ = 0;
};

}  // namespace coop::content_store
