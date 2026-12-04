// coop/world/decal_inbox.cpp -- see coop/world/decal_inbox.h.

#include "coop/world/decal_inbox.h"
#include "coop/world/spill_replay.h"

#include "coop/interactables/grime_decal_client.h"
#include "coop/net/refusal_tally.h"

namespace coop::decal_inbox {
namespace {

// The words of a joiner's whole replay (the four records, each at its cap). The reliable drain hands every word that arrived
// to the receiver in one pass (event_feed.cpp's TryGetReliable loop) and the client's tick takes the inbox once a frame, and not at
// all until its world is announced, so the inbox holds the replay whole: a smaller one dropped the marks, which go last.
constexpr size_t kWordCap = coop::spill_sync::kMaxSpills + coop::spill_sync::kMaxLeaves + coop::spill_sync::kMaxBlood +
                            coop::spill_sync::kMaxWorldMarks;
// The grime messages one tick may hold: a joiner's whole drain (1000 rows and more) and a client frame hitch.
constexpr size_t kGrimeCap = 4096;
// The entries reserved up front in each of the two buffers (the filling one and the one a tick applies), so a tick regrows neither.
constexpr size_t kReserve = 256;

std::vector<Entry> g_inbox;    // filling
std::vector<Entry> g_taken;    // what the last Take handed out
size_t g_words = 0, g_grime = 0;   // the two counts the caps bound
bool g_doneIn = false;             // a drain-done sits in the filling buffer: a message dropped now came after it
uint32_t g_dropped = 0;
coop::net::RefusalTally g_tally{"spill"};   // a host message dropped at the door: the inbox was full

void Reserve() {
    if (g_inbox.capacity() < kReserve) g_inbox.reserve(kReserve);
}

bool Push(const Entry& e, bool word) {
    size_t& count = word ? g_words : g_grime;
    if (count >= (word ? kWordCap : kGrimeCap)) {   // a burst past the inbox: counted, never dropped unseen
        ++g_dropped;
        g_tally.Note(0, word ? "a host word past the inbox cap is dropped at the door" : "a grime message past the inbox cap is dropped at the door",
                     coop::net::RefusalTally::Clock::now());
        if (!word) coop::grime_decal_client::OnInboxDrop(g_doneIn);
        return false;
    }
    Reserve();
    g_inbox.push_back(e);
    ++count;
    return true;
}

}  // namespace

bool PushWord(const coop::net::SpillPayload& word) {
    Entry e;
    e.kind = Entry::Kind::Word;
    e.word = word;
    return Push(e, /*word=*/true);
}

bool PushChange(const coop::net::GrimeChange& change) {
    Entry e;
    e.kind = Entry::Kind::Change;
    e.change = change;
    return Push(e, /*word=*/false);
}

bool PushBind(const coop::net::DecalBindPayload& bind) {
    Entry e;
    e.kind = Entry::Kind::Bind;
    e.bind = bind;
    return Push(e, /*word=*/false);
}

bool PushDone(const coop::net::DecalDrainDonePayload& done) {
    Entry e;
    e.kind = Entry::Kind::Done;
    e.done = done;
    const bool pushed = Push(e, /*word=*/false);
    if (pushed) g_doneIn = true;
    return pushed;
}

const std::vector<Entry>& Take() {
    g_taken.clear();
    g_taken.swap(g_inbox);   // the filling buffer becomes the applied one, and the applied one's storage fills next
    g_words = g_grime = 0;
    g_doneIn = false;
    Reserve();
    return g_taken;
}

uint32_t Dropped() { return g_dropped; }

void Flush() { g_tally.Flush(coop::net::RefusalTally::Clock::now()); }

void Clear() {
    g_inbox.clear();
    g_words = g_grime = 0;
    g_doneIn = false;
}

}  // namespace coop::decal_inbox
