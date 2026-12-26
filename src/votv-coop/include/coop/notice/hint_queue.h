// coop/notice/hint_queue.h -- the pacing of our rows in the game's hint feed, as pure arithmetic over a clock the caller
// passes in (no engine, no config, no thread). lib_C::addHint has no row cap and no dedupe: each call stacks a widget for ten
// seconds (lib.cpp:1616-1640), so what we add to that feed is ours to pace. Join lines arriving inside a window become one row,
// and Leave lines another; every other line is its own row at once. Only a
// Refusal is deduped: the same refusal is not said again for refusalDedupeMs, and no other line is ever eaten. At most `cap` rows
// stand at once and the rest wait; a waiting row older than its bound is handed to the late callback instead of the feed, and
// counted. The glue that owns the engine side is coop/notice/hint_feed.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <vector>

namespace coop::hint_feed {

// What a line is about, which sets its default hint type, its chat tier and how it is paced. Join and Leave coalesce, each under
// its own kind; a Refusal answers what the player just did and is deduped; a Confirm is the player's own action confirmed (a
// sale, the units left) and is shown at once, as many times as it happens.
enum class Kind : uint8_t {
    Join, Leave,   // somebody came into the game, or left it
    Connecting,    // at the host: somebody is connecting
    Skin,          // somebody changed their skin
    SharedWork,    // an email deleted, a signal caught
    HostRest,      // the host is asleep, or saved the game
    RuleChange,    // the host changed a rule of the game
    PlayerCheat,   // a guest's cheats, as the host and, by his rule, the other players are told them
    Refusal,       // why something the player did was refused
    HostNotice,    // what the host has to know about his own game
    Confirm,       // the player's own action confirmed
    Notice,        // what else a player needs to know
    kCount
};

// The colour of a line of each kind in the chat, 0xRRGGBB, so what a line is about is read before its words: orange refuses,
// green confirms, light blue is what this player has to know, yellow is who comes and goes, purple is a cheat, and grey is the
// rest of what others do. Soft shades, lighter than the game's dark ground; a player's own words have no colour here.
inline constexpr uint32_t kChatOrange = 0xEDA263, kChatGreen = 0x93D18C, kChatBlue = 0x8FBFE8, kChatYellow = 0xE6D27A,
                          kChatPurple = 0xC09AE6, kChatGrey = 0xA8ADB5;

struct KindColour {
    Kind     kind;
    uint32_t rgb;
};
inline constexpr std::array kKindColours{
    KindColour{Kind::Join, kChatYellow},        KindColour{Kind::Leave, kChatYellow},
    KindColour{Kind::Connecting, kChatYellow},  KindColour{Kind::Skin, kChatGrey},
    KindColour{Kind::SharedWork, kChatGrey},    KindColour{Kind::HostRest, kChatGrey},
    KindColour{Kind::RuleChange, kChatBlue},    KindColour{Kind::PlayerCheat, kChatPurple},
    KindColour{Kind::Refusal, kChatOrange},     KindColour{Kind::HostNotice, kChatBlue},
    KindColour{Kind::Confirm, kChatGreen},      KindColour{Kind::Notice, kChatBlue},
};

constexpr bool EveryKindHasAColour() {
    if (kKindColours.size() != static_cast<size_t>(Kind::kCount)) return false;
    for (size_t i = 0; i < kKindColours.size(); ++i)
        if (static_cast<size_t>(kKindColours[i].kind) != i || kKindColours[i].rgb == 0) return false;
    return true;
}
static_assert(EveryKindHasAColour(), "one colour per Kind, in its order");

constexpr uint32_t ChatColourOf(Kind kind) {
    return kind < Kind::kCount ? kKindColours[static_cast<size_t>(kind)].rgb : 0;
}

// The chat feed's tier for a line that goes there: a Transient line is this peer's own notice and never enters the history.
enum class Keep : uint8_t { Transient, History };

// How a line is told beyond its text. Every field is optional.
struct Style {
    int8_t   level = -1;        // the hint's type: 0 info, 1 warning, 2 error; -1 = by kind (a Refusal warns, the rest inform)
    std::string actor;          // a Join or Leave line's nick, so a window of them reads as one sentence
    uint64_t delayMs = 0;       // the line is told this much later (the own-join line waits behind the join's cover)
    std::optional<Keep> keep;   // the chat feed's tier when the line goes there; by kind when unset
    bool     chatIfHidden = false;  // a line this peer has to read: it goes to the chat where its setting hides the kind
    // A peer-action line in the chat feed: the nick's span and its own colour inside the line's. Unused for a hint row.
    bool     peerAction = false;
    uint8_t  nickBegin = 0;
    uint8_t  nickLen = 0;
    uint32_t nickArgb = 0;
};

// One row ready for the feed. `level` is the game's hint type: 0 info, 1 warning, 2 error. `style` is kept so a row that cannot
// be raised goes to the chat as the line it was.
struct Row {
    std::string text;
    Kind        kind = Kind::Notice;
    uint8_t     level = 0;
    Style       style;
};

struct QueueConfig {
    uint64_t windowMs = 1000;    // Join lines this close to the first one become one row, and Leave lines another; 0 = every line its own row
    uint64_t lifeMs = 10000;     // a row's life in the feed
    uint64_t refusalDedupeMs = 5000;   // a Refusal text is not said again this long after its row was raised
    uint64_t maxWaitMs = 10000;  // a waiting row older than this goes to the late callback
    int      cap = 3;            // rows standing at once
};

struct QueueTally {
    uint64_t emitted = 0;      // rows handed to the emit callback and taken
    uint64_t merged = 0;       // lines folded into another row of the same window
    uint64_t deduped = 0;      // refusals not said because the same refusal stood or waited
    uint64_t late = 0;         // waiting rows past their bound, handed to the late callback
    uint64_t refused = 0;      // rows the emit callback could not show
};

// Returns true when the row was shown. A row it did not show is gone from the queue, so the callback hands it elsewhere.
using EmitFn = bool (*)(void* ctx, const Row& row);
// A row that waited past its bound for a place: the queue forgets it, so the callback tells it elsewhere.
using LateFn = void (*)(void* ctx, const Row& row);

class Queue {
public:
    explicit Queue(const QueueConfig& cfg = {}) : cfg_(cfg) {}

