// coop/cheats/cheat_told.h -- a guest's cheats, told as one line a run (a held button is one line, not a row per request).
// Per player one run is open. Requests of the same kind and name (points: the same sign) add up; the run is told 1 s after
// its last one, or at once when the player does something else or leaves. The add that would take a run past its bounds
// (kRunMs of age, kCheatToldMax of size) tells it and opens the next, so a late tick cannot carry a run past that size.
// The host is told in its own feed and, while chat.player_cheats is on, sends the facts to every other client
// (CheatNotice), which words them itself. `Runs` is the arithmetic, over a clock the caller passes in (no engine, no
// session, no thread); the functions below it own the nick, the words, the feed and the wire, and run on the game thread.

#pragma once

#include "coop/cheats/cheat_limits.h"
#include "coop/cheats/cheat_run.h"
#include "coop/net/protocol.h"
#include "coop/player/slot_count.h"

#include <cstdint>
#include <functional>
#include <string>

namespace coop::net { class Session; }

namespace coop::cheats::cheat_told {

inline constexpr uint64_t kQuietMs = 1000;                                  // a run is told this long after its last request
inline constexpr uint64_t kRunMs = uint64_t{kCheatToldRunSeconds} * 1000;   // and takes no request at this age

// The facts of one line: one request that ran, or the sum of a run of them.
struct Told {
    uint8_t slot = 0;          // the player who cheated
    coop::net::CheatOp op = coop::net::CheatOp::SpawnItem;
    std::string name;          // SpawnItem: the prop, as the host's list spells it; Event: the event; Points: empty
    int count = 0;             // SpawnItem: how many were spawned; Event: how many times it ran; else 0
    int points = 0;            // Points: what was moved, signed; else 0
};
using ToldFn = void (*)(void* ctx, const Told& run);

class Runs {
public:
    // One request at `nowMs`. Hands `told` the slot's open run first when this request does not belong to it.
    void Add(const Told& one, uint64_t nowMs, ToldFn told, void* ctx);
    // Tells every run whose last request is kQuietMs old.
    void Tick(uint64_t nowMs, ToldFn told, void* ctx);
    // Tells the slot's open run at once.
    void Close(int slot, ToldFn told, void* ctx);
    // Forgets every open run, untold.
    void Clear();
    int Open() const { return open_; }

private:
    struct Run {
        bool     open = false;
        Told     facts;
        int      units = 0;   // what kCheatToldMax bounds: props for a spawn, requests for points and events
        uint64_t openedMs = 0;
        uint64_t lastMs = 0;
    };
    Run runs_[coop::players::kMaxPeers];
    int open_ = 0;
};

// Keeps the session the host sends by, and subscribes to the roster's leaves, so a leaver's run is told under his name.
// A repeat is a no-op.
void Install(coop::net::Session* session);

// HOST: the request `r` of the player in `slot` ran with `o` (an Ok one).
void Ran(uint8_t slot, const Request& r, const Outcome& o);

// From the periodic game-thread tick: tells the runs that went quiet. A no-op with none open.
void Tick();

// The session ended: the open runs are dropped untold.
void DropOpenRuns();

// Whether a CheatNotice could have come from an honest host, to the client in `ownSlot`: a known op, another player's
// slot, the counts a run can hold and a name where its op has one. Any thread.
bool CheatNoticeValid(const coop::net::CheatNoticePayload& p, uint8_t ownSlot);

// CLIENT: the host's line about another player's cheats. Dropped with a log line when it is not valid or nobody holds
// its slot here.
void OnNotice(const coop::net::CheatNoticePayload& p);

// HOST: one notice sent, for a drill: the player it was about and the slots it was sent to, one bit each. `seq` rises by
// one a notice; the last kSentKept are kept.
struct SentNotice {
    uint64_t seq = 0;
    uint8_t  slot = 0;
    uint16_t receivers = 0;
};
inline constexpr uint64_t kSentKept = 16;
static_assert(coop::players::kMaxPeers <= 16, "a receiver's bit per slot");
void ForEachSent(const std::function<void(const SentNotice&)>& fn);   // oldest first

// The run arithmetic's checks against a clock they drive, and CheatNoticeValid's. Once per process, the first answer
// kept. Logs one line.
bool RunSelftest();

}  // namespace coop::cheats::cheat_told
