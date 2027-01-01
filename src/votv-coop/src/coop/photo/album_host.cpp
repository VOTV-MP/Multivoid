// coop/photo/album_host.cpp -- see coop/photo/album_host.h.

#include "coop/photo/album_host.h"

#include "album_header.h"
#include "album_ledger.h"
#include "album_send.h"
#include "album_state.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/refusal_tally.h"
#include "coop/net/session.h"
#include "coop/player/slot_count.h"  // kMaxPeers
#include "ue_wrap/core/log.h"
#include "ue_wrap/devices/photo_album.h"

#include <algorithm>
#include <atomic>
#include <mutex>
#include <optional>
#include <set>
#include <vector>

namespace coop::album_host {
namespace {

namespace B = coop::net::bulk;
namespace L = coop::album_ledger;
namespace PA = ue_wrap::photo_album;
namespace Send = coop::album_send;
namespace State = coop::album_sync::state;

constexpr int kSeats = coop::players::kMaxPeers;

const char* const kCauses[] = {"a picture of too many bytes", "a picture while too many wait", "a picture with another header",
                               "past the sender's pace",      "bytes that are no such picture", "a number that is not theirs",
                               "a number past the album's reach", "a number already taken",     "the album is full",
                               "a word of a wrong shape"};
static_assert(std::size(kCauses) == static_cast<size_t>(Refusal::kCount), "a name for each cause");

// What the host held at the instant a joiner's save was cut.
struct Cut {
    std::set<uint32_t> holds;
    std::set<uint32_t> printed;
};

std::atomic<coop::net::Session*> g_session{nullptr};
std::atomic<uint64_t>            g_refused[static_cast<int>(Refusal::kCount)];
coop::net::RefusalTally          g_tally{"photo_album"};  // game thread
bool                             g_installed = false;
bool                             g_headerOff = false;     // written before the taker is published
bool                             g_joinOff = false;

std::optional<Cut>      g_cut[kSeats];
bool                    g_stale[kSeats] = {};
bool                    g_toldFull[kSeats] = {};
coop::net::IntentBucket g_words[kSeats];
coop::net::IntentBucket g_numbers[kSeats];  // how far each guest lengthens the album

// The pictures' pace is judged on the net thread.
struct Pace {
    uint32_t                gen = 0;
    coop::net::IntentBucket bucket;
};
std::mutex g_paceMu;
Pace       g_pace[kSeats];

coop::net::Session* Hosting() {
    coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->role() == coop::net::Role::Host ? s : nullptr;
}

void Count(Refusal cause) { g_refused[static_cast<int>(cause)].fetch_add(1, std::memory_order_relaxed); }

// Game thread: counted and said through the tally. False, for a take to return.
bool Refused(int slot, Refusal cause) {
    Count(cause);
    g_tally.Note(static_cast<uint8_t>(slot), kCauses[static_cast<int>(cause)], coop::net::RefusalTally::Clock::now());
    return false;
}

// ---- a guest's picture ----

B::Reason Admit(int slot, uint32_t number, uint32_t bytes) {
    coop::net::Session* const s = Hosting();
    if (!s || slot < 1 || slot >= kSeats) return B::Reason::SinkRefused;
    if (!State::Up()) return B::Reason::Busy;  // the sender tries again
    // What needs no bytes is judged before they are taken.
    if (!L::OwnNumber(number, static_cast<uint32_t>(slot))) return Count(Refusal::Number), B::Reason::SinkRefused;
    if (number >= L::kGuestNumberBound) return Count(Refusal::Reach), B::Reason::SinkRefused;
    if (bytes > L::kGuestPictureBytes) return Count(Refusal::Size), B::Reason::SinkRefused;
    if (State::WaitingNow(slot) >= L::kArrivalsPerGuest) return Count(Refusal::Waiting), B::Reason::Busy;
    if (!g_headerOff) {  // before the header is out there is nothing to hold a picture to
        const coop::album_header::State header = coop::album_header::Now();
        if (header == coop::album_header::State::NotMade) return B::Reason::Busy;  // the sender tries again
        if (header == coop::album_header::State::Failed) return Count(Refusal::Header), B::Reason::SinkRefused;
    }
    const uint32_t gen = s->peerGenerationForSlot(slot);
    std::lock_guard<std::mutex> lk(g_paceMu);
    Pace& p = g_pace[slot];
    if (p.gen != gen) {  // the seat's next occupant starts full
        p.gen = gen;
        p.bucket.Reset();
    }
    if (!p.bucket.Take(L::kPictureTake, coop::net::NowMs())) return Count(Refusal::Pace), B::Reason::Busy;
    return B::kAdmitted;
}

bool Check(int, const std::vector<uint8_t>& jpeg, bool& headerMatches) {
    headerMatches = coop::album_header::Matches(jpeg.data(), jpeg.size());
    if (!coop::album_header::Walks(jpeg.data(), jpeg.size(), L::kGuestPictureBytes)) return Count(Refusal::Walk), false;
    if (!headerMatches && !g_headerOff) return Count(Refusal::Header), false;
    return true;
}

// Told once until the album has room again.
void SayFull(coop::net::Session& s, int slot, uint32_t number) {
    if (g_toldFull[slot]) return;
    g_toldFull[slot] = Send::SendWords(s, slot, coop::net::AlbumOp::Full, &number, 1);
}

bool Take(int slot, uint32_t connection, uint32_t number, std::vector<uint8_t>&& jpeg, bool headerMatches) {
    coop::net::Session* const s = Hosting();
    if (!s || slot < 1 || slot >= kSeats || !State::Known()) return false;
    std::vector<int32_t> pictures, printed;
    if (!PA::Sizes(pictures, printed)) return false;
    const uint32_t end = std::max(static_cast<uint32_t>(pictures.size()), State::WaitingEnd());
    if (!L::NumberInReach(number, end)) {
        SayFull(*s, slot, number);
        return Refused(slot, Refusal::Reach);
    }
    // A number is taken while a picture or a printed copy stands under it. What the host has there goes to the sender and
    // overwrites its own: the bytes (the print's when the picture is gone), then what became of them.
    const bool hasPicture = number < pictures.size() && pictures[number] > 0;
    const bool hasPrint = number < printed.size() && printed[number] > 0;
    if (hasPicture || hasPrint) {
        Send::Owe(slot, Send::What::Picture, number);
        if (hasPrint) Send::Owe(slot, Send::What::Printed, number);
        if (!hasPicture) Send::Owe(slot, Send::What::Deleted, number);
        return Refused(slot, Refusal::Occupied);
    }
    if (State::Waiting(number)) return Refused(slot, Refusal::Occupied);
    int held = State::WaitingCount();
    uint64_t total = State::WaitingBytes();
    for (const int32_t n : pictures) {
        held += n > 0 ? 1 : 0;
        total += static_cast<uint64_t>(n);
    }
    if (!L::PicturesHaveRoom(held, total, jpeg.size())) {
        SayFull(*s, slot, number);
        return Refused(slot, Refusal::AlbumFull);
    }
    if (number >= end && !g_numbers[slot].TakeN(L::kNumberTake, coop::net::NowMs(), static_cast<float>(number + 1 - end)))
        return Refused(slot, Refusal::Pace);
    g_toldFull[slot] = false;
    UE_LOGI("photo_album: slot %d gave picture %u (%zu bytes, the encoder's header: %s)", slot, number, jpeg.size(),
            headerMatches ? "yes" : "no");
    State::Wait(L::Arrival{number, slot, connection, std::move(jpeg), {}});
    return true;
}

// A stream refused at its start or its walk, or told to come again. A number past the guests' bound was refused on the net
// thread, and its sender is told here that the album is full.
void RefusedAtTheDoor(int slot, uint32_t number) {
    coop::net::Session* const s = Hosting();
    if (!s || slot < 1 || slot >= kSeats || !State::Up()) return;  // not up yet: nothing was judged
    g_tally.Note(static_cast<uint8_t>(slot), "a picture refused at its start or its walk",
                 coop::net::RefusalTally::Clock::now());
    if (number >= L::kGuestNumberBound && L::OwnNumber(number, static_cast<uint32_t>(slot))) SayFull(*s, slot, number);
}

const Send::Taker kHostTaker{&Admit, &Check, &Take, &RefusedAtTheDoor};

// ---- a joiner ----

// What the joiner's save lacks, on its new ledger.
void OweDifference(int slot, const Cut& cut, const std::vector<int32_t>& pictures) {
    std::set<uint32_t> numbers = cut.holds;
    numbers.insert(State::Printed().begin(), State::Printed().end());
    for (size_t n = 0; n < pictures.size(); ++n)
        if (pictures[n] > 0) numbers.insert(static_cast<uint32_t>(n));
    for (const uint32_t n : numbers) {
        const bool had = cut.holds.count(n) != 0;
        const bool has = n < pictures.size() && pictures[n] > 0;
        const bool newPrint = State::Printed().count(n) != 0 && cut.printed.count(n) == 0;
        // A picture that came, and one that came, was printed and deleted: its print still needs the bytes.
        if (!had && (has || newPrint)) Send::Owe(slot, Send::What::Picture, n);
        if (newPrint) Send::Owe(slot, Send::What::Printed, n);
        if (!has && (had || newPrint)) Send::Owe(slot, Send::What::Deleted, n);
    }
}

// A joiner that has emptied its album is owed all of it.
void OweAllOfIt(int slot, const std::vector<int32_t>& pictures) {
    const Cut nothing;
    OweDifference(slot, nothing, pictures);
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_installed) return;  // asked again every pump tick
    g_installed = true;
    g_headerOff = coop::config::ResolveFlag(::coop::config_registry::rows::album_header_off);
    g_joinOff = coop::config::ResolveFlag(::coop::config_registry::rows::album_join_off);
    Send::SetHostTaker(&kHostTaker);
}

void Tick() {
    if (g_tally.Open()) g_tally.Flush(coop::net::RefusalTally::Clock::now());
}

void OnAsk(coop::net::Session& session, const coop::net::AlbumPayload& p, uint8_t senderSlot) {
    if (session.role() != coop::net::Role::Host) return;
    const int slot = senderSlot;
    if (slot < 1 || slot >= kSeats) return;
    const bool print = p.op == coop::net::AlbumOp::Printed;
    if ((!print && p.op != coop::net::AlbumOp::Deleted) || p.count == 0 || p.count > L::kWordsPerMessage || p.pad != 0) {
        Refused(slot, Refusal::Shape);
        return;
    }
    if (!State::Known()) return;
    if (!g_words[slot].TakeN(L::kWordTake, coop::net::NowMs(), static_cast<float>(p.count))) {
        Refused(slot, Refusal::Pace);
        return;
    }
    const L::Word w = print ? L::Word::Printed : L::Word::Deleted;
    const uint32_t from = session.PeerConnectionOf(slot);
    const uint32_t end = std::max(static_cast<uint32_t>(std::max(PA::Count(), 0)), State::WaitingEnd());
    for (int i = 0; i < p.count; ++i) {
        const uint32_t n = p.n[i];
        if (n >= end) {
            Refused(slot, Refusal::Number);
            continue;
        }
        if (State::NoteWaiting(n, w, from)) continue;  // applied when the picture is written
        if (PA::Size(static_cast<int32_t>(n)) == 0 && !State::LatelyEmptied(n)) continue;
        State::ApplyWord(n, w, from);
    }
}

void QueueConnectBroadcastForSlot(int slot) {
    coop::net::Session* const s = Hosting();
    if (!s || slot < 1 || slot >= kSeats) return;
    coop::album_header::Make();
    if (!State::Known()) {
        UE_LOGW("photo_album: the album is not up -- slot %d is told nothing of it", slot);
        return;
    }
    std::vector<int32_t> pictures, printed;
    if (!PA::Sizes(pictures, printed)) return;
    // The cut and the stale mark stay until this occupant leaves or a new cut is made: a second world-ready of the same
    // occupant is owed everything since its save again, on a ledger started over.
    Send::Close(slot);
    Send::Open(slot);
    g_toldFull[slot] = false;
    const bool stale = g_stale[slot];
    if (stale) Send::SendWords(*s, slot, coop::net::AlbumOp::Anew, nullptr, 0);  // ahead of `From` on the one lane
    const uint32_t end = std::max(static_cast<uint32_t>(pictures.size()), State::WaitingEnd());
    Send::SendWords(*s, slot, coop::net::AlbumOp::From, &end, 1);
    if (stale) {
        OweAllOfIt(slot, pictures);
        UE_LOGI("photo_album: slot %d joined on an older save -- it empties its album and is sent all of it", slot);
    } else if (g_cut[slot] && !g_joinOff) {
        OweDifference(slot, *g_cut[slot], pictures);
        UE_LOGI("photo_album: slot %d is owed what changed since its save was cut; the album ends at %u", slot, end);
    } else {
        UE_LOGI("photo_album: slot %d has no cut to compare with; the album ends at %u", slot, end);
    }
}

void CaptureJoinSnapshot(int slot) {
    if (slot < 1 || slot >= kSeats) return;
    g_stale[slot] = false;
    g_cut[slot].reset();
    std::vector<int32_t> pictures, printed;
    if (!Hosting() || !State::Known() || !PA::Sizes(pictures, printed)) return;
    Cut cut;
    for (size_t n = 0; n < pictures.size(); ++n)
        if (pictures[n] > 0) cut.holds.insert(static_cast<uint32_t>(n));
    cut.printed = State::Printed();
    g_cut[slot] = std::move(cut);
}

void NoteStaleJoin(int slot) {
    if (slot < 1 || slot >= kSeats) return;
    g_cut[slot].reset();
    g_stale[slot] = true;
}

void CancelJoinSnapshot(int slot) {
    if (slot < 1 || slot >= kSeats) return;
    g_cut[slot].reset();
    g_stale[slot] = false;
}

bool HoldsCut(int slot) { return slot >= 1 && slot < kSeats && g_cut[slot].has_value(); }

void OnPeerLeft(int slot) {
    if (slot < 0 || slot >= kSeats) return;
    Send::Close(slot);
    CancelJoinSnapshot(slot);
    g_words[slot].Reset();
    g_numbers[slot].Reset();
    g_toldFull[slot] = false;
    if (Hosting()) State::CutTailWhenAlone();  // the last guest may just have left
}

void OnDisconnect() {
    for (int slot = 0; slot < kSeats; ++slot) {
        g_cut[slot].reset();
        g_stale[slot] = false;
        g_words[slot].Reset();
        g_numbers[slot].Reset();
        g_toldFull[slot] = false;
    }
}

uint64_t RefusedCount(Refusal cause) { return g_refused[static_cast<int>(cause)].load(std::memory_order_relaxed); }

}  // namespace coop::album_host
