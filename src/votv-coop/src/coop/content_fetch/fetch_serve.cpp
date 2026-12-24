// coop/content_fetch/fetch_serve.cpp -- see fetch_serve.h.

#include "fetch_serve.h"

#include <algorithm>
#include <iterator>

namespace coop::content_fetch {

void FetchServe::Deny_(int slot, const FileKey& file, DenyWhy why) {
    ++denied_[static_cast<size_t>(why)];
    if (!mute_ && calls_.deny) calls_.deny(slot, file.kind, file.id, why);
}

const FetchServe::Flight* FetchServe::FlightOf_(const Slot& s, const FileKey& file) {
    for (const Flight& f : s.flying)
        if (f.file == file) return &f;
    return nullptr;
}

FetchServe::Answer FetchServe::OnWant(int slot, uint8_t kind, const Id& id) {
    if (!Valid_(slot)) return Answer::NotAPeer;
    if (!calls_.known || !calls_.known(kind)) return Answer::UnknownKind;
    Slot& s = slots_[slot];
    const FileKey file{kind, id};
    for (Flight& f : s.flying) {
        if (!(f.file == file)) continue;
        if (f.again) return Answer::Duplicate;
        f.again = true;
        return Answer::Queued;
    }
    const bool queued = std::any_of(s.queue.begin(), s.queue.end(), [&file](const Waiting& w) { return w.file == file; });
    if (queued) return Answer::Duplicate;
    if (s.queue.size() >= kQueuePerSlot) return Answer::QueueFull;
    if (calls_.sizeOf(kind, id) == 0) {
        Deny_(slot, file, DenyWhy::NeverAnnounced);
        return Answer::Denied;
    }
    s.queue.push_back(Waiting{file, s.sent.count(file) != 0});
    return Answer::Queued;
}

// A token back for each kRepeatRefillMs since the last one, up to the burst.
void FetchServe::Refill_(Slot& s, uint64_t nowMs) {
    if (s.refillAt == 0 || nowMs <= s.refillAt) return;
    const uint64_t back = (nowMs - s.refillAt) / kRepeatRefillMs;
    if (back == 0) return;
    s.tokens = static_cast<uint32_t>(std::min<uint64_t>(kRepeatBurst, s.tokens + back));
    s.refillAt = s.tokens >= kRepeatBurst ? 0 : s.refillAt + back * kRepeatRefillMs;
}

void FetchServe::Remember_(Slot& s, const FileKey& file) {
    if (s.sent.size() >= kSentMax) {
        for (auto it = s.sent.begin(); it != s.sent.end();)
            it = calls_.sizeOf(it->kind, it->id) != 0 ? std::next(it) : s.sent.erase(it);
    }
    s.sent.insert(file);
}

// First asks in their order, then repeats in theirs; an ask whose file is still being read is stepped over and stays.
void FetchServe::Serve_(int slot, uint64_t nowMs) {
    Slot& s = slots_[slot];
    for (const bool repeats : {false, true}) {
        size_t at = 0;
        while (at < s.queue.size() && s.flying.size() < static_cast<size_t>(kStreamsPerSlot)) {
            if (s.queue[at].repeat != repeats) {
                ++at;
                continue;
            }
            if (repeats && s.tokens == 0) return;
            const Waiting next = s.queue[at];
            const uint32_t size = calls_.sizeOf(next.file.kind, next.file.id);
            const Ready ready = size != 0 && calls_.readyOf ? calls_.readyOf(next.file.kind, next.file.id) : Ready::Yes;
            if (ready == Ready::Reading) {   // before the share: a file that cannot start must not stop the slot by not fitting
                ++at;
                continue;
            }
            if (size != 0 && ready == Ready::Yes && !calls_.allows(nowMs, slot, next.file.kind, next.file.id, size)) return;
            const coop::net::bulk::BytesPtr bytes =
                size != 0 && ready == Ready::Yes ? calls_.bytesOf(next.file.kind, next.file.id) : nullptr;
            s.queue.erase(s.queue.begin() + static_cast<std::ptrdiff_t>(at));
            if (!bytes) {   // it was queued because the kind gave it out
                Deny_(slot, next.file, DenyWhy::NoLongerKept);
                continue;
            }
            s.flying.push_back(Flight{next.file, false, nowMs, 0});
            if (!calls_.start(slot, s.epoch, next.file.kind, next.file.id, bytes)) {
                s.flying.pop_back();
                Deny_(slot, next.file, DenyWhy::SendFailed);
                continue;
            }
            s.flying.back().charge = calls_.spend(nowMs, slot, next.file.kind, next.file.id, bytes->size());
            lastServed_ = slot;
            Remember_(s, next.file);
            if (next.repeat) {
                --s.tokens;
                if (s.refillAt == 0) s.refillAt = nowMs;
            }
        }
    }
}

// The upload share lets so many streams start: the turn goes round, the guest after the last one served asked first.
void FetchServe::Tick(uint64_t nowMs) {
    constexpr int kGuests = coop::players::kMaxPeers - 1;
    const int after = lastServed_;
    for (int i = 0; i < kGuests; ++i) {
        const int slot = 1 + (after + i) % kGuests;
        Refill_(slots_[slot], nowMs);
        Serve_(slot, nowMs);
    }
}

void FetchServe::StreamEnded(int slot, uint32_t epoch, uint8_t kind, const Id& id, bool delivered, uint64_t nowMs) {
    if (!Valid_(slot) || slots_[slot].epoch != epoch) return;   // the occupant left: nobody is owed an end
    Slot& s = slots_[slot];
    const FileKey file{kind, id};
    const Flight* const flight = FlightOf_(s, file);
    if (!flight) return;
    const Flight ended = *flight;
    s.flying.erase(s.flying.begin() + (flight - s.flying.data()));
    if (!delivered) {
        Deny_(slot, file, DenyWhy::SendFailed);   // no other end of the ask is on the wire
        return;
    }
    if (calls_.delivered) calls_.delivered(slot, ended.charge, ended.startMs, nowMs);
    if (ended.again) s.queue.push_back(Waiting{file, true});   // the ask that crossed this end, under the repeats' bucket
}

bool FetchServe::IsServing(uint8_t kind, const Id& id) const {
    const FileKey file{kind, id};
    return std::any_of(std::begin(slots_), std::end(slots_), [&file](const Slot& s) { return FlightOf_(s, file) != nullptr; });
}

void FetchServe::PeerLeft(int slot) {
    if (!Valid_(slot)) return;
    Slot& s = slots_[slot];
    const uint32_t epoch = s.epoch + 1;
    s = Slot{};
    s.epoch = epoch;
}

void FetchServe::WorldChange() {
    for (Slot& s : slots_) {
        s.sent.clear();
        s.tokens = kRepeatBurst;
        s.refillAt = 0;
    }
}

void FetchServe::Disconnect() {
    for (int slot = 1; slot < coop::players::kMaxPeers; ++slot) PeerLeft(slot);
}

size_t FetchServe::Queued(int slot) const { return Valid_(slot) ? slots_[slot].queue.size() : 0; }

int FetchServe::InFlight(int slot) const { return Valid_(slot) ? static_cast<int>(slots_[slot].flying.size()) : 0; }

uint32_t FetchServe::Denials(DenyWhy why) const { return denied_[static_cast<size_t>(why)]; }

uint32_t FetchServe::DenialsOwed() const {
    uint32_t n = 0;
    for (const uint32_t d : denied_) n += d;
    return n;
}

}  // namespace coop::content_fetch
