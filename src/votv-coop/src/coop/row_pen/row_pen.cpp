// coop/row_pen/row_pen.cpp -- see coop/row_pen/row_pen.h.

#include "coop/row_pen/row_pen.h"

#include "ue_wrap/core/log.h"

namespace coop::row_pen {
namespace {

constexpr auto kHoldTime = std::chrono::seconds(20);
constexpr auto kExpiryEvery = std::chrono::seconds(1);

// Appends and orders. A row's blob is bounded by the wire (tens of KB), so the bytes are bounded as well as
// the lines.
constexpr size_t kLineCap = 256;                  // of one client
constexpr size_t kByteCap = size_t{2} << 20;
constexpr size_t kAllLineCap = 1024;              // of all clients together
constexpr size_t kAllByteCap = size_t{8} << 20;
// Deletes, waiting and held counted apart: a list never holds more rows than one client's bound, so no
// honest one has more.
constexpr size_t kDeleteCap = 4096;
constexpr size_t kAllDeleteCap = 16384;

// One author's waiting lines at which the pen says why they wait.
constexpr size_t kWaitSaid = 256;

uint32_t Key(const Author& a) {
    return (a.client ? 0x10000u : 0u) | (static_cast<uint32_t>(a.slot) << 8) | a.occupant;
}

}  // namespace

void RowPen::Tally(const Author& author, ptrdiff_t lines, ptrdiff_t bytes, ptrdiff_t deletes, ptrdiff_t held) {
    const auto add = [&](Count& c) {
        c.lines += static_cast<size_t>(lines);
        c.bytes += static_cast<size_t>(bytes);
        c.deletes += static_cast<size_t>(deletes);
        c.held += static_cast<size_t>(held);
    };
    const auto it = counts_.try_emplace(Key(author)).first;
    add(it->second);
    const Count& c = it->second;
    if (c.lines == 0 && c.bytes == 0 && c.deletes == 0 && c.held == 0) counts_.erase(it);
    if (author.client) add(clients_);
}

void RowPen::TallyLine(const Line& line, ptrdiff_t sign) {
    const bool isDelete = line.kind == Kind::Delete;
    Tally(line.author, isDelete ? 0 : sign, sign * static_cast<ptrdiff_t>(line.blob.size()), isDelete ? sign : 0, 0);
}

RowPen::Count RowPen::CountOf(const Author& author) const {
    const auto it = counts_.find(Key(author));
    return it == counts_.end() ? Count{} : it->second;
}

const char* RowPen::LineBound(const Author& author, Kind kind, ptrdiff_t bytes, bool replaces) const {
    if (!author.client) return nullptr;
    const Count mine = CountOf(author);
    if (kind == Kind::Delete) {
        if (mine.deletes >= kDeleteCap) return "4096 waiting deletes of one author";
        if (clients_.deletes >= kAllDeleteCap) return "16384 waiting deletes of all clients";
    } else if (!replaces) {
        if (mine.lines >= kLineCap) return "256 lines of one author";
        if (clients_.lines >= kAllLineCap) return "1024 lines of all clients";
    }
    if (static_cast<ptrdiff_t>(mine.bytes) + bytes > static_cast<ptrdiff_t>(kByteCap)) return "2 MB of one author";
    if (static_cast<ptrdiff_t>(clients_.bytes) + bytes > static_cast<ptrdiff_t>(kAllByteCap))
        return "8 MB of all clients";
    return nullptr;
}

const char* RowPen::HoldBound(const Author& author) const {
    if (!author.client) return nullptr;
    if (CountOf(author).held >= kDeleteCap) return "4096 held deletes of one author";
    if (clients_.held >= kAllDeleteCap) return "16384 held deletes of all clients";
    return nullptr;
}

void RowPen::SayTombsRefused() {
    if (tombsRefused_ == 0) return;
    UE_LOGW("%s: %zu unmatched delete(s) were refused at the bound", lane_, tombsRefused_);
    tombsRefused_ = 0;
}

void RowPen::SayRefused() {
    if (refused_ == 0) return;
    UE_LOGW("%s: %zu line(s) were refused while the lane could not take it -- the pen was full", lane_, refused_);
    refused_ = 0;
}

void RowPen::SayWait(const Author& author) {
    if (waitSaid_) return;
    const Count c = CountOf(author);
    if (c.lines + c.deletes < kWaitSaid) return;
    waitSaid_ = true;
    UE_LOGW("%s: %zu rows of slot %u wait: %s", lane_, kWaitSaid, static_cast<unsigned>(author.slot), why_());
}

void RowPen::EndStretch(bool wentIn) {
    SayRefused();
    if (waitSaid_ && wentIn) {
        const auto secs = std::chrono::duration_cast<std::chrono::seconds>(Clock::now() - since_).count();
        UE_LOGI("%s: the %zu waiting rows went in after %lld s", lane_, drained_, static_cast<long long>(secs));
    }
    waitSaid_ = false;
    drained_ = 0;
    turns_ = 0;
}

RowPen::RowPen(const char* lane, WhyFn why) : lane_(lane), why_(why) {}

bool RowPen::HoldDelete(uint64_t hash, const Author& author, Clock::time_point now) {
    if (const char* bound = HoldBound(author)) {
        if (tombsRefused_++ == 0)
            UE_LOGW("%s: tombstone REFUSED (hash=%016llx, from slot %u) -- at the bound of %s", lane_,
                    static_cast<unsigned long long>(hash), static_cast<unsigned>(author.slot), bound);
        return false;
    }
    tombs_.push_back({hash, now + kHoldTime, author});
    Tally(author, 0, 0, 0, 1);
    return true;
}

bool RowPen::ConsumeDelete(uint64_t hash) {
    for (auto it = tombs_.begin(); it != tombs_.end(); ++it) {
        if (it->hash == hash) {
            Tally(it->author, 0, 0, 0, -1);
            tombs_.erase(it);
            return true;
        }
    }
    return false;
}

void RowPen::ExpireDeletes(Clock::time_point now) {
    size_t kept = 0, expired = 0;  // one pass and one line: thousands may go at once
    uint64_t first = 0;
    for (const Tomb& t : tombs_) {
        if (now >= t.until) {
            if (expired++ == 0) first = t.hash;
            Tally(t.author, 0, 0, 0, -1);
        } else {
            tombs_[kept++] = t;
        }
    }
    tombs_.erase(tombs_.begin() + static_cast<ptrdiff_t>(kept), tombs_.end());
    if (expired)
        UE_LOGW("%s: %zu delete(s) expired unmatched, the first for hash %016llx", lane_, expired,
                static_cast<unsigned long long>(first));
}

void RowPen::TickDeletes(bool waiting, Clock::time_point now) {
    if (!waiting && stood_)
        for (Tomb& t : tombs_) t.until = now + kHoldTime;
    stood_ = waiting;
    if (!waiting && !tombs_.empty() && now >= tombs_.front().until && now >= nextExpiry_) {
        nextExpiry_ = now + kExpiryEvery;
        ExpireDeletes(now);
    }
    if (tombs_.empty()) SayTombsRefused();
}

void RowPen::RetryDeletes(ApplyDeleteFn apply) {
    const uint32_t clears = clears_;
    size_t kept = 0;
    for (size_t i = 0; i < tombs_.size(); ++i) {
        const Tomb t = tombs_[i];
        const bool applied = apply(t.hash);
        if (clears != clears_) return;  // the lane cleared the pen inside the apply: it is already empty
        if (applied) Tally(t.author, 0, 0, 0, -1);
        else tombs_[kept++] = t;
    }
    tombs_.erase(tombs_.begin() + static_cast<ptrdiff_t>(kept), tombs_.end());
}

size_t RowPen::HeldDeletes() {
    return tombs_.size();
}

bool RowPen::Park(Kind kind, std::vector<uint8_t>&& blob, uint64_t hash, const Author& author) {
    const bool replaces = kind == Kind::Order && !lines_.empty() && lines_.back().kind == Kind::Order &&
                          lines_.back().author == author;
    const ptrdiff_t bytes = static_cast<ptrdiff_t>(blob.size()) -
                            (replaces ? static_cast<ptrdiff_t>(lines_.back().blob.size()) : 0);
    if (const char* bound = LineBound(author, kind, bytes, replaces)) {
        if (refused_++ == 0)
            UE_LOGW("%s: a line from slot %u REFUSED while the lane cannot take it -- at the bound of %s", lane_,
                    static_cast<unsigned>(author.slot), bound);
        return false;
    }
    if (replaces) {
        Tally(author, 0, bytes, 0, 0);
        lines_.back().blob = std::move(blob);
    } else {
        if (lines_.empty()) since_ = Clock::now();
        lines_.push_back({kind, std::move(blob), hash, author});
        TallyLine(lines_.back(), 1);
    }
    ++everParked_;
    SayWait(author);
    return true;
}

size_t RowPen::Drain(ReplayFn replay, size_t budget) {
    size_t n = 0;
    if (!lines_.empty()) budget *= ++turns_;
    while (!lines_.empty() && n < budget) {
        Line l = std::move(lines_.front());
        lines_.pop_front();
        TallyLine(l, -1);
        const uint32_t clears = clears_;
        const bool applied = replay(l.kind, l.blob, l.hash, l.author);
        if (clears != clears_) break;  // the lane cleared the pen inside the replay: it is already empty
        if (!applied) {
            TallyLine(l, 1);
            lines_.push_front(std::move(l));
            turns_ = 0;
            break;
        }
        ++n;
        ++drained_;
    }
    if (lines_.empty()) EndStretch(true);
    return n;
}

size_t RowPen::Parked() {
    return lines_.size();
}

uint64_t RowPen::EverParked() const {
    return everParked_;
}

void RowPen::ForEachParked(size_t upTo, VisitFn fn, void* ctx) {
    size_t i = 0;
    for (const Line& l : lines_) {
        if (i++ >= upTo) return;
        fn(ctx, l.kind, l.blob, l.hash, l.author);
    }
}

bool RowPen::ParkedAppend(uint64_t hash) {
    for (const Line& l : lines_)
        if (l.kind == Kind::Append && l.hash == hash) return true;
    return false;
}

size_t RowPen::Clear() {
    const size_t dropped = lines_.size();
    ++clears_;
    // Set to nothing, not counted down: inside a retry the list still names deletes already counted out.
    counts_.clear();
    clients_ = {};
    lines_.clear();
    tombs_.clear();
    stood_ = false;
    SayTombsRefused();
    EndStretch(false);
    return dropped;
}

}  // namespace coop::row_pen
