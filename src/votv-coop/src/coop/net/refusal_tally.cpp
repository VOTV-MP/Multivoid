// coop/net/refusal_tally.cpp -- see coop/net/refusal_tally.h.

#include "coop/net/refusal_tally.h"

#include <cstdio>

namespace coop::net {
namespace {

// "slot 1 x40, slot 2 x3, no sender x2" for the senders with a count; the last bucket reads "other x2".
void BySender(const std::uint32_t (&perSlot)[RefusalTally::kSlots], std::uint32_t noSender, char (&out)[160]) {
    out[0] = '\0';
    size_t n = 0;
    for (int i = 0; i < RefusalTally::kSlots && n + 24 < sizeof(out); ++i) {
        if (perSlot[i] == 0) continue;
        const int w = i == RefusalTally::kSlots - 1
                          ? std::snprintf(out + n, sizeof(out) - n, "%sother x%u", n ? ", " : "", perSlot[i])
                              : std::snprintf(out + n, sizeof(out) - n, "%sslot %d x%u", n ? ", " : "", i, perSlot[i]);
        if (w > 0) n += static_cast<size_t>(w);
    }
    if (noSender > 0 && n + 24 < sizeof(out))
        std::snprintf(out + n, sizeof(out) - n, "%sno sender x%u", n ? ", " : "", noSender);
}

// The summed line of a window: `when` says which ("in the 10 s after it", "before the session ended"). An event no peer
// caused ends it with its own text alone, since "refused a row from" names a sender.
void SaySum(const char* lane, std::uint32_t more, const char* when, const char* by, std::uint8_t lastSlot,
            const char* lastWhy) {
    if (lastSlot == RefusalTally::kNoSender)
        UE_LOGW("%s: %u more %s (%s) -- the last: %s", lane, more, when, by, lastWhy);
    else
        UE_LOGW("%s: refused %u more row(s) %s (%s) -- the last from slot %u: %s", lane, more, when, by,
                static_cast<unsigned>(lastSlot), lastWhy);
}

}  // namespace

void RefusalTally::Note(std::uint8_t slot, const char* why, Clock::time_point now) {
    if (open_ && now - openedAt_ < kWindow) {
        ++more_;
        if (slot == kNoSender) ++noSender_;
        else ++perSlot_[slot < kSlots - 1 ? slot : kSlots - 1];
        lastSlot_ = slot;
        lastWhy_ = why;
        return;
    }
    Flush(now);
    if (slot == kNoSender)
        UE_LOGW("%s: %s", lane_, why);
    else
        UE_LOGW("%s: refused a row from slot %u -- %s", lane_, static_cast<unsigned>(slot), why);
    open_ = true;
    openedAt_ = now;
    more_ = 0;
    noSender_ = 0;
    for (auto& c : perSlot_) c = 0;
}

void RefusalTally::Flush(Clock::time_point now) {
    if (!open_ || now - openedAt_ < kWindow) return;
    if (more_ > 0) {
        char by[160], when[48];
        BySender(perSlot_, noSender_, by);
        std::snprintf(when, sizeof(when), "in the %lld s after it", static_cast<long long>(kWindow.count()));
        SaySum(lane_, more_, when, by, lastSlot_, lastWhy_);
    }
    open_ = false;
    more_ = 0;
}

void RefusalTally::Clear() {
    // The session ends: an open window's sum is said now, since no later tick will close it.
    if (open_ && more_ > 0) {
        char by[160];
        BySender(perSlot_, noSender_, by);
        SaySum(lane_, more_, "before the session ended", by, lastSlot_, lastWhy_);
    }
    open_ = false;
    more_ = 0;
}

}  // namespace coop::net
