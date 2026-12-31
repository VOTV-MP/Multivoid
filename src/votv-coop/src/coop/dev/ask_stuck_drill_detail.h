// coop/dev/ask_stuck_drill_detail.h -- the ask-stuck drill's shared parts (private to its units): the arms, the words
// between the two peers, what could not be measured, and what a peer does and reads in its own world.

#pragma once

#include "ue_wrap/core/types.h"

#include <cstddef>
#include <cstdint>

namespace coop::net { class Session; }

namespace coop::dev::ask_stuck_drill::detail {

// The host-side cause an arm holds, or a second hosted world in the same processes: `again` by the same host, `swap`
// with the two processes' places changed. The row's words are ArmName's.
enum class Arm : uint8_t { Off, Ready, Reservation, Body, Contents, Gate, Again, Swap };
Arm CurrentArm();               // resolved once
const char* ArmName(Arm arm);
inline bool TwoSessions(Arm arm) { return arm == Arm::Again || arm == Arm::Swap; }
bool FirstHost();               // this process was the host at the drill's first tick

inline constexpr int kGuestSlot = 1;
inline constexpr int kProps = 6;          // crowbar 1 is the baseline, 2..5 the asks, 6 the ask after
inline constexpr int kFirstAsk = 2;
inline constexpr int kLastAsk = 5;
inline constexpr int kAsks = kLastAsk - kFirstAsk + 1;
inline constexpr int kAfterAsk = 6;
inline constexpr int kBoxIndex = 0;       // the filled box's index in the words; its own only in the contents arm
inline constexpr uint64_t kBoundMs = 60000;    // a wait past this is not measured
inline constexpr uint64_t kJoinBoundMs = 600000;

// How an ask ended. The letter is the summary's.
enum class End : uint8_t { None, Granted, QueueFull, Refused, Waited, AtOnce };
char Letter(End end);

// A marker's top byte is its word; the low 24 bits are its argument.
enum class Word : uint32_t {
    // the host's
    PropLow = 1,    // the index in bits 16..23, the low half of the element id below
    PropHigh = 2,   // the same, the high half
    Switch = 3,     // the hash of the light switch's key, 0 when there is none
    Prepare = 4,    // every id is sent: wait for the copies, take the first crowbar
    Go = 5,         // ask with the cause about to be held
    LetGo = 6,      // the cause is let go
    After = 7,      // ask for the last crowbar
    // the guest's
    Baseline = 16,  // the baseline take's End
    Ready = 17,     // the asks begin behind this word
    AskMade = 18,   // the index of an ask just pressed
    AskEnd = 19,    // the index in bits 20..23, its End in bits 16..19, the milliseconds below (saturated)
    AsksDone = 20,  // the four asks are closed
    Released = 21,  // the guest let go what it held
    Missed = 22,    // a Miss the guest could not measure
};

inline uint32_t AskEndArg(int index, End end, uint64_t ms) {
    return (static_cast<uint32_t>(index) << 20) | (static_cast<uint32_t>(end) << 16) |
           static_cast<uint32_t>(ms > 0xFFFFu ? 0xFFFFu : ms);
}

// What could not be measured, each one a clause of the INVALID verdict.
enum class Miss : uint32_t {
    None = 0,
    GuestNeverReady, Spawn, NoEid, Fill, ContentsNeverSent, NoCopy, VerbDidNotRun, RanUnasked, AskNeverClosed,
    ClosedBlind, Baseline, BaselineLeft, GuestSilent, QueueNeverDrained, CauseAbsent,
    // the two-session arms
    NoSaveSlot, ReloadFailed, HostRefused, NeverHostedAgain, NeverJoinedAgain, Count,
};

// ---- words and the verdict (ask_stuck_drill.cpp) ----
uint64_t Now();
void Fact(const char* fmt, ...);
void Send(Word word, uint32_t arg = 0);
bool NextWord(Word& word, uint32_t& arg);     // the next unread word of this session
void Invalid(Miss what);                      // the host says the verdict; the guest tells the host
void InvalidHere(Miss what);                  // this peer says the verdict: no session carries a word
void Verdict(bool pass, const char* letters); // host: PASS or FAIL with the letters
bool Over();                                  // a verdict was said or sent: no later step runs

// An element id as two words, its index in the arguments' top byte. True when `word` was one of them.
inline void SendEid(int index, uint32_t eid) {
    Send(Word::PropLow, (static_cast<uint32_t>(index) << 16) | (eid & 0xFFFFu));
    Send(Word::PropHigh, (static_cast<uint32_t>(index) << 16) | (eid >> 16));
}
inline bool ReadEid(Word word, uint32_t arg, uint32_t (&eids)[kProps + 1]) {
    const uint32_t index = (arg >> 16) & 0xFFu;
    if ((word != Word::PropLow && word != Word::PropHigh) || index > kProps) return false;
    if (word == Word::PropLow) eids[index] = arg & 0xFFFFu;
    else eids[index] |= (arg & 0xFFFFu) << 16;
    return true;
}

// ---- this peer's world (ask_stuck_drill_world.cpp) ----
void* Me();
uint32_t EidOf(void* actor);
void* CopyOf(uint32_t eid);                   // the live prop of an element id here, null when none
// HOST: a crowbar at `index`'s place on the line across the middle of the two players at `me` and `guest`, the gem box
// further along that line. Null when there is no floor there or nothing spawned.
void* SpawnCrowbar(const ue_wrap::FVector& me, const ue_wrap::FVector& guest, int index);
void* SpawnBox(const ue_wrap::FVector& me, const ue_wrap::FVector& guest);
// HOST: one step towards a box the guest can hold: its id, its slot bound, one floppy disc put in by its own addObject,
// and the disc gone out to the guest. Miss::None once all stand; else what it still lacks, `failed` when waiting cannot
// help.
Miss StepBox(void* box, bool& filled, uint32_t& eid, bool& failed);
// The light switch both peers flip and watch: the host picks the lowest-keyed switch of a powered group (its hash out,
// 0 when none), the guest finds the switch of that hash. GroupOn is 1 or 0, -1 unread.
void* PickSwitch(uint32_t& hash);
void* SwitchOfHash(uint32_t hash);
int GroupOn(void* sw);
bool PressSwitch(void* sw);                   // the switch's own use
void SayChat();                               // the host's line
bool ChatHere();                              // the line is in this peer's chat store

// ---- one take of the guest's (ask_stuck_drill_take.cpp) ----
struct Ended {
    End end = End::None;
    int reason = 0;   // the host's refusal, when it answered one
    uint64_t ms = 0;
};
Miss TakePress(uint32_t eid, bool hold);      // the game's own take, or hold; Miss::None when it ran
bool TakePoll(Ended& out, Miss& miss);        // true once the take pressed last has ended
void DescribeEnd(const Ended& e, char* out, size_t size);

// ---- the two peers (ask_stuck_drill_host.cpp, ask_stuck_drill_guest.cpp) ----
// HOST: the guest's world is ready and its body has a pose; both places read.
bool GuestStands(coop::net::Session& session, ue_wrap::FVector& me, ue_wrap::FVector& guest);
bool GuestWorldStands();                      // GUEST: this world is loaded and announced
bool CopyTakeable(uint32_t eid, bool hold);   // GUEST: the copy stands and the game would take it
void HostTick(coop::net::Session& session);
void HostLetGo(coop::net::Session* session);  // every cause this peer holds is let go
void HostReset();
void GuestTick(coop::net::Session& session);
void GuestReset();

// ---- the two-session arms (ask_stuck_drill_again.cpp) ----
void AgainHostTick(coop::net::Session& session);
void AgainGuestTick(coop::net::Session& session);
void AgainNoSession(coop::net::Session& session);   // every frame no session runs
void AgainSessionEnded(coop::net::Session* session);

}  // namespace coop::dev::ask_stuck_drill::detail
