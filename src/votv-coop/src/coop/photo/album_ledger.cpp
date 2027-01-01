// coop/photo/album_ledger.cpp -- see album_ledger.h.

#include "album_ledger.h"

#include "ue_wrap/core/log.h"

#include <algorithm>

namespace coop::album_ledger {

uint32_t NextOwnNumber(uint32_t atLeast, uint32_t slot) {
    return atLeast + (slot + kNumberStep - atLeast % kNumberStep) % kNumberStep;
}

bool OwnNumber(uint32_t number, uint32_t slot) { return number % kNumberStep == slot; }

bool NumberInReach(uint32_t number, uint32_t albumEnd) {
    return number < kGuestNumberBound && number <= albumEnd + kReachPastEnd;
}

bool PicturesHaveRoom(int pictures, uint64_t bytes, size_t more) {
    return pictures < kGuestPictureRoom && bytes + more <= kGuestPictureByteRoom;
}

bool PrintsHaveRoom(uint64_t printedBytes, size_t more) { return printedBytes + more <= kGuestPrintByteRoom; }

void Ledger::Tidy(std::map<uint32_t, Owed>::iterator it) {
    const Owed& o = it->second;
    if (!o.picture && !o.printed && !o.deleted) owed_.erase(it);
}

void Ledger::OwePicture(uint32_t number) { owed_[number].picture = true; }

void Ledger::OwePrinted(uint32_t number) { owed_[number].printed = true; }

void Ledger::OweDeleted(uint32_t number) {
    const auto it = owed_.find(number);
    if (it == owed_.end()) {
        owed_[number].deleted = true;
        return;
    }
    if (it->second.picture && !it->second.printed && !Travels(number)) {
        owed_.erase(it);
        return;
    }
    it->second.deleted = true;
}

bool Ledger::NextPicture(uint32_t& number) const {
    if (travelling_) return false;
    for (const auto& [n, o] : owed_) {
        if (!o.picture) continue;
        number = n;
        return true;
    }
    return false;
}

void Ledger::Started(uint32_t number) {
    travelling_ = true;
    travels_ = number;
}

void Ledger::Ended(uint32_t number, StreamEnd end) {
    if (!Travels(number)) return;
    travelling_ = false;
    const auto it = owed_.find(number);
    if (it == owed_.end()) return;
    switch (end) {
    case StreamEnd::Done:
        it->second.picture = false;
        Tidy(it);
        break;
    case StreamEnd::Refused:
        owed_.erase(it);
        break;
    case StreamEnd::Again:  // deleted while it travelled: only a print still needs the bytes
        if (it->second.deleted && !it->second.printed) owed_.erase(it);
        break;
    }
}

void Ledger::Drop(uint32_t number) {
    if (Travels(number)) travelling_ = false;
    owed_.erase(number);
}

int Ledger::Words(Word w, uint32_t* out, int max, bool ahead) const {
    int count = 0;
    for (const auto& [n, o] : owed_) {
        if (count >= max) break;
        if (o.picture && !ahead) continue;
        const bool ready = w == Word::Printed ? o.printed : o.deleted && !o.printed;
        if (ready) out[count++] = n;
    }
    return count;
}

void Ledger::WordSent(uint32_t number, Word w) {
    const auto it = owed_.find(number);
    if (it == owed_.end()) return;
    (w == Word::Printed ? it->second.printed : it->second.deleted) = false;
    Tidy(it);
}

void Arrivals::Add(Arrival&& arrival) {
    for (Arrival& a : waiting_) {
        if (a.number != arrival.number) continue;
        a = std::move(arrival);
        return;
    }
    waiting_.push_back(std::move(arrival));
}

bool Arrivals::Has(uint32_t number) const {
    return std::any_of(waiting_.begin(), waiting_.end(), [number](const Arrival& a) { return a.number == number; });
}

bool Arrivals::Note(uint32_t number, Word w, uint32_t from) {
    for (Arrival& a : waiting_) {
        if (a.number != number) continue;
        if (std::none_of(a.words.begin(), a.words.end(), [w](const Noted& n) { return n.word == w; }))
            a.words.push_back(Noted{w, from});
        return true;
    }
    return false;
}

bool Arrivals::Pop(Arrival& out) {
    if (waiting_.empty()) return false;
    out = std::move(waiting_.front());
    waiting_.pop_front();
    return true;
}

int Arrivals::From(int slot) const {
    return static_cast<int>(
        std::count_if(waiting_.begin(), waiting_.end(), [slot](const Arrival& a) { return a.slot == slot; }));
}

uint64_t Arrivals::Bytes() const {
    uint64_t total = 0;
    for (const Arrival& a : waiting_) total += a.bytes.size();
    return total;
}

uint32_t Arrivals::End() const {
    uint32_t end = 0;
    for (const Arrival& a : waiting_) end = std::max(end, a.number + 1);
    return end;
}

void Kept::Put(uint32_t number, std::vector<uint8_t>&& bytes) {
    for (auto it = kept_.begin(); it != kept_.end(); ++it) {
        if (it->first != number) continue;
        kept_.erase(it);
        break;
    }
    kept_.emplace_back(number, std::move(bytes));
    while (static_cast<int>(kept_.size()) > kKeptEmptied) kept_.pop_front();
}

const std::vector<uint8_t>* Kept::Of(uint32_t number) const {
    for (const auto& [n, bytes] : kept_)
        if (n == number) return &bytes;
    return nullptr;
}

namespace {

// The words `w` a ledger would say now, as a list.
std::vector<uint32_t> Said(const Ledger& l, Word w) {
    uint32_t out[kWordsPerMessage];
    const int n = l.Words(w, out, kWordsPerMessage);
    return std::vector<uint32_t>(out, out + n);
}

bool Next(const Ledger& l, uint32_t want) {
    uint32_t n = 0;
    return l.NextPicture(n) && n == want;
}

}  // namespace

bool RunSelftest() {
    int total = 0, failed = 0;
    const auto check = [&](bool ok, const char* what) {
        ++total;
        if (ok) return;
        ++failed;
        UE_LOGE("photo_album selftest: FAIL -- %s", what);
    };
    const std::vector<uint32_t> none, three{3}, five{5};
    {   // one picture at a time, the lowest first; its words wait for it
        Ledger l;
        l.OwePicture(19);
        l.OwePicture(3);
        l.OwePrinted(3);
        check(Next(l, 3), "the lowest number goes first");
        l.Started(3);
        uint32_t n = 0;
        check(!l.NextPicture(n) && Said(l, Word::Printed) == none, "one travels, and its word waits");
        l.Ended(3, StreamEnd::Done);
        check(Next(l, 19) && Said(l, Word::Printed) == three, "the word goes after its picture");
        l.WordSent(3, Word::Printed);
        l.Started(19);
        l.Ended(19, StreamEnd::Done);
        check(l.Empty(), "all said");
    }
    {   // taken and deleted before it started: nothing; printed too: the bytes, then both words
        Ledger l;
        l.OwePicture(3);
        l.OweDeleted(3);
        check(l.Empty(), "a deleted picture that never started");
        l.OwePicture(5);
        l.OwePrinted(5);
        l.OweDeleted(5);
        check(Next(l, 5) && Said(l, Word::Deleted) == none, "a printed, deleted picture still goes");
        l.Started(5);
        l.Ended(5, StreamEnd::Done);
        check(Said(l, Word::Printed) == five && Said(l, Word::Deleted) == none, "printed goes before deleted");
        l.WordSent(5, Word::Printed);
        check(Said(l, Word::Deleted) == five, "deleted follows");
        l.WordSent(5, Word::Deleted);
        check(l.Empty(), "both said");
    }
    {   // deleted while it travels
        Ledger l;
        l.OwePicture(3);
        l.Started(3);
        l.OweDeleted(3);
        check(Said(l, Word::Deleted) == none, "the deletion waits for the stream's end");
        l.Ended(3, StreamEnd::Done);
        check(Said(l, Word::Deleted) == three, "and follows it");
        Ledger busy;
        busy.OwePicture(3);
        busy.Started(3);
        busy.OweDeleted(3);
        busy.Ended(3, StreamEnd::Again);
        check(busy.Empty(), "a busy stream of a deleted picture is not tried again");
        busy.OwePicture(5);
        busy.Started(5);
        busy.OwePrinted(5);
        busy.OweDeleted(5);
        busy.Ended(5, StreamEnd::Again);
        check(Next(busy, 5), "unless it was printed");
    }
    {   // Busy, a refusal, a leave
        Ledger l;
        l.OwePicture(3);
        l.Started(3);
        l.Ended(3, StreamEnd::Again);
        check(Next(l, 3), "a busy stream is tried again");
        l.Started(3);
        l.OwePrinted(3);
        l.Ended(3, StreamEnd::Refused);
        check(l.Empty(), "a refused picture takes its words with it");
        l.OwePicture(3);
        l.Started(3);
        l = Ledger{};
        l.Ended(3, StreamEnd::Done);
        check(l.Empty(), "an end after the peer left");
    }
    {   // words on a waiting arrival, in the order they came
        Arrivals a;
        a.Add(Arrival{3, 1, 7, {1, 2}, {}});
        check(a.Note(3, Word::Printed, 9) && a.Note(3, Word::Deleted, 9) && a.Note(3, Word::Printed, 9), "noted");
        check(!a.Note(4, Word::Printed, 9) && a.End() == 4 && a.From(1) == 1 && a.Bytes() == 2, "what waits is counted");
        Arrival out;
        check(a.Pop(out) && out.words.size() == 2 && out.words[0].word == Word::Printed &&
                  out.words[1].word == Word::Deleted,
              "the words come in order, once each");
        a.Add(Arrival{3, 1, 7, {1}, {}});
        a.Note(3, Word::Deleted, 9);
        a.Add(Arrival{3, 0, 8, {1, 2, 3}, {}});
        check(a.Size() == 1 && a.Pop(out) && out.words.empty() && out.bytes.size() == 3, "a newer picture replaces");
    }
    {   // a print and a deletion that cross
        Ledger l;
        l.OweDeleted(3);
        l.OwePrinted(3);
        check(Said(l, Word::Printed) == three && Said(l, Word::Deleted) == none, "the print is said first");
        Kept kept;
        kept.Put(3, {1, 2});
        check(kept.Of(3) && kept.Of(3)->size() == 2 && !kept.Of(4), "the emptied bytes are there for the print");
        for (uint32_t n = 100; n < 100 + kKeptEmptied; ++n) kept.Put(n, {1});
        check(!kept.Of(3) && kept.Of(100), "only the last ones are kept");
    }
    {   // numbers and the album's limits
        check(NextOwnNumber(0, 0) == 0 && NextOwnNumber(1, 0) == 16 && NextOwnNumber(5, 3) == 19 &&
                  NextOwnNumber(19, 3) == 19 && NextOwnNumber(20, 3) == 35,
              "a peer's own numbers");
        check(OwnNumber(35, 3) && !OwnNumber(35, 4), "whose number");
        check(NumberInReach(256, 0) && !NumberInReach(257, 0) && !NumberInReach(kGuestNumberBound, kGuestNumberBound),
              "a number in reach");
        check(PicturesHaveRoom(255, 0, 1) && !PicturesHaveRoom(256, 0, 1) &&
                  PicturesHaveRoom(0, kGuestPictureByteRoom - 1, 1) && !PicturesHaveRoom(0, kGuestPictureByteRoom, 1),
              "the pictures' room");
        check(PrintsHaveRoom(kGuestPrintByteRoom - 1, 1) && !PrintsHaveRoom(kGuestPrintByteRoom, 1),
              "the printed copies' own room");
    }
    {   // a number the host holds a print of alone: the print's bytes go, then printed, then deleted
        Ledger l;
        l.OwePicture(3);
        l.OwePrinted(3);
        l.OweDeleted(3);
        check(Next(l, 3) && Said(l, Word::Printed) == none && Said(l, Word::Deleted) == none, "the bytes go first");
        l.Started(3);
        l.Ended(3, StreamEnd::Done);
        check(Said(l, Word::Printed) == three && Said(l, Word::Deleted) == none, "then the print is said");
        l.WordSent(3, Word::Printed);
        check(Said(l, Word::Deleted) == three, "then the deletion");
    }
    {   // the paces
        coop::net::IntentBucket pictures, words, numbers;
        int taken = 0;
        for (int i = 0; i < 9; ++i) taken += pictures.Take(kPictureTake, 1000) ? 1 : 0;
        check(taken == 8 && pictures.Take(kPictureTake, 2000), "eight pictures at once, then one a second");
        check(words.TakeN(kWordTake, 1000, 64.0f) && !words.Take(kWordTake, 1000) && words.TakeN(kWordTake, 2000, 4.0f),
              "sixty-four words at once, then four a second");
        check(numbers.TakeN(kNumberTake, 1000, kReachPastEnd + 1.0f) && !numbers.TakeN(kNumberTake, 1000, kNumberStep) &&
                  numbers.TakeN(kNumberTake, 2000, kNumberStep),
              "the whole reach at once, then one number of its own a second");
    }
    if (failed == 0) UE_LOGI("photo_album selftest: ALL PASS (%d checks)", total);
    return failed == 0;
}

}  // namespace coop::album_ledger
