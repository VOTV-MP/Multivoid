// coop/props/container_birth.h -- a container that changes hands through the world. A throw respawns
// the container and the game's loadData rebinds it to its slot in the thrower's own GObjStack, firing
// neither addObject nor takeObj, and the drop intent carries no contents: the thrower's slice is the
// only copy of them, so it has to travel, and the host must not publish over it meanwhile. This
// module holds that transfer on both sides, and the host's bound on a client's arrivals;
// coop/props/container_contents_sync ships, refuses what is not a birth, and
// applies the births, and docs/devices.md carries the model.
//
// CLIENT: a container this peer threw is held until the host's echo binds it to an element; its
// slice is then owed to the host as a birth.
// HOST: the copy built from a client's intent is a transfer in progress until that author's slice
// lands: not published, not seeded to a joiner, and every slice of that author for it is the newest
// version. It ends when the slice lands, when the author leaves, or at its deadline.
// BOTH: a first publication owed for a container whose slot may not be readable yet is retried until
// its deadline instead of being taken as nothing to send. Game thread; held actors are CachedObjRefs.

#pragma once

#include "coop/net/connect_history.h"

#include <cstdint>
#include <set>

namespace coop::net { class Session; }

namespace coop::props::container_birth {

// How long a transfer waits for its other half: the client for the host's echo, the host for the
// author's slice, either side for a slot to become readable. Long against an echo (a round trip and
// a 250 ms sweep), short against a session.
inline constexpr uint64_t kTtlMs = 30000;
// Transfers in flight per author. Throws are human-rate, so the cap only bounds a peer that floods,
// and that peer's oldest goes, never another author's.
inline constexpr size_t kMaxPerAuthor = 64;

// CLIENT, prop_drop_intent, at the drop intent for a container this peer threw.
void NoteAuthoredBirth(void* actor);
// HOST, prop_drop_intent, at the spawn from a client's intent: the copy is empty and awaited; a class with loot of
// its own is kept from stocking it.
void ExpectBirthSlice(void* actor, uint8_t authorSlot);
// HOST, host_spawn_watcher, when its drain takes the host's own birth: a container with contents
// publishes them, since the mirrors are born empty. One awaited from a client says nothing.
void NoteHostBirth(void* actor);
// HOST: the transfers this slot authored end with it.
void OnPeerGone(uint8_t slot);

// HOST: transfers ended this process because their author left, and because their slice never came
// (the selftest's quiet runs not counted). For the throw drill. Game thread.
uint32_t EndedGone();
uint32_t EndedExpired();
// Dev: whether the wait for `actor`'s contents is still kept, past its deadline too, until the sweep ends and counts it.
bool WaitKept(void* actor);

// HOST: a birth with contents, or one not readable yet, that no sweep has published.
bool HostBirthOwed(uint32_t eid);
// HOST: whether `actor` is an awaited transfer, from this author or (authorSlot 0) from any.
bool Awaited(void* actor, uint8_t authorSlot);
// HOST: the author's slice landed; the transfer ends.
void Complete(void* actor);

// Per contents sweep. CLIENT: every thrown container the echo has bound goes into `dirty`, owed as a
// birth. HOST: a transfer past its deadline ends, said; a host birth with contents goes into `dirty`.
void Sweep(uint64_t nowMs, std::set<uint32_t>& dirty);

// CLIENT: true when this eid's next fan-out is its birth slice.
bool IsBirthSlice(uint32_t eid);

// What an unreadable container means for its eid now: nothing owed (nothing to send), still owed
// (retry), or owed past its deadline (given up: the row is gone, and the caller says so).
enum class Owed : uint8_t { None, Pending, GivenUp };
Owed FirstOwed(uint32_t eid, uint64_t nowMs);
// The first publication of `eid` went to every peer.
void FirstSent(uint32_t eid);
// `eid` no longer resolves: whatever was owed for it goes.
void Forget(uint32_t eid);

// ---- The host's bound on a client's arrivals ------------------------------------------------------------------
// Where a slice is coming from. A slice the host parked and is now replaying was already admitted once: it costs the
// host no second arrival, and what bounds the cost of holding it is the park's own per-author cap, not this window.
enum class Source : uint8_t { Arrival = 0, Replay };

// The answer of the arrival bound: Ok, or TooFast, when this author has spent its window's worth of the host's work.
enum class Arrival : uint8_t { Ok, TooFast };

// How many slices one author may have arrived inside a window, and how long the refusal lasts. An author's own sweep
// ships at most one slice per container per 250 ms, so sixteen in a second is four times the rate this build can
// produce and still bounds a sender that ignores its own sweep.
inline constexpr int      kRateMax      = 16;
inline constexpr uint64_t kRateWindowMs = 1000;

// The bound's state: one instance of the tree's per-source limit (connect_history), the class the accept edge and the
// lobby password use. `key` is the author the next ArrivalAllows counts; `verdict` is that call's answer, for the log.
struct ArrivalState {
    coop::net::connect_history::History writes{
        coop::net::connect_history::Policy{kRateMax, kRateWindowMs, kRateWindowMs}, "container writes"};
    coop::net::connect_history::Key     key;
    coop::net::connect_history::Verdict verdict;
};

// The PURE half, which a selftest drives with no engine and no session: counts one arrival of `st.key` at `nowMs`,
// false when the author is past the bound.
bool ArrivalAllows(ArrivalState& st, uint64_t nowMs);

// Host. An arrival spends one of its author's window, a replay nothing; an author with no proved identity is not
// counted, and says so once. `held` says what the caller does with a TooFast slice, for the log: refuses it, or holds
// it in the pen. Game thread.
Arrival SpendArrival(uint32_t eid, uint8_t authorSlot, uint64_t nowMs, coop::net::Session& session, Source src,
                     bool held = false);

void Reset();

// The transfer's arithmetic, un-gated at session start before any transfer exists: the per-author cap
// that evicts that author's own oldest and nobody else's, a departing author's transfers, a gone
// container's at the sweep, and a first publication pending, then given up once. No engine object is
// touched. The arrival bound's arm: the count that refuses, the author the refusal does not reach, and the window
// that slides. Leaves the tables empty.
bool RunSelftest();

}  // namespace coop::props::container_birth
