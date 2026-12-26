// coop/dev/message_places_drill_detail.h -- what the host's half (message_places_drill.cpp) and the clients' halves
// (message_places_drill_peers.cpp) of the message places drill share: the words, the steps, the tallies and the end.
// Private to the two files.

#pragma once

#include "coop/config/config.h"
#include "coop/notice/hint_feed.h"
#include "coop/session/rig_verdict.h"

#include <cstdint>
#include <string>

namespace coop::dev::message_places_drill::detail {

inline constexpr int kSlotA = 1, kSlotB = 2;

// The words. A names its step and B its life, so an old word never answers a later step.
inline constexpr const char* kA1 = "mp a1 ok";
inline constexpr const char* kA2 = "mp a2 ok";
inline constexpr const char* kA3 = "mp a3 ok";
inline constexpr const char* kA4 = "mp a4 ok";
inline constexpr const char* kA5 = "mp a5 ok";
inline constexpr const char* kA6 = "mp a6 ok";
inline constexpr const char* kB1 = "mp b1 ok";
inline constexpr const char* kB3 = "mp b3 ok";
inline constexpr const char* kGoRest = "mp go rest";
inline constexpr const char* kGoCheat1 = "mp go cheat1";
inline constexpr const char* kGoCheat2 = "mp go cheat2";

enum class Step : uint8_t {
    Start,
    // HOST
    HostSilenced, HostJoinA, HostWaitBoth, HostWaitA2, HostRejoin, HostWaitA4, HostCheat1, HostWaitA5, HostCheat2,
    HostWaitA6,
    // A
    AJoin, APopup, ARejoin, ARest, AHidden, ARuleOn, ARuleOff,
    // B, both lives
    BJoin, BCheat1, BCheat2,
    Done,
};
Step Current();
// The step now waited on: its name is logged and its bound is not running.
void Go(Step s);
// The step's bound, running from the first call since the step began: past it the run is INVALID.
void Bound();
// Stops the bound, so the next Bound() starts it anew: a wait that was the rig's to watch is over.
void Unbound();
// Puts back the rows this peer set, says the verdict and stops this peer.
void End(coop::rig_verdict::Outcome o, const char* fmt, ...);
// This peer's half is over with nothing to say: its rows go back and it stops.
void HalfDone();

// The rows this peer set, to put back at the end.
struct Held {
    bool joins = false, cheats = false, rest = false, popups = false;
};
extern Held g_held;

// A set row: `held` says it goes back at the end. False, with the run ended, when the set was refused.
inline bool Pinned(coop::config::SetResult r, bool& held) {
    if (r == coop::config::SetResult::Refused) {
        End(coop::rig_verdict::Outcome::Invalid, "a row the drill sets was refused");
        return false;
    }
    held = true;
    return true;
}

coop::hint_feed::KindTally Tally(coop::hint_feed::Kind k);
uint64_t Said(const coop::hint_feed::KindTally& t);
std::string Counts(const coop::hint_feed::KindTally& t);

// One poll of a client's half: A is slot 1, B slot 2.
void ATick();
void BTick();

}  // namespace coop::dev::message_places_drill::detail
