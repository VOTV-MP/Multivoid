// coop/dev/away_drill_detail.h -- the away drill's parts, shared by its driver (away_drill.cpp), its two sides
// (away_drill_host.cpp, away_drill_guest.cpp) and its reading of a plate (away_drill_read.cpp). Game thread.

#pragma once

#include "coop/session/rig_verdict.h"

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::dev::away_drill::detail {

constexpr int kGuestSlot = 1;               // the guest the host reads
constexpr uint32_t kFreshPoses = 10;        // poses of a player taken after their word, before their plate is read
constexpr uint64_t kStepBoundMs = 120000;   // a wait with no bound of its own
constexpr uint64_t kJoinBoundMs = 600000;   // from a peer's start to the other one's first word

// What one peer says to the other, a drill marker each: the word in the token's top byte, a value below it.
enum class Word : uint8_t {
    // guest -> host
    Ready = 1,   // the guest's drill is on
    Away,        // the guest is away, read on its plate as the mark
    Back,        // the guest is back
    MenuAway,    // away by its pause menu
    MenuBack,    // back from it
    RedNoBit,    // red: away, its pose sent without the bit
    RedBack,     // the guest's reds are over and it is back: the host's red
    Done,        // the guest has nothing left
    // host -> guest
    HostAway,    // whether the host was away before the guest came (1/0)
    Stood,       // the host stands beside the guest
    Seen,        // the host read what the guest's last word named
    // either way
    Stop,        // the sender has said its verdict
};

// A drill line, `away_drill: <host|guest> ...`.
void Say(const char* fmt, ...);

// The drill's end on this peer: the line, the verdict, the other peer told, the seams off and the window back.
void Verdict(coop::rig_verdict::Outcome o, const char* fmt, ...);

// A new wait begins: `missing` names what it waits for, and after `boundMs` the run is INVALID by that name.
void Advance(const char* missing, uint64_t boundMs = kStepBoundMs);

// The session of this tick.
coop::net::Session& TheSession();
// Ticks of this peer's away clock the drill has read.
uint64_t Ticks();
// When the current wait began, on away_state's clock.
uint64_t Since();

void Send(Word w, uint32_t value = 0);
// The next word from the other peer, false when none waits.
bool TakeWord(Word& w, uint32_t& value);
// True once the next word is `w`; any other word ends the run INVALID.
bool Expect(Word w, uint32_t* value = nullptr);

// The window the guest's drill minimised, put back without activating it. A no-op when none is.
void RestoreWindow();
void MinimiseWindow();

// What the plate over the player of `slot` shows of the away mark on this screen.
enum class Mark {
    NotInView,   // no plate to judge yet: `why` names what lacks
    Shown,       // the computer's picture stands before the name
    Absent,      // the mark's box is collapsed
    Wrong,       // a box is shown that does not hold that picture, or the plate has none: `why`
    Unreadable,  // the engine could not be asked: `why`
};
Mark ReadMark(int slot, const char*& why);
// Turns this player's view to the plate of the player of `slot`.
void LookAtPlate(int slot);

// The session's state is being torn down: a drill still running ends INVALID and puts its things back.
void SessionEnded();

// One tick of each side, after away_state's, with its clock.
void HostTick(uint64_t nowMs);
void GuestTick(uint64_t nowMs);

}  // namespace coop::dev::away_drill::detail
