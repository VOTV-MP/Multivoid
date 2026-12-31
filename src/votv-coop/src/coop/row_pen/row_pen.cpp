// coop/row_pen/row_pen.cpp -- see coop/row_pen/row_pen.h.

#include "coop/row_pen/row_pen.h"

#include "ue_wrap/core/log.h"

namespace coop::row_pen {
namespace {

constexpr auto kHoldTime = std::chrono::seconds(20);
// About 4 KB at the bound; legitimate entries are a handful.
constexpr size_t kHeldCap = 256;

constexpr size_t kParkCap = 256;
// A row's blob is bounded by the wire (tens of KB), so the bytes are bounded as well as the lines.
constexpr size_t kParkBytesCap = size_t{2} << 20;

}  // namespace

void RowPen::SayTombsRefused() {
    if (tombsRefused_ == 0) return;
    UE_LOGW("%s: %zu unmatched delete(s) were refused at the %zu-entry bound", lane_, tombsRefused_, kHeldCap);
    tombsRefused_ = 0;
}

void RowPen::SayRefused() {
    if (refused_ == 0) return;
    UE_LOGW("%s: %zu line(s) were refused while the lane could not take it -- the pen was full", lane_, refused_);
    refused_ = 0;
}

bool RowPen::HoldDelete(uint64_t hash, uint8_t senderSlot, Clock::time_point now) {
    if (tombs_.size() >= kHeldCap) {
        if (tombsRefused_++ == 0)
            UE_LOGW("%s: tombstone REFUSED (hash=%016llx, from slot %u) -- at the %zu-entry bound", lane_,
                    static_cast<unsigned long long>(hash), static_cast<unsigned>(senderSlot), kHeldCap);
        return false;
    }
    SayTombsRefused();
    tombs_.push_back({hash, now + kHoldTime});
    return true;
}

bool RowPen::ConsumeDelete(uint64_t hash) {
    for (auto it = tombs_.begin(); it != tombs_.end(); ++it) {
        if (it->hash == hash) {
            tombs_.erase(it);
            return true;
        }
    }
    return false;
}

void RowPen::ExpireDeletes(Clock::time_point now) {
    for (auto it = tombs_.begin(); it != tombs_.end();) {
        if (now >= it->until) {
            UE_LOGW("%s: delete for hash %016llx expired unmatched", lane_, static_cast<unsigned long long>(it->hash));
            it = tombs_.erase(it);
        } else {
            ++it;
        }
    }
}

void RowPen::RestampDeletes(Clock::time_point now) {
    for (Tomb& t : tombs_) t.until = now + kHoldTime;
}

void RowPen::RetryDeletes(ApplyDeleteFn apply) {
    for (auto it = tombs_.begin(); it != tombs_.end();) {
        if (apply(it->hash)) it = tombs_.erase(it);
        else ++it;
    }
}

size_t RowPen::HeldDeletes() {
    return tombs_.size();
}

bool RowPen::Park(Kind kind, std::vector<uint8_t>&& blob, uint64_t hash, uint8_t senderSlot) {
    if (kind == Kind::Order && !lines_.empty() && lines_.back().kind == Kind::Order &&
        lines_.back().senderSlot == senderSlot) {
        const size_t bytes = bytes_ - lines_.back().blob.size() + blob.size();
        if (bytes > kParkBytesCap) {
            if (refused_++ == 0)
                UE_LOGW("%s: an order line from slot %u REFUSED while the lane cannot take it -- %zu bytes "
                        "already wait", lane_, static_cast<unsigned>(senderSlot), bytes_);
            return false;
        }
        bytes_ = bytes;
        lines_.back().blob = std::move(blob);
        return true;
    }
    if (lines_.size() >= kParkCap || bytes_ + blob.size() > kParkBytesCap) {
        if (refused_++ == 0)
            UE_LOGW("%s: a line from slot %u REFUSED while the lane cannot take it -- %zu line(s), %zu bytes "
                    "already wait", lane_, static_cast<unsigned>(senderSlot), lines_.size(), bytes_);
        return false;
    }
    bytes_ += blob.size();
    lines_.push_back({kind, std::move(blob), hash, senderSlot});
    return true;
}

size_t RowPen::Drain(ReplayFn replay, size_t budget) {
    size_t n = 0;
    while (!lines_.empty() && n < budget) {
        Line l = std::move(lines_.front());
        lines_.pop_front();
        bytes_ -= l.blob.size();
        const uint32_t clears = clears_;
        const bool applied = replay(l.kind, l.blob, l.hash, l.senderSlot);
        if (clears != clears_) break;  // the lane cleared the pen inside the replay: it is already empty
        if (!applied) {
            bytes_ += l.blob.size();
            lines_.push_front(std::move(l));
            break;
        }
        ++n;
    }
    if (lines_.empty()) SayRefused();
    return n;
}

size_t RowPen::Parked() {
    return lines_.size();
}

void RowPen::ForEachParked(size_t upTo, VisitFn fn, void* ctx) {
    size_t i = 0;
    for (const Line& l : lines_) {
        if (i++ >= upTo) return;
        fn(ctx, l.kind, l.blob, l.hash, l.senderSlot);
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
    SayRefused();
    SayTombsRefused();
    tombs_.clear();
    lines_.clear();
    bytes_ = 0;
    return dropped;
}

}  // namespace coop::row_pen
