// coop/notice/hint_queue.h -- the pacing of our rows in the game's hint feed, as pure arithmetic over a clock the caller
// passes in (no engine, no config, no thread). lib_C::addHint has no row cap and no dedupe: each call stacks a widget for ten
// seconds (lib.cpp:1616-1640), so what we add to that feed is ours to pace. Join, Leave and Presence lines of one Kind arriving
// inside a window become one row; a Refusal or HostNotice line is never held back, and the same text is not said again for
// refusalDedupeMs; any other row whose text still stands is not said again. At most `cap` rows stand at once and the rest wait, a
// waiting row older than its bound being dropped and counted. The glue that owns the engine side is coop/notice/hint_feed.

#pragma once

#include <cstdint>
#include <deque>
#include <string>
#include <vector>

namespace coop::hint_feed {

// What a line is, which sets its default hint type and the key lines coalesce under.
enum class Kind : uint8_t { Join, Leave, Presence, Refusal, HostNotice, kCount };

// One row ready for the feed. `level` is the game's hint type: 0 info, 1 warning, 2 error.
struct Row {
    std::string text;
    Kind        kind = Kind::Presence;
    uint8_t     level = 0;
};

struct QueueConfig {
    uint64_t windowMs = 1000;    // Join, Leave and Presence lines this close to the first one become one row; 0 = every line its own row
    uint64_t lifeMs = 10000;     // a row's life in the feed, which is also how long its text is not repeated
    uint64_t refusalDedupeMs = 5000;   // a Refusal or HostNotice text is not said again this long after its row was raised
    uint64_t maxWaitMs = 10000;  // a waiting row older than this is dropped
    int      cap = 3;            // rows standing at once
};

struct QueueTally {
    uint64_t emitted = 0;      // rows handed to the emit callback and taken
    uint64_t merged = 0;       // lines folded into another row of the same window
    uint64_t deduped = 0;      // rows not said because the same text stood or waited
    uint64_t dropped = 0;      // waiting rows past their bound
    uint64_t refused = 0;      // rows the emit callback could not show
};

// Returns true when the row was shown.
using EmitFn = bool (*)(void* ctx, const Row& row);

class Queue {
public:
    explicit Queue(const QueueConfig& cfg = {}) : cfg_(cfg) {}

    // A line at `nowMs`, arriving `delayMs` later. `actor` is the nick for a Join or Leave line, so a window of them reads
    // as one sentence; empty for any other line.
    void Add(std::string text, Kind kind, uint8_t level, std::string actor, uint64_t nowMs, uint64_t delayMs = 0);

    // Promotes the delayed lines that are due, closes the windows that are over, retires the rows whose life is up, drops the
    // waiting rows past their bound and emits while fewer than `cap` stand. Emitted rows stand from `nowMs`.
    void Tick(uint64_t nowMs, EmitFn emit, void* ctx);

    int  Standing() const { return static_cast<int>(standing_.size()); }
    int  Waiting() const { return static_cast<int>(waiting_.size()); }
    const QueueTally& Tally() const { return tally_; }
    void Clear();

private:
    struct Line {
        std::string text;
        Kind        kind;
        uint8_t     level;
        std::string actor;
        uint64_t    dueMs;
    };
    struct Window {
        bool              open = false;
        uint64_t          openedMs = 0;
        std::vector<Line> lines;
    };
    struct WaitRow {
        Row      row;
        uint64_t queuedMs;
    };
    struct StandRow {
        std::string text;
        uint64_t    atMs;
    };

    // How long a row's text, once raised, is not said again: a Refusal or HostNotice by refusalDedupeMs, any other by its life.
    uint64_t DedupeMs(Kind kind) const;

    void Admit(Line line, uint64_t nowMs);
    void Enqueue(Row row, uint64_t nowMs);
    void Close(Window& w, uint64_t nowMs);

    QueueConfig            cfg_;
    Window                 windows_[static_cast<size_t>(Kind::kCount)];
    std::vector<Line>      delayed_;
    std::deque<WaitRow>     waiting_;
    std::vector<StandRow>  standing_;
    QueueTally             tally_;
};

// The arithmetic's own checks (windows, composition, dedupe, the cap, the bound) against a clock they drive. Un-gated; once per
// process, the first answer kept. Logs one line.
bool RunSelftest();

}  // namespace coop::hint_feed
