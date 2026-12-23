// coop/object_content/content_join.cpp -- who is owed which picture, and when it can land (see content_detail.h).
//
// HOST: each peer has a SEND SET of keys, never bytes (the bytes are the host's cached capture at the moment of sending):
// one stream at a time, the next on the previous one's End, a newer entry of the same object replacing a queued one. A
// joiner's set is filled at its world-ready from the revisions newer than its save's snapshot; a change fans out into every
// ready peer's set; a refused picture is answered by putting the host's own into the sender's.
// Announce-before-apply is ours: MTA orders everything in one stream (CGame.cpp:1371-1500, element data inline), ours orders by the
// Default lane, which the announce rides.
// CLIENT: a copy that cannot land yet is HELD -- its object has not been born, a local canvas is open on it, or the host has
// not yet announced its revision here (the claim rows it sent before the announce are then mirrored: Default is ordered) --
// at most kHeldMax of them and kHeldMaxBytes, and lands when the object's birth is announced, its kind learns its key, the
// canvas closes, or the announce arrives. A copy whose announce does not come within kAnnounceWaitMs is dropped, never
// applied; one whose board dies, or whose announce is superseded by a newer one, is dropped without opening the gate.
// Game thread.

#include "coop/object_content/content_detail.h"

#include "coop/interactables/device_occupancy.h"  // AnnounceRev: the host's word of a revision to a peer
#include "coop/net/net_clock.h"
#include "coop/net/refusal_tally.h"
#include "coop/object_content/content_dev.h"
#include "coop/object_content/kinds/custom_picture.h"   // OnPeerLeft
#include "coop/object_content/kinds/window_grime.h"     // OnPeerWorldReady: the window's picture is owed every joiner
#include "coop/player/slot_count.h"  // kMaxPeers
#include "coop/net/session.h"
#include "ue_wrap/core/log.h"

#include <deque>

