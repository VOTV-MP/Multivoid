// coop/shots/shot_counters.h -- what this process's shots lane has counted since the session began, for the drills and the
// lane's own end-of-session lines. The host's half counts the reports it judged and refused, each refusal under its reason;
// the client's half counts what its outbox sent and dropped and the fire bodies that lost their post. Reasons are the lane's
// own static strings, matched by their text. Game thread.

#pragma once

#include <cstddef>
#include <cstdint>

namespace coop::shots {

// A row's wire id indexes judgedBy; the ids of the table stay below this.
inline constexpr size_t kRowIdSpace = 16;

// The distinct refusal reasons kept; a reason past them is counted under "other".
inline constexpr size_t kReasonCap = 40;

struct ReasonCount {
    const char* why = nullptr;  // a static string
    uint64_t    n   = 0;
};

struct LaneCounters {
    // HOST: reports the judge passed (in all, and by the row each named), ShotReport and ShotHit messages refused at the
    // receive boundary or by the judge (each counted once, under its reason), the times a head waited for a hand state the
    // hand lane still owed (a head that waits again counts again), and ring entries pushed out by the cap.
    uint64_t    judged = 0;
    uint64_t    judgedBy[kRowIdSpace] = {};
    uint64_t    refused = 0;
    ReasonCount reasons[kReasonCap] = {};
    size_t      nReasons = 0;
    uint64_t    waited = 0;
    uint64_t    ringEvicted = 0;
    // CLIENT: reports and hit messages sent, messages dropped unsent (a report the hand never announced, a full queue, a
    // send the session refused), and fire bodies that began and never ended.
    uint64_t    reportsSent = 0;
    uint64_t    hitMsgsSent = 0;
    uint64_t    dropped = 0;
    uint64_t    orphaned = 0;
};

LaneCounters GetCounters();

// How many messages were refused for `why`, compared by text; 0 for a reason never seen.
uint64_t RefusedFor(const LaneCounters& c, const char* why);

namespace detail {

// The writable counters, for the lane's own files.
LaneCounters& MutCounters();

// One message refused for `why`.
void NoteRefusal(const char* why);

// Forget everything, at the session's end.
void ResetCounters();

}  // namespace detail

}  // namespace coop::shots
