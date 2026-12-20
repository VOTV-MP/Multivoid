// coop/notice/hint_feed.h -- our system lines in the game's own hint feed (lib_C::addHint), the feed the game uses for its own
// notices. Player chat stays in our chat feed (everything that enters through chat_feed::PushWireChat, and the replies to what the
// player typed); what other players do and what happens in the world, and the refusals of the player's own game actions, come
// through here. One module owns the hint feed: a caller says a line and its Kind, and the pacing (coop/notice/hint_queue.h) and the
// route -- the game's hint, or our chat feed when the player's switch ui.events_as_popups is off or the game's own popups setting
// is, since the game would drop the row silently -- are decided here, so the line always reaches the player somewhere. A hint row
// is plain text: no nick colour, one style; the sound and icon come from the level.
//
// This module includes nothing of coop/: the three things it needs from the rest of the mod are registered once at boot with
// Wire (harness/hint_feed_wiring.cpp): the chat feed's sink, the hint's world context, and the player's switches. Until then
// every Say is logged and answers false.
//
// A hint raised inside a requester_feedback::Scope is the exception, and does not come through here: the scope sends that call to
// the asker, and a paced row would leave the scope before it is made.

#pragma once

#include "coop/notice/hint_queue.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace coop::hint_feed {

// The chat feed's tier for a line that goes there: a Transient line is this peer's own notice and never enters the history.
enum class Keep : uint8_t { Transient, History };

// How a line is told beyond its text. Every field is optional.
struct Style {
    int8_t   level = -1;        // the hint's type: 0 info, 1 warning, 2 error; -1 = by kind (a Refusal warns, the rest inform)
    std::string actor;          // a Join or Leave line's nick, so a window of them reads as one sentence
    uint64_t delayMs = 0;       // the line is told this much later (the own-join line waits behind the loading screen)
    std::optional<Keep> keep;   // the chat feed's tier when the line goes there; by kind when unset
    // A peer-action line in the chat feed: the nick's span and colour, drawn in the action colour. Unused for a hint row.
    bool     peerAction = false;
    uint8_t  nickBegin = 0;
    uint8_t  nickLen = 0;
    uint32_t nickArgb = 0;
};

// The player's switches, read at each Say. `popups` is ui.events_as_popups (with the drill's red that ignores it folded in);
// `ignoreGamePopups` and `noCoalesce` are the other two reds of coop/dev/hint_feed_drill.
struct Policy {
    bool popups = true;
    bool ignoreGamePopups = false;
    bool noCoalesce = false;
};

// What the rest of the mod gives this module. All three are required, and called on the game thread only.
struct Wiring {
    // The line, as the chat feed shows it when no hint row will (kind and style say the tier and any peer-action span).
    void (*chat)(const std::string& utf8, Kind kind, const Style& style) = nullptr;
    // The hint's world context is there: the local player in a world, the Start game screen in the main menu.
    bool (*canRaise)() = nullptr;
    // Raises one row of the game's hint feed (lib_C::addHint) of that type; false when it did not run.
    bool (*raise)(const std::string& utf8, uint8_t level) = nullptr;
    Policy (*policy)() = nullptr;
};
void Wire(const Wiring& wiring);

// Says `utf8` as a row of the game's hint feed, or as a line of our chat feed when the player's settings route it there. False
// when the line is empty or there is nowhere to show it (no wiring, or no local player and no menu: logged). True means the line
// was told or queued to be, not that its row is up yet. The line is also written once to the log. Game thread; a call from
// another thread is posted to it and answers true.
bool Say(const std::string& utf8, Kind kind, const Style& style = {});

// From the periodic game-thread tick: closes the windows that are over and raises the rows that have a place. A cheap no-op when
// nothing is held.
void Tick();

// What the feed has done, for a drill. Game thread.
struct Totals {
    uint64_t said = 0;       // lines given to Say
    uint64_t toChat = 0;     // lines that went to the chat feed, by the switch or the game's setting
    uint64_t queued = 0;     // lines given to the pacing, to be raised as rows
    uint64_t emitted = 0;    // rows raised
    uint64_t merged = 0;     // lines folded into another row
    uint64_t deduped = 0;
    uint64_t dropped = 0;
    uint64_t refused = 0;    // rows with no hint context when their turn came
    int      standing = 0;   // rows in the feed now
    int      waiting = 0;    // rows with no place yet
};
Totals Read();

// A row raised, newest last; `seq` rises by one a row. The last kRingRows are kept.
inline constexpr size_t kRingRows = 256;
struct EmittedRow {
    uint64_t         seq;
    Kind             kind;
    uint8_t          level;
    std::string_view text;
};
void ForEachEmitted(const std::function<void(const EmittedRow&)>& fn);

// How many raised rows (in the ring, newer than `afterSeq`) hold `needle`, and the newest row's seq (0 when none). For drills that read a moved line
// where they read chat before. Game thread.
int  CountEmitted(std::string_view needle, uint64_t afterSeq = 0);
uint64_t NewestSeq();

}  // namespace coop::hint_feed