namespace coop::object_content {
namespace detail::join {
namespace {

// The most objects one peer's send set names: the host's boards are few, and a set that outgrows this is not a board's.
constexpr size_t kSetMax = 256;

struct Entry {
    BoardKey board;
    int      src = -1;          // the slot whose change this is, for the budget's slot share
    bool     pushBack = false;  // the answer to that slot's own refused picture or claim: its share only, no board hold
    bool     said = false;      // the failed announce of this entry has been said
};

// The least gap between two tries of a slot whose announce could not be sent.
constexpr uint64_t kAnnounceRetryMs = 1000;

struct PeerSet {
    std::deque<Entry> queue;
    B::Handle         inflight;   // the stream on its way; one at a time
    uint64_t          retryAtMs = 0;   // a failed announce: not before this time
};
PeerSet g_sets[coop::players::kMaxPeers];

struct Held {
    Copy     copy;
    Why      why = Why::NoObject;
    uint64_t heldAtMs = 0;      // when it was first held: a wait for an announce is bounded from here
};
std::vector<Held> g_held;       // oldest first
bool              g_birth = false;
bool              g_announce = false;   // an announce of a held copy's board was heard since the last tick

// The copies the held list pushes out at its cap. No peer's row is refused here: the list's own bound dropped one, so
// the tally has no sender for it. The first drop is said at once, the rest summed by the tick's Flush and the
// session's Clear.
coop::net::RefusalTally g_capTally{"object_content"};

// A copy held for an announce or for a board's death leaves the list; `settle` says whether its end opens the pen-down gate
// (a copy superseded by a newer announce keeps the gate shut: the newer copy is coming).
void DropAt(size_t i, const char* why, bool settle) {
    const Held h = g_held[i];
    g_held.erase(g_held.begin() + static_cast<std::ptrdiff_t>(i));
    if (settle) state::Settle(h.copy.board);
    UE_LOGI("object_content: the held copy of board %016llx (revision %u) is dropped: %s",
            static_cast<unsigned long long>(h.copy.board.key), h.copy.rev, why);
}

// Tries the held copy at `i` again. True when it left the list (applied, or refused for good).
bool Retry(size_t i) {
    Held& h = g_held[i];
    const Why was = h.why;
    const BoardKey board = h.copy.board;
    const uint32_t rev = h.copy.rev;
    const sink::Applied r = sink::ApplyCopy(h.copy);
    switch (r) {
    case sink::Applied::WaitNoObject: h.why = Why::NoObject; break;
    case sink::Applied::WaitCanvas:   h.why = Why::CanvasOpen; break;
    case sink::Applied::WaitAnnounce: h.why = Why::WaitAnnounce; break;
    case sink::Applied::Done:
    case sink::Applied::Refused:      break;
    }
    const bool left = r == sink::Applied::Done || r == sink::Applied::Refused;
    if (was == Why::WaitAnnounce && r != sink::Applied::WaitAnnounce)
        UE_LOGI("object_content: the held copy of board %016llx (revision %u) is released: the host's announce of it arrived",
                static_cast<unsigned long long>(board.key), rev);
    if (left) g_held.erase(g_held.begin() + static_cast<std::ptrdiff_t>(i));
    return left;
}

size_t BytesOf(const Held& h) { return h.copy.bytes ? h.copy.bytes->size() : 0; }

// The stream to `slot` ended: its place is free for the next entry.
void OnEnd(int slot, B::Handle h, const B::SendStatus& st) {
    PeerSet& ps = g_sets[slot];
    if (!(ps.inflight == h)) return;
    ps.inflight = B::Handle{};
    if (st.state != B::SendState::Done)
        UE_LOGI("object_content: a copy for slot %d ended without being applied (%s)", slot, B::ReasonName(st.reason));
    if (ps.queue.empty()) dev::Note(dev::Event(dev::Seen::Drained, 0, 0, slot));
}

}  // namespace

void Enqueue(int slot, BoardKey b, int src, bool pushBack) {
    if (slot < 1 || slot >= coop::players::kMaxPeers || !IsHost()) return;
    const Adapter* const a = Find(b.kind);
    ObjectFacts f;
    if (!a || !a->facts(b.key, f)) return;  // an object this host has none of is nobody's to be sent
    PeerSet& ps = g_sets[slot];
    for (Entry& e : ps.queue) {
        if (!(e.board == b)) continue;
        e.src = src;  // a newer revision replaces the queued one: the entry names the object, the bytes come at send time
        e.pushBack = pushBack;
        return;
    }
    if (ps.queue.size() >= kSetMax) ps.queue.pop_front();
    ps.queue.push_back(Entry{b, src, pushBack, false});
}

void FanOut(BoardKey b, int except, int src) {
    coop::net::Session* const s = Sess();
    if (!s) return;
    for (int slot = 1; slot < coop::players::kMaxPeers; ++slot)
        if (slot != except && s->IsSlotWorldReady(slot)) Enqueue(slot, b, src);
}

void Pump(uint64_t nowMs) {
    coop::net::Session* const s = Sess();
    if (!s) return;
    for (int slot = 1; slot < coop::players::kMaxPeers; ++slot) {
        PeerSet& ps = g_sets[slot];
        if (ps.queue.empty() || ps.inflight.Valid() || nowMs < ps.retryAtMs || !s->IsSlotWorldReady(slot)) continue;
        for (auto it = ps.queue.begin(); it != ps.queue.end();) {
            // A picture of a kind with a claim key is streamed together with the host's announce of its revision, which the
            // peer waits for before it applies: an object whose key the kind cannot name cannot be announced, so its picture is
            // not sent. A kind with no claim key is streamed unannounced and applies on receipt.
            const Adapter* const a = Find(it->board.kind);
            const bool announced = a && Announces(*a);
            wchar_t claimKey[48];
            if (!a || (announced && !a->claimKeyOf(it->board.key, claimKey, sizeof(claimKey) / sizeof(claimKey[0])))) {
                UE_LOGW("object_content: board %016llx of kind %u has no claim key: its picture is not sent to slot %d",
                        static_cast<unsigned long long>(it->board.key), static_cast<unsigned>(it->board.kind), slot);
                it = ps.queue.erase(it);
                continue;
            }
            // A kind that numbers its own stream is captured FRESH at each send (a flush and an encode on this thread): the budget is
            // asked first, with the size of its last picture, and a capture that is paid for is always sent.
            const bool streamed = a->streamRev != nullptr;
            if (streamed && !coop::content_budget::Allows(nowMs, ItemOf(it->board), it->src, state::StreamedBytes(it->board))) {
                ++it;
                continue;
            }
            state::Picture pic;
            const state::Got got = state::Capture(it->board, nowMs, pic);
            if (got == state::Got::NoObject) {
                it = ps.queue.erase(it);
                continue;
            }
            if (got == state::Got::Soon || (!streamed && !coop::content_budget::Allows(nowMs, ItemOf(it->board), it->src, pic.bytes->size()))) {
                ++it;
                continue;
            }
            const B::Handle h = send::SendTo(slot, it->board, pic.rev, pic.bytes,
                                             [slot](B::Handle handle, const B::SendStatus& st) { OnEnd(slot, handle, st); });
            if (!h.Valid()) break;  // no sender is up: the next tick asks again
            // The announce goes after the stream is valid (an invalid one is asked again, and an announce first would repeat),
            // on the Default lane behind every claim row queued for the slot before it. Every stream to a peer passes here:
            // the live fan-out, a push-back, the join seed, a re-seed, the answer to a failed picture. The stream is never
            // left without its announce: the peer would hold the picture for nothing. A failed announce is asked again at
            // most once a second, and said once per entry.
            if (announced && !coop::device_occupancy::AnnounceRev(slot, claimKey, pic.rev)) {
                B::Cancel(h);
                ps.retryAtMs = nowMs + kAnnounceRetryMs;
                if (!it->said) {
                    it->said = true;
                    UE_LOGW("object_content: the announce of board %016llx (revision %u) to slot %d was not sent: its stream is "
                            "cancelled and asked again", static_cast<unsigned long long>(it->board.key), pic.rev, slot);
                }
                break;
            }
            coop::content_budget::Spend(nowMs, ItemOf(it->board), it->src, pic.bytes->size(), !it->pushBack);
            dev::Event out(dev::Seen::StreamOut, it->board.kind, it->board.key, slot, pic.rev);
            out.bytes = pic.bytes->data();
            out.len = pic.bytes->size();
            dev::Note(out);
            ps.inflight = h;
            ps.queue.erase(it);
            break;
        }
    }
}

bool Idle(int slot) {
    return slot >= 1 && slot < coop::players::kMaxPeers && g_sets[slot].queue.empty() && !g_sets[slot].inflight.Valid();
}

void ClearSlot(int slot) {
    if (slot < 0 || slot >= coop::players::kMaxPeers) return;
    const B::Handle live = g_sets[slot].inflight;
    g_sets[slot] = PeerSet{};  // before the cancel: its end callback finds no stream of this slot's to act on
    if (live.Valid()) B::Cancel(live);
}

void Hold(const Copy& c, Why why) {
    for (size_t i = 0; i < g_held.size(); ++i) {
        if (!(g_held[i].copy.board == c.board)) continue;
        state::Settle(c.board);  // the older copy was replaced by a newer: one of the ends of a copy
        g_held.erase(g_held.begin() + static_cast<std::ptrdiff_t>(i));
        break;
    }
    g_held.push_back(Held{c, why, coop::net::NowMs()});
    if (why == Why::WaitAnnounce)
        UE_LOGI("object_content: the copy of board %016llx (revision %u) is held until the host announces it",
                static_cast<unsigned long long>(c.board.key), c.rev);
    while (g_held.size() > 1 && (g_held.size() > kHeldMax || HeldBytes() > kHeldMaxBytes)) {
        state::Settle(g_held.front().copy.board);
        g_capTally.Note(coop::net::RefusalTally::kNoSender, "dropped the oldest held copy: the held list is at its cap",
                        coop::net::RefusalTally::Clock::now());
        g_held.erase(g_held.begin());
    }
}

size_t HeldCount() { return g_held.size(); }

size_t HeldBytes() {
    size_t n = 0;
    for (const Held& h : g_held) n += BytesOf(h);
    return n;
}

bool HeldWhy(BoardKey b, Why& out) {
    for (const Held& h : g_held)
        if (h.copy.board == b) {
            out = h.why;
            return true;
        }
    return false;
}

void NoteBirth(void* cls) {
    if (g_held.empty() || g_birth) return;
    for (int i = 0; i < Count(); ++i) {
        const Adapter* const a = At(i);
        if (a->ownsClass && a->ownsClass(cls)) {
            g_birth = true;
            return;
        }
    }
}

void NoteKnown(BoardKey b) {
    if (g_birth) return;
    for (const Held& h : g_held) {
        if (h.why == Why::NoObject && h.copy.board == b) {
            g_birth = true;
            return;
        }
    }
}

void NoteAnnounce(BoardKey b) {
    if (g_announce) return;
    for (const Held& h : g_held) {
        if (h.why == Why::WaitAnnounce && h.copy.board == b) {
            g_announce = true;
            return;
        }
    }
}

void TickHeld(uint64_t nowMs) {
    g_capTally.Flush(coop::net::RefusalTally::Clock::now());
    const bool birth = g_birth;
    const bool announce = g_announce;
    g_birth = false;
    g_announce = false;
    for (size_t i = 0; i < g_held.size();) {
        const Held& h = g_held[i];
        if (h.why == Why::WaitAnnounce) {
            // A newer announce than the held copy's: a newer copy is coming, so this one never lands and the gate stays shut.
            if (announce && state::AnnouncedNewerThan(h.copy.board, h.copy.rev)) {
                DropAt(i, "the host announced a newer revision", false);
                continue;
            }
            if (announce && Retry(i)) continue;
            // Fail closed: applying on a timer would bring back the race the hold exists to close.
            if (g_held[i].why == Why::WaitAnnounce && nowMs > g_held[i].heldAtMs &&
                nowMs - g_held[i].heldAtMs >= kAnnounceWaitMs) {
                UE_LOGW("object_content: the host did not announce revision %u of board %016llx within %llu ms",
                        g_held[i].copy.rev, static_cast<unsigned long long>(g_held[i].copy.board.key),
                        static_cast<unsigned long long>(kAnnounceWaitMs));
                DropAt(i, "no announce came", true);
                continue;
            }
        } else if (birth && h.why == Why::NoObject && Retry(i)) {
            continue;
        }
        ++i;
    }
}

void CanvasClosed(BoardKey b) {
    for (size_t i = 0; i < g_held.size();) {
        const Held& h = g_held[i];
        if (!(h.copy.board == b) || h.why != Why::CanvasOpen || !Retry(i)) ++i;
    }
}

void DropHeldOf(BoardKey b) {
    for (size_t i = 0; i < g_held.size(); ++i) {
        if (!(g_held[i].copy.board == b)) continue;
        DropAt(i, "its board is gone", false);
        return;
    }
}

void ClearHeld() {
    g_held.clear();
    g_birth = false;
    g_announce = false;
    g_capTally.Clear();
}

}  // namespace detail::join

void OnPeerWorldReady(int slot) {
    if (!detail::IsHost() || slot < 1 || slot >= coop::players::kMaxPeers) return;
    custom_picture::OnPeerWorldReady(slot);   // the host's picture table, behind its save
    window_grime::OnPeerWorldReady(slot);     // the window's picture, which carries the stream position the joiner holds its draws against
    std::vector<detail::state::Owed> owed;
    detail::state::OwedTo(slot, owed);
    for (const detail::state::Owed& o : owed) {
        const Adapter* const a = Find(o.board.kind);
        wchar_t claimKey[48];
        if (!a) continue;
        if (Announces(*a)) {
            if (!a->claimKeyOf(o.board.key, claimKey, sizeof(claimKey) / sizeof(claimKey[0]))) continue;
            // The revision first, so the joiner's pen-down waits for the copy; then the copy (whose own stream announces again,
            // which is what the joiner's apply waits for: this one only starts the gate before the stream does).
            coop::device_occupancy::AnnounceRev(slot, claimKey, o.rev);
        }
        dev::Note(dev::Event(dev::Seen::Owed, o.board.kind, o.board.key, slot, o.rev));
        // The drill's red (never set in play): the joiner is told of the revision and is sent no copy.
        if (!dev::Red().joinOff) detail::join::Enqueue(slot, o.board, -1);
    }
    if (!owed.empty() && detail::join::Idle(slot)) dev::Note(dev::Event(dev::Seen::Drained, 0, 0, slot));
    detail::state::ForgetSnapshot(slot);
    if (!owed.empty()) UE_LOGI("object_content: slot %d is owed %zu board picture(s) newer than its save", slot, owed.size());
}

void CaptureJoinSnapshot(int slot) {
    detail::state::SnapshotFor(slot);
    dev::Note(dev::Event(dev::Seen::JoinCut, 0, 0, slot));
}

void NoteStaleJoin(int slot) {
    detail::state::SnapshotFromDisk(slot);
    dev::Note(dev::Event(dev::Seen::JoinCut, 0, 0, slot));
}

void OnPeerLeft(int slot) {
    custom_picture::OnPeerLeft(slot);
    window_grime::OnPeerLeft(slot);   // its ask pacing and a picture it was still owed
    detail::join::ClearSlot(slot);
    detail::state::ForgetSnapshot(slot);
}

void QueueBoardTo(int slot, Kind kind, Key key) { detail::join::Enqueue(slot, detail::BoardKey{kind, key}, slot, true); }

void OnCanvasClosed(Kind kind, Key key) { detail::join::CanvasClosed(detail::BoardKey{kind, key}); }

void OnObjectKnown(Kind kind, Key key) { detail::join::NoteKnown(detail::BoardKey{kind, key}); }

void OnObjectGone(Kind kind, Key key) {
    const detail::BoardKey b{kind, key};
    detail::join::DropHeldOf(b);
    detail::state::Forget(b);
}

}  // namespace coop::object_content
