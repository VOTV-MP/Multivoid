// coop/content_fetch/offer_book.h -- what the host named this connection, and which of it the player let be downloaded.
// A record per (kind, id): the size last named, when it was named, whether it still is, and whether it may be downloaded.
// An answer to a window covers the files that window listed (List marks them), not what the host names later. No global, no
// engine, no lock: game thread. Private to coop/content_fetch.

#pragma once

#include "coop/content_fetch/fetch_types.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <unordered_map>

namespace coop::content_fetch {

class OfferBook {
public:
    static constexpr size_t kRecordsMax = 1024;   // over all kinds

    // What this PC has of a named file: nothing, its bytes, or the table will never take it.
    enum class Standing : uint8_t { Absent, Here, Refused };
    using StandingFn = std::function<Standing(const FileKey& file, uint32_t bytes)>;

    // The named files of a kind that are not refused.
    struct Listing {
        uint32_t count = 0;    // all of them
        uint64_t bytes = 0;    // the size of those not on this PC
        uint32_t onDisk = 0;   // on this PC already
    };

    // The host named the file. Named larger than before, what was allowed is allowed no more. False: every record is of a
    // named file and there is no room for this one, which may then never be downloaded as a listed one.
    bool Announced(uint8_t kind, const Id& id, uint32_t bytes);
    // No row names it now. The record stays.
    void Unnamed(uint8_t kind, const Id& id);
    // An ask for it went out under some rule: it may be downloaded from then on.
    void Asked(uint8_t kind, const Id& id);

    // The kind as a window shows it: the files counted are marked, and Allow takes those alone.
    Listing List(uint8_t kind, const StandingFn& standing);
    // The newest naming so far; a window keeps it with its list.
    uint32_t Mark() const { return order_; }
    // Yes to the window that listed the kind at or before `upTo`: what it listed may be downloaded.
    void Allow(uint8_t kind, uint32_t upTo);
    // No: nothing of the kind may be downloaded.
    void Deny(uint8_t kind);

    bool MayDownload(uint8_t kind, const Id& id, uint32_t bytes) const;
    uint32_t Named(uint8_t kind, const StandingFn& standing) const;     // named and not refused
    uint32_t Pending(uint8_t kind, const StandingFn& standing) const;   // named, not allowed, not on this PC
    // Of the pending ones, those no list has taken and no Tell has marked: the player has yet to hear of them. A world change
    // names them again and leaves a listed or told one so.
    uint32_t Untold(uint8_t kind, const StandingFn& standing) const;
    void Tell(uint8_t kind, const StandingFn& standing);   // the untold are told

    void WorldChange();   // nothing is named; what was allowed stays
    void Clear();         // the connection ended
    uint32_t Revision() const { return revision_; }   // moves with every change of a record
    size_t Records() const { return records_.size(); }

private:
    struct Record {
        uint32_t bytes = 0;
        uint32_t order = 0;    // of the naming that counts
        uint32_t listed = 0;   // `order` as the kind's last list took it; 0: not in that list
        bool     named = false;
        bool     allowed = false;
        bool     told = false;     // a row said that it is offered
    };

    static bool Untold_(const Record& r) { return r.named && !r.allowed && !r.told && r.listed == 0; }
    bool DropOne_();

    std::unordered_map<FileKey, Record, FileKeyHash> records_;
    uint32_t order_ = 0;
    uint32_t revision_ = 0;
};

}  // namespace coop::content_fetch