    // A line at `nowMs`, arriving `style.delayMs` later. `style.actor` is the nick for a Join or Leave line, so a window of them
    // reads as one sentence; empty for any other line.
    void Add(std::string text, Kind kind, uint8_t level, const Style& style, uint64_t nowMs);

    // Promotes the delayed lines that are due (a delayed line other than a Join or Leave is a row on its due tick), closes the
    // windows that are over, retires the rows whose life is up, emits while fewer than `cap` stand, and hands the waiting rows past
    // their bound to `late`. Emitted rows stand from `nowMs`; a late row never goes to `emit`.
    void Tick(uint64_t nowMs, EmitFn emit, LateFn late, void* ctx);

    int  Standing() const { return static_cast<int>(standing_.size()); }
    int  Waiting() const { return static_cast<int>(waiting_.size()); }
    const QueueTally& Tally() const { return tally_; }
    // Forgets every line and row, held, delayed, waiting or standing: the session they belonged to is over.
    void Clear();

private:
    struct Line {
        std::string text;
        Kind        kind;
        uint8_t     level;
        Style       style;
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
        Kind        kind;
        uint64_t    atMs;
    };

    void Admit(Line line, uint64_t nowMs);
    void Enqueue(Row row, uint64_t nowMs);
    void Close(Window& w, uint64_t nowMs);

    QueueConfig            cfg_;
    Window                 windows_[static_cast<size_t>(Kind::kCount)];   // used by Join and Leave only
    std::vector<Line>      delayed_;
    std::deque<WaitRow>     waiting_;
    std::vector<StandRow>  standing_;
    QueueTally             tally_;
};

// The arithmetic's own checks (windows, composition, the refusal dedupe, the cap, the bound) against a clock they drive. Un-gated;
// once per process, the first answer kept. Logs one line.
bool RunSelftest();

}  // namespace coop::hint_feed
