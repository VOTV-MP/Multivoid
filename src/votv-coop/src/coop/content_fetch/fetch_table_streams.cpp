// coop/content_fetch/fetch_table_streams.cpp -- see fetch_table.h: what a stream does to an ask, named by (connection, id):
// admitted on the net thread, judged on a worker, and landed for the game thread or ended.

#include "fetch_table.h"

#include <utility>

namespace coop::content_fetch {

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
                    ownEnds_.Note(key);
                    return false;
                }
                if (((downloads_ >> kind) & 1u) == 0) {
                    e.streaming = false;   // nothing runs: the host's denial of this stream ends the ask
                    e.switchedOff = true;
                    ownEnds_.Note(key);
                    return false;
                }
                e.switchedOff = false;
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
    ownEnds_.Note(key);
    return false;
}

void FetchTable::NoteMalformed() {
    std::lock_guard<std::mutex> lk(mu_);
    NoteUnasked_(kMaxKinds, Id{}, rule::kUnasked);
}

bool FetchTable::Record(uint64_t stream, FileKey& out, bool& unasked) const {
    std::lock_guard<std::mutex> lk(mu_);
    const auto it = records_.find(stream);
    if (it == records_.end()) return false;
    out = it->second.file;
    unasked = it->second.unasked;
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
        ownEnds_.Note(r.file);
        return false;
    }
    const auto it = entries_.find(r.file);
    if (it == entries_.end() || it->second.state != State::Asked || it->second.stream != stream) return true;
    it->second.notOnDisk = false;   // the whole file was here: read it, if it was kept, the next time it is wanted
    if (missed_.erase(r.file) != 0) ++standingRevision_;
    it->second.fromDisk = false;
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
    ownEnds_.Note(r.file);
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

}  // namespace coop::content_fetch
