// coop/object_content/content_join.cpp -- who is owed which picture, and when it can land (see content_detail.h).
//
// HOST: each peer has a SEND SET of keys, never bytes (the bytes are the host's cached capture at the moment of sending):
// one stream at a time, the next on the previous one's End, a newer entry of the same object replacing a queued one. A
// joiner's set is filled at its world-ready from the revisions newer than its save's snapshot; a change fans out into every
// ready peer's set; a refused picture is answered by putting the host's own into the sender's.
// CLIENT: a copy that cannot land yet is HELD -- its object has not been born, or a local canvas is open on it -- at most
// kHeldMax of them, and lands when the object's birth is announced, its kind learns its key, or the canvas closes. Game thread.

#include "coop/object_content/content_detail.h"

#include "coop/interactables/device_occupancy.h"  // AnnounceRev: the host's word of a revision to a joiner
#include "coop/net/net_clock.h"
#include "coop/object_content/content_dev.h"
#include "coop/player/slot_count.h"  // kMaxPeers
#include "coop/net/session.h"
#include "ue_wrap/core/log.h"

#include <deque>

namespace coop::object_content {
namespace detail::join {
namespace {

// The most copies a peer holds for objects or canvases that are not ready. The oldest goes first, and its fate settles the
// gate as any end of a copy does.
constexpr size_t kHeldMax = 64;
// The most objects one peer's send set names: the host's boards are few, and a set that outgrows this is not a board's.
constexpr size_t kSetMax = 256;

struct Entry {
    BoardKey board;
    int      src = -1;   // the slot whose change this is, for the budget's slot share
};

struct PeerSet {
    std::deque<Entry> queue;
    B::Handle         inflight;   // the stream on its way; one at a time
};
PeerSet g_sets[coop::players::kMaxPeers];

struct Held {
    Copy copy;
    Why  why = Why::NoObject;
};
std::vector<Held> g_held;       // oldest first
bool              g_birth = false;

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

void Enqueue(int slot, BoardKey b, int src) {
    if (slot < 1 || slot >= coop::players::kMaxPeers || !IsHost()) return;
    const Adapter* const a = Find(b.kind);
    ObjectFacts f;
    if (!a || !a->facts(b.key, f)) return;  // an object this host has none of is nobody's to be sent
    PeerSet& ps = g_sets[slot];
    for (Entry& e : ps.queue) {
        if (!(e.board == b)) continue;
        e.src = src;  // a newer revision replaces the queued one: the entry names the object, the bytes come at send time
        return;
    }
    if (ps.queue.size() >= kSetMax) ps.queue.pop_front();
    ps.queue.push_back(Entry{b, src});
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
        if (ps.queue.empty() || ps.inflight.Valid() || !s->IsSlotWorldReady(slot)) continue;
        for (auto it = ps.queue.begin(); it != ps.queue.end();) {
            state::Picture pic;
            const state::Got got = state::Capture(it->board, nowMs, pic);
            if (got == state::Got::NoObject) {
                it = ps.queue.erase(it);
                continue;
            }
            if (got == state::Got::Soon || !budget::Allows(nowMs, it->board, it->src, pic.bytes->size())) {
                ++it;
                continue;
            }
            const B::Handle h = send::SendTo(slot, it->board, pic.rev, pic.bytes,
                                             [slot](B::Handle handle, const B::SendStatus& st) { OnEnd(slot, handle, st); });
            if (!h.Valid()) break;  // no sender is up: the next tick asks again
            budget::Spend(nowMs, it->board, it->src, pic.bytes->size());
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
    if (g_held.size() >= kHeldMax) {
        state::Settle(g_held.front().copy.board);
        Refused(-1, "a copy dropped from the held ones: more than the cap waited");
        g_held.erase(g_held.begin());
    }
    g_held.push_back(Held{c, why});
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

void TickHeld() {
    if (!g_birth) return;
    g_birth = false;
    for (size_t i = 0; i < g_held.size();) {
        Held& h = g_held[i];
        if (h.why != Why::NoObject) {
            ++i;
            continue;
        }
        const sink::Applied r = sink::ApplyCopy(h.copy);
        if (r == sink::Applied::WaitNoObject) {
            ++i;
        } else if (r == sink::Applied::WaitCanvas) {
            h.why = Why::CanvasOpen;
            ++i;
        } else {
            g_held.erase(g_held.begin() + static_cast<std::ptrdiff_t>(i));
        }
    }
}

void CanvasClosed(BoardKey b) {
    for (size_t i = 0; i < g_held.size();) {
        Held& h = g_held[i];
        if (!(h.copy.board == b) || h.why != Why::CanvasOpen) {
            ++i;
            continue;
        }
        const sink::Applied r = sink::ApplyCopy(h.copy);
        if (r == sink::Applied::WaitCanvas) {
            ++i;
        } else if (r == sink::Applied::WaitNoObject) {
            h.why = Why::NoObject;
            ++i;
        } else {
            g_held.erase(g_held.begin() + static_cast<std::ptrdiff_t>(i));
        }
    }
}

void ClearHeld() {
    g_held.clear();
    g_birth = false;
}

}  // namespace detail::join

void OnPeerWorldReady(int slot) {
    if (!detail::IsHost() || slot < 1 || slot >= coop::players::kMaxPeers) return;
    std::vector<detail::state::Owed> owed;
    detail::state::OwedTo(slot, owed);
    for (const detail::state::Owed& o : owed) {
        const Adapter* const a = Find(o.board.kind);
        wchar_t claimKey[48];
        if (!a || !a->claimKeyOf(o.board.key, claimKey, sizeof(claimKey) / sizeof(claimKey[0]))) continue;
        // The revision first, so the joiner's pen-down waits for the copy; then the copy.
        coop::device_occupancy::AnnounceRev(slot, claimKey, o.rev);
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
    detail::join::ClearSlot(slot);
    detail::state::ForgetSnapshot(slot);
}

void QueueBoardTo(int slot, Kind kind, Key key) { detail::join::Enqueue(slot, detail::BoardKey{kind, key}, -1); }

void OnCanvasClosed(Kind kind, Key key) { detail::join::CanvasClosed(detail::BoardKey{kind, key}); }

void OnObjectKnown(Kind kind, Key key) { detail::join::NoteKnown(detail::BoardKey{kind, key}); }

}  // namespace coop::object_content
