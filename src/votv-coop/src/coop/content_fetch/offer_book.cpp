// coop/content_fetch/offer_book.cpp -- see offer_book.h.

#include "offer_book.h"

namespace coop::content_fetch {

// The oldest record nobody names goes. False: every record is named.
bool OfferBook::DropOne_() {
    auto oldest = records_.end();
    for (auto it = records_.begin(); it != records_.end(); ++it)
        if (!it->second.named && (oldest == records_.end() || it->second.order < oldest->second.order)) oldest = it;
    if (oldest == records_.end()) return false;
    records_.erase(oldest);
    ++revision_;
    return true;
}

bool OfferBook::Announced(uint8_t kind, const Id& id, uint32_t bytes) {
    const FileKey key{kind, id};
    const auto it = records_.find(key);
    if (it == records_.end()) {
        if (records_.size() >= kRecordsMax && !DropOne_()) return false;
        records_.emplace(key, Record{bytes, ++order_, 0, true, false});
        ++revision_;
        return true;
    }
    Record& r = it->second;
    if (r.named && r.bytes == bytes) return true;
    if (bytes > r.bytes) {
        r.order = ++order_;
        r.listed = 0;
        r.allowed = false;
    } else if (!r.named && !r.allowed) {
        r.order = ++order_;
    }
    r.bytes = bytes;
    r.named = true;
    ++revision_;
    return true;
}

void OfferBook::Unnamed(uint8_t kind, const Id& id) {
    const auto it = records_.find(FileKey{kind, id});
    if (it == records_.end() || !it->second.named) return;
    it->second.named = false;
    ++revision_;
}

void OfferBook::Asked(uint8_t kind, const Id& id) {
    const auto it = records_.find(FileKey{kind, id});
    if (it == records_.end() || it->second.allowed) return;
    it->second.allowed = true;
    ++revision_;
}

OfferBook::Listing OfferBook::List(uint8_t kind, const StandingFn& standing) {
    Listing listing;
    for (auto& [key, r] : records_) {
        if (key.kind != kind) continue;
        r.listed = 0;
        if (!r.named) continue;
        const Standing s = standing(key, r.bytes);
        if (s == Standing::Refused) continue;
        r.listed = r.order;
        ++listing.count;
        if (s == Standing::Here) ++listing.onDisk;
        else listing.bytes += r.bytes;
    }
    return listing;
}

void OfferBook::Allow(uint8_t kind, uint32_t upTo) {
    for (auto& [key, r] : records_) {
        if (key.kind != kind || r.allowed || r.listed == 0 || r.listed > upTo) continue;
        r.allowed = true;
        ++revision_;
    }
}

void OfferBook::Deny(uint8_t kind) {
    for (auto& [key, r] : records_) {
        if (key.kind != kind || !r.allowed) continue;
        r.allowed = false;
        ++revision_;
    }
}

bool OfferBook::MayDownload(uint8_t kind, const Id& id, uint32_t bytes) const {
    const auto it = records_.find(FileKey{kind, id});
    return it != records_.end() && it->second.allowed && bytes <= it->second.bytes;
}

uint32_t OfferBook::Named(uint8_t kind, const StandingFn& standing) const {
    uint32_t n = 0;
    for (const auto& [key, r] : records_)
        n += key.kind == kind && r.named && standing(key, r.bytes) != Standing::Refused;
    return n;
}

uint32_t OfferBook::Pending(uint8_t kind, const StandingFn& standing) const {
    uint32_t n = 0;
    for (const auto& [key, r] : records_)
        n += key.kind == kind && r.named && !r.allowed && standing(key, r.bytes) == Standing::Absent;
    return n;
}

uint32_t OfferBook::Untold(uint8_t kind, const StandingFn& standing) const {
    uint32_t n = 0;
    for (const auto& [key, r] : records_)
        n += key.kind == kind && Untold_(r) && standing(key, r.bytes) == Standing::Absent;
    return n;
}

void OfferBook::Tell(uint8_t kind, const StandingFn& standing) {
    for (auto& [key, r] : records_)
        if (key.kind == kind && Untold_(r) && standing(key, r.bytes) == Standing::Absent) r.told = true;
}

void OfferBook::WorldChange() {
    for (auto& [key, r] : records_) {
        if (!r.named) continue;
        r.named = false;
        ++revision_;
    }
}

void OfferBook::Clear() {
    records_.clear();
    ++revision_;
}

}  // namespace coop::content_fetch
