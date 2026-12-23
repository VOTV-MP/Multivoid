// coop/content_fetch/fetch_table.cpp -- see fetch_table.h.
//
// How an ask fails. Denied for a send, or a broken stream: the id waits kRetryMs, and the third time it is refused. Denied
// as never announced or no longer kept: Denied, until the host names it again. Not the announced size, a wrong hash or a
// refusing check: refused at once. A full refused list does not forget: its kind asks for nothing more.
//
// The charge: an ask costs kChargeLeast when it goes out and the rest of its announced size when its stream begins, and
// nothing is given back, so a denied ask costs little and still cannot be repeated for ever.

#include "fetch_table.h"

#include <algorithm>

namespace coop::content_fetch {
namespace {

// What a file of `bytes` is charged in all, and past what its ask cost.
uint64_t CostOf(uint32_t bytes) { return std::max(bytes, FetchTable::kChargeLeast); }
uint64_t RestOf(uint32_t bytes) { return CostOf(bytes) - FetchTable::kChargeLeast; }

}  // namespace

void FetchTable::SetKind(uint8_t kind, uint32_t largest) {
    std::lock_guard<std::mutex> lk(mu_);
    if (kind < kMaxKinds) largest_[kind] = largest;
}

void FetchTable::SetWantcheckOff(bool off) {
    std::lock_guard<std::mutex> lk(mu_);
    wantcheckOff_ = off;
}

// ---- the bookkeeping, all under mu_ ----

void FetchTable::SetState_(Entry& e, State state) {
    const auto count = [this](State s, int by) {
        if (s == State::Waiting) waiting_ += static_cast<size_t>(by);
        if (s == State::Asked || s == State::Ready) held_ += static_cast<size_t>(by);
        if (s == State::Ready) ready_ += static_cast<size_t>(by);
    };
    count(e.state, -1);
    count(state, 1);
    e.state = state;
    e.order = ++order_;
}

void FetchTable::Erase_(Entries_::iterator it) {
    SetState_(it->second, State::Denied);   // a state that is in no count
    entries_.erase(it);
}

void FetchTable::Event_(const FileKey& key, Told what, const char* why) { events_.push_back(Event{key.kind, what, key.id, why}); }

Counts* FetchTable::CountsFor_(uint8_t kind) {
    ++countsRevision_;
    return &counts_[kind < kMaxKinds ? kind : 0];
}

void FetchTable::Refuse_(Entries_::iterator it) {
    const FileKey key = it->first;
    Erase_(it);
    if (refusedCount_[key.kind] >= kRefusedPerKind || !refused_.insert(key).second) return;
    if (++refusedCount_[key.kind] < kRefusedPerKind) return;
    stopped_ |= static_cast<uint8_t>(1u << key.kind);
    newlyStopped_ |= static_cast<uint8_t>(1u << key.kind);
}

uint8_t* FetchTable::FaultsOf_(const FileKey& key) {
    for (auto& f : faults_)
        if (f.first == key) return &f.second;
    if (faults_.size() >= kFaultIdsMax) faults_.erase(faults_.begin());
    faults_.emplace_back(key, uint8_t{0});
    return &faults_.back().second;
}

// One transport fault of the file: it waits, or with the last one allowed it is refused.
void FetchTable::Fault_(Entries_::iterator it, uint64_t nowMs, const char* why, bool countFailed) {
    const FileKey key = it->first;
    Entry& e = it->second;
    if (countFailed) ++CountsFor_(key.kind)->failed;
    if (++*FaultsOf_(key) >= kFaultsMax) {
        faults_.erase(std::find_if(faults_.begin(), faults_.end(), [&key](const auto& f) { return f.first == key; }));
        Event_(key, Told::Refused, rule::kThird);
        Refuse_(it);
        return;
    }
    Event_(key, Told::Retried, why);
    if (!e.wish) {
        Erase_(it);
        return;
    }
    SetState_(e, State::Waiting);
    e.streaming = false;
    e.stream = 0;
    e.notBeforeMs = nowMs + kRetryMs;
}

void FetchTable::NoteUnasked_(uint8_t kind, const Id& id, const char* why) {
    Unasked& u = unasked_[Known_(kind) ? kind : kMaxKinds];
    if (u.count != UINT32_MAX) ++u.count;
    u.kind = kind;
    u.id = id;
    u.rule = why;
}

// The net thread comes here from Admit: a fixed ring, nothing allocated.
void FetchTable::NoteOwnEnd_(const FileKey& key) {
    ownEnds_[ownEndAt_] = {key, true};
    ownEndAt_ = (ownEndAt_ + 1) % kOwnEndsKept;
}

bool FetchTable::TakeOwnEnd_(const FileKey& key) {
    for (auto& end : ownEnds_) {
        if (!end.second || !(end.first == key)) continue;
        end.second = false;
        return true;
    }
    return false;
}

// The streams refused at Admit for their size: the net thread only marked them.
void FetchTable::Settle_() {
    if (!anyMisSized_) return;
    anyMisSized_ = false;
    std::vector<FileKey> marked;
    for (const auto& kv : entries_)
        if (kv.second.misSized) marked.push_back(kv.first);
    for (const FileKey& key : marked) {
        ++CountsFor_(key.kind)->failed;
        Event_(key, Told::Refused, rule::kSize);
        Refuse_(entries_.find(key));
    }
}

FetchTable::Entries_::iterator FetchTable::Oldest_(State state,
                                                   const std::function<bool(const FileKey&, const Entry&)>& fits) {
    auto best = entries_.end();
    for (auto it = entries_.begin(); it != entries_.end(); ++it) {
        if (it->second.state != state || (best != entries_.end() && it->second.order >= best->second.order)) continue;
        if (fits(it->first, it->second)) best = it;
    }
    return best;
}

// ---- the kind's wishes ----

FetchTable::Needed FetchTable::Need_(const FileKey& key, uint32_t bytes) {
    if (!Known_(key.kind)) return Needed::Refused;
    if ((stopped_ >> key.kind) & 1u) return Needed::Stopped;
    if (refused_.count(key) != 0) return Needed::Refused;
    const bool fits = bytes != 0 && bytes <= largest_[key.kind];
    const auto it = entries_.find(key);
    if (it != entries_.end()) {
        Entry& e = it->second;
        e.wish = true;   // an ask still out serves a wish that came back
        if (fits && e.state != State::Asked && e.state != State::Ready) e.bytes = bytes;
        return Needed::Known;
    }
    if (!fits) return Needed::Oversize;
    if (entries_.size() >= kEntriesMax) return Needed::Full;
    Entry& e = entries_[key];
    e.bytes = bytes;
    e.order = ++order_;
    ++waiting_;
    return Needed::Taken;
}

FetchTable::Needed FetchTable::Need(uint8_t kind, const Id& id, uint32_t bytes) {
    std::lock_guard<std::mutex> lk(mu_);
    return Need_(FileKey{kind, id}, bytes);
}

FetchTable::Needed FetchTable::Announced(uint8_t kind, const Id& id, uint32_t bytes) {
    std::lock_guard<std::mutex> lk(mu_);
    const FileKey key{kind, id};
    const Needed needed = Need_(key, bytes);
    const auto it = entries_.find(key);
    if (it != entries_.end() && it->second.state == State::Denied) SetState_(it->second, State::Waiting);
    return needed;
}

void FetchTable::Forget(uint8_t kind, const Id& id) {
    std::lock_guard<std::mutex> lk(mu_);
    const auto it = entries_.find(FileKey{kind, id});
    if (it == entries_.end()) return;
    const State s = it->second.state;
    if (s == State::Asked || s == State::Ready) it->second.wish = false;   // runs to its end, then is dropped
    else Erase_(it);
}

void FetchTable::RoomCame(uint8_t kind) {
    std::lock_guard<std::mutex> lk(mu_);
    const auto it = Oldest_(State::NoRoom, [kind](const FileKey& k, const Entry&) { return k.kind == kind; });
    if (it != entries_.end()) SetState_(it->second, State::Waiting);
}

bool FetchTable::Refused(uint8_t kind, const Id& id) const {
    std::lock_guard<std::mutex> lk(mu_);
    return refused_.count(FileKey{kind, id}) != 0;
}

// ---- the asks ----

void FetchTable::Pump(uint64_t nowMs, Gates gates, const SendWant& send) {
    std::unique_lock<std::mutex> lk(mu_);
    if (waiting_ == 0 || (gates.show & gates.fetch) == 0 || nowMs < sendRetryAtMs_) return;
    Settle_();
    while (held_ < kSlotsMax) {
        uint64_t reserved = 0;   // the rest of the asks whose streams have not begun
        for (const auto& kv : entries_)
            if (kv.second.state == State::Asked && !kv.second.streaming) reserved += RestOf(kv.second.asked);
        const auto it = Oldest_(State::Waiting, [&](const FileKey& k, const Entry& e) {
            if (((stopped_ >> k.kind) & 1u) || !gates.Shows(k.kind) || !gates.Fetches(k.kind) || nowMs < e.notBeforeMs) return false;
            if (charged_ + reserved + CostOf(e.bytes) <= kChargeBound) return true;
            boundHit_ = true;
            return false;
        });
        if (it == entries_.end()) return;
        const FileKey key = it->first;
        const uint32_t bytes = it->second.bytes;
        const uint64_t order = it->second.order;
        // The ask is recorded before it leaves: an answer on the net thread finds it.
        it->second.asked = bytes;
        it->second.streaming = false;
        SetState_(it->second, State::Asked);
        Counts* const c = CountsFor_(key.kind);
        ++c->asked;
        c->bytesAsked += bytes;
        lk.unlock();
        const bool sent = send(key.kind, key.id);
        lk.lock();
        if (sent) {
            ++wantsSent_;
            charged_ += kChargeLeast;
            continue;
        }
        const auto again = entries_.find(key);
        if (again != entries_.end() && again->second.state == State::Asked && !again->second.streaming) {
            SetState_(again->second, State::Waiting);
            again->second.order = order;
            --c->asked;
            c->bytesAsked -= bytes;
        }
        sendRetryAtMs_ = nowMs + kSendRetryMs;
        return;
    }
}

bool FetchTable::Denied(uint8_t kind, const Id& id, DenyWhy why, uint64_t nowMs) {
    std::lock_guard<std::mutex> lk(mu_);
    const FileKey key{kind, id};
    const bool ownEnd = why == DenyWhy::SendFailed && TakeOwnEnd_(key);
    const auto it = entries_.find(key);
    if (it == entries_.end() || it->second.state != State::Asked || it->second.streaming) {
        if (ownEnd) ++ownEndDenials_;
        return ownEnd;
    }
    ++denialsTaken_;
    const bool fault = why == DenyWhy::SendFailed;
    // A denied ask is not a download: it is counted nowhere, unless it is the fault that refuses the id.
    const bool last = fault && *FaultsOf_(key) + 1 >= kFaultsMax;
    Counts* const c = CountsFor_(kind);
    if (!last) {
        --c->asked;
        c->bytesAsked -= it->second.asked;
    }
    if (fault) {
        Fault_(it, nowMs, rule::kSendFailed, last);
        return true;
    }
    Event_(key, Told::Denied, why == DenyWhy::NeverAnnounced ? rule::kNeverAnnounced : rule::kNoLongerKept);
    if (it->second.wish) SetState_(it->second, State::Denied);
    else Erase_(it);
    return true;
}

// ---- a stream ----

bool FetchTable::Admit(uint64_t stream, uint8_t kind, const Id& id, uint32_t totalBytes) {
    std::lock_guard<std::mutex> lk(mu_);
    const FileKey key{kind, id};
    const char* why = rule::kUnasked;
    if (Known_(kind)) {
        const auto it = entries_.find(key);
        if (it != entries_.end()) {
            Entry& e = it->second;
            if (e.state == State::Asked && !e.streaming) {
                e.streaming = true;   // the ask has its answer, whichever way this goes
                if (totalBytes != e.asked) {
                    e.misSized = true;
                    anyMisSized_ = true;
                    NoteOwnEnd_(key);
                    return false;
                }
                e.stream = stream;
                charged_ += RestOf(e.asked);
                records_[stream] = Rec{key, generation_, nullptr, false};
                return true;
            }
            if (e.state == State::Asked || e.state == State::Ready) why = rule::kSecond;
        }
    }
    if (wantcheckOff_) {
        records_[stream] = Rec{key, generation_, nullptr, true};
        return true;
    }
    NoteUnasked_(kind, id, why);
    NoteOwnEnd_(key);
    return false;
}

void FetchTable::NoteMalformed() {
    std::lock_guard<std::mutex> lk(mu_);
    NoteUnasked_(kMaxKinds, Id{}, rule::kUnasked);
}

bool FetchTable::Record(uint64_t stream, FileKey& out) const {
    std::lock_guard<std::mutex> lk(mu_);
    const auto it = records_.find(stream);
    if (it == records_.end()) return false;
    out = it->second.file;
    return true;
}

void FetchTable::Verdict(uint64_t stream, const char* refusal) {
    std::lock_guard<std::mutex> lk(mu_);
    const auto it = records_.find(stream);
    if (it != records_.end()) it->second.refusal = refusal;
}

bool FetchTable::Arrived(uint64_t stream, std::shared_ptr<void> product) {
    std::lock_guard<std::mutex> lk(mu_);
    const auto rec = records_.find(stream);
    if (rec == records_.end()) return true;
    const Rec r = rec->second;
    records_.erase(rec);
    if (r.unasked) {   // only under the red: it lands nowhere, and the kind is told it was admitted
        Event_(r.file, Told::Refused, rule::kAdmittedUnasked);
        return true;
    }
    if (r.generation != generation_) {
        NoteOwnEnd_(r.file);
        return false;
    }
    const auto it = entries_.find(r.file);
    if (it == entries_.end() || it->second.state != State::Asked || it->second.stream != stream) return true;
    SetState_(it->second, State::Ready);
    it->second.product = std::move(product);
    return true;
}

void FetchTable::Aborted(uint64_t stream, bool gone, uint64_t nowMs) {
    std::lock_guard<std::mutex> lk(mu_);
    const auto rec = records_.find(stream);
    if (rec == records_.end()) return;
    const Rec r = rec->second;
    records_.erase(rec);
    NoteOwnEnd_(r.file);
    if (r.unasked) {
        Event_(r.file, Told::Refused, rule::kAdmittedUnasked);
        return;
    }
    if (r.generation != generation_) return;
    const auto it = entries_.find(r.file);
    if (it == entries_.end() || it->second.state != State::Asked || it->second.stream != stream) return;
    if (gone) {
        // The ask is out again, with no stream: the host's denial of the cut one can end it.
        it->second.streaming = false;
        it->second.stream = 0;
        return;
    }
    if (r.refusal) {
        ++CountsFor_(r.file.kind)->failed;
        Event_(r.file, Told::Refused, r.refusal);
        Refuse_(it);
        return;
    }
    Fault_(it, nowMs, rule::kBroken, true);
}

// ---- each tick ----

void FetchTable::Collect(std::vector<Event>& into) {
    std::lock_guard<std::mutex> lk(mu_);
    Settle_();
    into.insert(into.end(), events_.begin(), events_.end());
    events_.clear();
    uint32_t notes = kNotesPerTick;   // a flood of Begins costs the game thread a bounded loop
    for (Unasked& u : unasked_)
        for (; u.count != 0 && notes != 0; --u.count, --notes) into.push_back(Event{u.kind, Told::Unasked, u.id, u.rule});
}

void FetchTable::Land(Gates gates, const LandFn& land) {
    std::unique_lock<std::mutex> lk(mu_);
    Entries_::iterator it = entries_.end();
    for (;;) {
        if (ready_ == 0) return;
        it = Oldest_(State::Ready, [](const FileKey&, const Entry& e) { return !e.landing; });
        if (it == entries_.end()) return;
        const bool wanted = it->second.wish, shows = gates.Shows(it->first.kind);
        if (wanted && shows) break;
        // Downloaded, and nobody wants or may see it now: dropped. A wish that stays waits to ask again.
        Counts* const c = CountsFor_(it->first.kind);
        ++c->landed;
        c->bytesLanded += it->second.asked;
        if (!wanted) {
            Erase_(it);
            continue;
        }
        it->second.product.reset();
        it->second.streaming = false;
        it->second.stream = 0;
        SetState_(it->second, State::Waiting);
    }
    const FileKey key = it->first;
    const std::shared_ptr<void> product = std::move(it->second.product);
    it->second.landing = true;
    lk.unlock();
    const Landed landed = land(key.kind, key.id, product.get());
    lk.lock();
    it = entries_.find(key);
    if (it == entries_.end() || !it->second.landing) return;
    Entry& e = it->second;
    e.landing = false;
    Counts* const c = CountsFor_(key.kind);
    if (landed == Landed::Kept) {
        ++c->landed;
        c->bytesLanded += e.asked;
        Erase_(it);
        return;
    }
    ++c->failed;
    if (landed == Landed::Refuse) {
        Event_(key, Told::Refused, rule::kKindRefused);
        Refuse_(it);
        return;
    }
    if (!e.wish) {
        Erase_(it);
        return;
    }
    e.streaming = false;
    e.stream = 0;
    SetState_(e, State::NoRoom);
}

bool FetchTable::TakeStopped(uint8_t& kind) {
    std::lock_guard<std::mutex> lk(mu_);
    for (uint8_t k = 0; k < kMaxKinds; ++k) {
        if (((newlyStopped_ >> k) & 1u) == 0) continue;
        newlyStopped_ &= static_cast<uint8_t>(~(1u << k));
        kind = k;
        return true;
    }
    return false;
}

bool FetchTable::TakeBoundReached() {
    std::lock_guard<std::mutex> lk(mu_);
    if (!boundHit_ || boundSaid_) return false;
    boundSaid_ = true;
    return true;
}

// ---- the edges ----

void FetchTable::ClearWorld_() {
    Settle_();   // a refusal marked already is a refusal
    entries_.clear();
    faults_.clear();
    waiting_ = held_ = ready_ = 0;
    ++generation_;
    for (Counts& c : counts_) c = Counts{};
    ++countsRevision_;
    sendRetryAtMs_ = 0;
}

void FetchTable::WorldChange() {
    std::lock_guard<std::mutex> lk(mu_);
    ClearWorld_();
}

void FetchTable::Disconnect() {
    std::lock_guard<std::mutex> lk(mu_);
    ClearWorld_();
    records_.clear();
    refused_.clear();
    events_.clear();
    for (Unasked& u : unasked_) u = Unasked{};
    for (auto& end : ownEnds_) end.second = false;
    std::fill(std::begin(refusedCount_), std::end(refusedCount_), uint16_t{0});
    stopped_ = newlyStopped_ = 0;
    boundHit_ = boundSaid_ = false;
    charged_ = 0;
}

// ---- the numbers ----

Counts FetchTable::CountsOf(uint8_t kind) const {
    std::lock_guard<std::mutex> lk(mu_);
    return kind < kMaxKinds ? counts_[kind] : Counts{};
}
uint32_t FetchTable::CountsRevision() const { std::lock_guard<std::mutex> lk(mu_); return countsRevision_; }
size_t FetchTable::Entries() const { std::lock_guard<std::mutex> lk(mu_); return entries_.size(); }
size_t FetchTable::Outstanding() const { std::lock_guard<std::mutex> lk(mu_); return held_; }
size_t FetchTable::Waiting() const { std::lock_guard<std::mutex> lk(mu_); return waiting_; }
size_t FetchTable::Records() const { std::lock_guard<std::mutex> lk(mu_); return records_.size(); }
uint64_t FetchTable::Charged() const { std::lock_guard<std::mutex> lk(mu_); return charged_; }
uint32_t FetchTable::WantsSent() const { std::lock_guard<std::mutex> lk(mu_); return wantsSent_; }
uint32_t FetchTable::DenialsTaken() const { std::lock_guard<std::mutex> lk(mu_); return denialsTaken_; }
uint32_t FetchTable::OwnEndDenials() const { std::lock_guard<std::mutex> lk(mu_); return ownEndDenials_; }

}  // namespace coop::content_fetch
