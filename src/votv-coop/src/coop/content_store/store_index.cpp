// coop/content_store/store_index.cpp -- see store_index.h.

#include "store_index.h"

namespace coop::content_store {

void Index::Put(const Id& id, uint64_t bytes, uint64_t date) {
    const auto found = rows_.find(id);
    if (found != rows_.end()) {
        Row& row = found->second;
        byAge_.erase({row.date, id});
        bytes_ -= row.bytes;
        cost_ -= CostOf(row.bytes);
        row.bytes = bytes;
        row.date = date;
    } else {
        rows_.emplace(id, Row{bytes, date, false});
    }
    byAge_.emplace(date, id);
    bytes_ += bytes;
    cost_ += CostOf(bytes);
}

void Index::Remove(const Id& id) {
    const auto found = rows_.find(id);
    if (found == rows_.end()) return;
    byAge_.erase({found->second.date, id});
    bytes_ -= found->second.bytes;
    cost_ -= CostOf(found->second.bytes);
    rows_.erase(found);
}

void Index::Use(const Id& id) {
    const auto found = rows_.find(id);
    if (found != rows_.end()) found->second.used = true;
}

void Index::Stick(const Id& id) {
    const auto found = rows_.find(id);
    if (found != rows_.end()) found->second.stuck = true;
}

void Index::All(std::vector<Id>& out) const {
    out.clear();
    for (const auto& aged : byAge_) out.push_back(aged.second);
}

bool Index::Holds(const Id& id, uint64_t bytes) const {
    const auto found = rows_.find(id);
    return found != rows_.end() && found->second.bytes == bytes;
}

bool Index::RoomFor(const Id& id, uint64_t bytes, uint64_t bound, std::vector<Id>& go) const {
    go.clear();
    const uint64_t need = CostOf(bytes);
    if (need > bound) return false;
    uint64_t total = cost_;
    if (const auto mine = rows_.find(id); mine != rows_.end()) total -= CostOf(mine->second.bytes);
    for (auto it = byAge_.begin(); total > bound - need && it != byAge_.end(); ++it) {
        if (it->second == id) continue;
        const Row& row = rows_.at(it->second);
        if (row.used || row.stuck) continue;
        go.push_back(it->second);
        total -= CostOf(row.bytes);
    }
    if (total <= bound - need) return true;
    go.clear();
    return false;
}

void Index::Over(uint64_t bound, std::vector<Id>& go) const {
    go.clear();
    uint64_t total = cost_;
    for (auto it = byAge_.begin(); total > bound && it != byAge_.end(); ++it) {
        const Row& row = rows_.at(it->second);
        if (row.stuck) continue;
        go.push_back(it->second);
        total -= CostOf(row.bytes);
    }
}

}  // namespace coop::content_store
