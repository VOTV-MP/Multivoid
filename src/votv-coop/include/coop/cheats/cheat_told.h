// coop/cheats/cheat_told.h -- a guest's cheats, told as one line a run (a held button is one line, not a row per request).
// Per player one run is open. Requests of the same kind and name (points: the same sign) add up; the run is told 1 s after
// its last one, or at once when the player does something else or leaves. The add that would take a run past its bounds
// (kRunMs of age, kCheatToldMax of size) tells it and opens the next, so a late tick cannot carry a run past that size.
// `Runs` is the arithmetic, over a clock the caller passes in (no engine, no session, no thread); the functions below it
// own the nick, the words and the feed, and run on the game thread.

#pragma once

#include "coop/cheats/cheat_limits.h"
#include "coop/cheats/cheat_run.h"
#include "coop/net/protocol.h"
#include "coop/player/slot_count.h"

#include <cstdint>
#include <string>

namespace coop::cheats::cheat_told {

inline constexpr uint64_t kQuietMs = 1000;                                  // a run is told this long after its last request
inline constexpr uint64_t kRunMs = uint64_t{kCheatToldRunSeconds} * 1000;   // and takes no request at this age

// The facts of one line: one request that ran, or the sum of a run of them.
struct Told {
    uint8_t slot = 0;          // the player who cheated
    coop::net::CheatOp op = coop::net::CheatOp::SpawnItem;
    std::string name;          // SpawnItem: the prop; Event: the event; Points: empty
    int count = 0;             // SpawnItem: how many were spawned; else 0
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

// Subscribes to the roster's leaves, so a leaver's run is told under his name. Once per process is enough; a repeat is a
// no-op.
void Install();

// HOST: the request `r` of the player in `slot` ran with `o` (an Ok one).
void Ran(uint8_t slot, const Request& r, const Outcome& o);

// From the periodic game-thread tick: tells the runs that went quiet. A no-op with none open.
void Tick();

// The open runs are dropped untold.
void DropOpenRuns();

// The run arithmetic's own checks against a clock they drive. Once per process, the first answer kept. Logs one line.
bool RunSelftest();

}  // namespace coop::cheats::cheat_told
