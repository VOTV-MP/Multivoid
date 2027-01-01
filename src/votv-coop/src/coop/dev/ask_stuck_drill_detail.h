// coop/dev/ask_stuck_drill_detail.h -- the ask-stuck drill's shared parts (private to its units): the arms, the words
// between the two peers, what could not be measured, and what a peer does and reads in its own world.

#pragma once

#include "ue_wrap/core/types.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace coop::net { class Session; }

namespace coop::dev::ask_stuck_drill::detail {

// The host-side cause an arm holds (`switches` holds `body`'s and asks of a HostRun family first), or later sessions of
// the same processes: `again` by the same host, `swap` with the two processes' places changed, `turns` as `swap` and then
// changed back; or a lane's incoming rows held, on the guest (`pause_signals`, `pause_mails`) or on the host
// (`pause_host`, the signal lane; `pause_rejoin`, with the guest joining again while they wait); or no take at all
// but what a guest that joins again is told of the host's lists (`seed`). The row's words are ArmName's.
enum class Arm : uint8_t {
    Off, Ready, Reservation, Body, Contents, Gate, Again, Swap, Turns, Switches, PauseSignals, PauseMails, PauseHost,
    PauseRejoin, Seed,
};
Arm CurrentArm();               // resolved once
const char* ArmName(Arm arm);
inline bool ChangesPlaces(Arm arm) { return arm == Arm::Swap || arm == Arm::Turns; }
inline bool ManySessions(Arm arm) { return arm == Arm::Again || ChangesPlaces(arm); }
inline bool Pauses(Arm arm) {
    return arm == Arm::PauseSignals || arm == Arm::PauseMails || arm == Arm::PauseHost || arm == Arm::PauseRejoin;
}
bool FirstHost();               // this process was the host at the drill's first tick

inline constexpr int kGuestSlot = 1;
inline constexpr int kProps = 6;          // crowbar 1 is the baseline, 2..5 the asks, 6 the ask after
inline constexpr int kFirstAsk = 2;
inline constexpr int kLastAsk = 5;
inline constexpr int kAsks = kLastAsk - kFirstAsk + 1;
inline constexpr int kAfterAsk = 6;
inline constexpr int kBoxIndex = 0;       // the filled box's index in the words; in the arms that put one
inline constexpr int kLamps = 2;          // the desk lamps of the switches arm, past the crowbars in the indices
inline constexpr int kFirstLamp = kProps + 1;
inline constexpr int kSlots = kFirstLamp + kLamps;
inline constexpr uint64_t kBoundMs = 60000;    // a wait past this is not measured
inline constexpr uint64_t kJoinBoundMs = 600000;
inline constexpr uint64_t kRowsBoundMs = 120000;   // the pause arms' rows, about 20 s of them

// The switches arm makes one take under its cause, the others four.
inline int LastAskOf(Arm arm) { return arm == Arm::Switches ? kFirstAsk : kLastAsk; }
// The box is the first ask of the contents arm; every other ask is of the crowbar of its own index.
inline int SlotOfAsk(int index) { return CurrentArm() == Arm::Contents && index == kFirstAsk ? kBoxIndex : index; }

// How an ask ended. The letter is the summary's. The last three are a copy with no element id, which no ask can name:
// refused as not ready, taken by the guest while the host's stands, and taken with the host's ended by its key.
enum class End : uint8_t { None, Granted, QueueFull, Refused, Waited, AtOnce, NotReady, Doubled, KeyTaken };
char Letter(End end);

// A marker's top byte is its word; the low 24 bits are its argument. A pair of words is one value: its low half's word,
// then the next number up.
enum class Word : uint32_t {
    // the host's
    PropLow = 1,    // the index in bits 16..23, the low half of the element id below
    PropHigh = 2,   // the same, the high half
    Switch = 3,     // the hash of the light switch's key, 0 when there is none
    Prepare = 4,    // every id is sent: wait for the copies, take the first crowbar
    Go = 5,         // ask with the cause about to be held
    LetGo = 6,      // the cause is let go
    After = 7,      // ask for the last crowbar
    KeyLow = 8,     // the index in bits 16..23, the low half of the hash of the prop's key below
    KeyHigh = 9,    // the same, the high half
    Stands = 10,    // the prop index in bits 8..15, 1 in the low byte when the host's prop still stands
    Leave = 11,     // the guest leaves the session (the pause arms' and seed's)
    PausePress = 12,  // pause_host: the host's lane holds its rows, take now; the number waiting there
    RowsForwarded = 13,  // pause_rejoin: behind the lines the lane sent the guest that joined again
    ReadAgain = 14,   // pause_rejoin: the host has let go and its lane has polled; read your rows once more
    // the guest's
    Baseline = 16,  // the baseline take's End
    Ready = 17,     // the asks begin behind this word
    AskMade = 18,   // the index of an ask just pressed
    AskEnd = 19,    // the index in bits 20..23, its End in bits 16..19, the milliseconds below (saturated)
    AsksDone = 20,  // the four asks are closed
    Released = 21,  // the guest let go what it held
    Missed = 22,    // a Miss the guest could not measure
    StandsAsk = 23, // does the host's prop of this index stand
    Refusals = 24,  // how many times the guest's registry has refused a mirror
    LampsAsked = 25,  // both lamps are pressed, so two asks of a HostRun family are sent
    // The gate arm, after a given-up ask: its index in bits 20..23, then what the host sent since the ask, ten bits each
    // (saturated): the ordered lane's messages beside a join snapshot's own, and below them the fast lane's.
    Arrived = 26,
    PauseHeld = 27,   // pause_signals, pause_mails: the guest holds its lane, make the rows
    PauseSaid = 28,   // a pause arm's guest, or seed's, has said the verdict: the host's steps end
    RejoinRows = 29,  // pause_rejoin: rows 1..256 stand on the guest that joined again, once each; how many stand
    RejoinRead = 30,  // pause_rejoin: they still do at the second read; how many stand
    // seed, the host's
    SeedFilled = 31,  // the first rows are made and told
    SeedYoung = 32,   // leg once: the removals its flush found untold
    SeedBase = 33,    // leg owed: the rows the guest's save is to hold are made and told
    // seed, the guest's
    SeedFillHeld = 34,  // it holds the first rows
    SeedOnceOk = 35,    // leg once held
    SeedGuestDid = 36,  // leg owed: its own rows are made and removed, and told
};

inline uint32_t ArrivedArg(int index, uint32_t other, uint32_t fast) {
    return (static_cast<uint32_t>(index) << 20) | ((other > 0x3FFu ? 0x3FFu : other) << 10) | (fast > 0x3FFu ? 0x3FFu : fast);
}

inline uint32_t AskEndArg(int index, End end, uint64_t ms) {
    return (static_cast<uint32_t>(index) << 20) | (static_cast<uint32_t>(end) << 16) |
           static_cast<uint32_t>(ms > 0xFFFFu ? 0xFFFFu : ms);
}

// What could not be measured, each one a clause of the INVALID verdict.
enum class Miss : uint32_t {
    None = 0,
    GuestNeverReady, Spawn, NoEid, Fill, ContentsNeverSent, NoCopy, VerbDidNotRun, RanUnasked, AskNeverClosed,
    ClosedBlind, Baseline, BaselineLeft, GuestSilent, QueueNeverDrained, CauseAbsent, LampNotAsked, LampsNotQueued,
    NoBeacon,
    // the arms of many sessions
    NoSaveSlot, ReloadFailed, HostRefused, NeverHostedAgain, NeverJoinedAgain,
    // the pause arms
    RowRefused, RowsNeverWaited, OddEnd, RowsStayed, RowNotDeleted, RefusedRowStayed, RowsNeverCame, NoPoll,
    // seed
    SeedNotCut, SeedNoYoungRow, SeedReadyTooSoon, SeedNeverSettled, SeedMeadow,
    Count,
};

// ---- words and the verdict (ask_stuck_drill.cpp) ----
uint64_t Now();
void Fact(const char* fmt, ...);
void Send(Word word, uint32_t arg = 0);
bool NextWord(Word& word, uint32_t& arg);     // the next unread word of this session
void Invalid(Miss what);                      // the host says the verdict; the guest tells the host
void InvalidHere(Miss what, const char* why = nullptr);   // this peer says the verdict: no session carries a word
void Verdict(bool pass, const char* letters); // PASS or FAIL with the letters: the host's, or a pause arm's guest's
bool Over();                                  // a verdict was said or sent: no later step runs

// A 32-bit value of one prop as two words, the index in the arguments' top byte. ReadPair is true when `word` was one of
// the two.
inline void SendPair(Word low, int index, uint32_t value) {
    Send(low, (static_cast<uint32_t>(index) << 16) | (value & 0xFFFFu));
    Send(static_cast<Word>(static_cast<uint32_t>(low) + 1), (static_cast<uint32_t>(index) << 16) | (value >> 16));
}
template <size_t N>
inline bool ReadPair(Word low, Word word, uint32_t arg, uint32_t (&values)[N]) {
    const uint32_t index = (arg >> 16) & 0xFFu;
    const bool isLow = word == low;
    if ((!isLow && static_cast<uint32_t>(word) != static_cast<uint32_t>(low) + 1) || index >= N) return false;
    if (isLow) values[index] = arg & 0xFFFFu;
    else values[index] |= (arg & 0xFFFFu) << 16;
    return true;
}

// ---- this peer's world (ask_stuck_drill_world.cpp) ----
void* Me();
uint32_t EidOf(void* actor);
void* CopyOf(uint32_t eid);                   // the live prop of an element id here, null when none
uint32_t KeyHashOf(void* prop);               // the hash of its key, never 0; 0 when it has no key
void* CopyByKey(uint32_t hash);               // the live keyed prop tracked here under that hash, null when none
size_t LocalRows();                           // the registry's own (not mirrored) prop and decal rows
// HOST: a crowbar at `index`'s place on the line across the middle of the two players at `me` and `guest`, the gem box
// further along that line. Null when there is no floor there or nothing spawned.
void* SpawnCrowbar(const ue_wrap::FVector& me, const ue_wrap::FVector& guest, int index);
void* SpawnBox(const ue_wrap::FVector& me, const ue_wrap::FVector& guest);
// HOST: a desk lamp of the switches arm, `lamp` 0 or 1, past the crowbars on the side away from the box.
void* SpawnLamp(const ue_wrap::FVector& me, const ue_wrap::FVector& guest, int lamp);
bool PressLamp(void* lamp);                   // GUEST: the lamp's own use from its action menu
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
// One saved signal or mail named "askstuck_pause_<n>", made by the game's own append; one `n` makes the same content
// each time. Null when the game took it, else why not.
const char* MakeSignal(int n);
const char* MakeMail(int n);
// Deletes one row of that name, a mail or a saved signal, by the game's own delete. False when none stands here or
// the call did not run.
bool DeleteRow(bool mail, int n);
// The drill's rows standing here: byN[n] gets how many of row n, for n below its size; returns how many in all.
size_t RowsHere(bool mail, std::vector<int>& byN);
// The same three by a whole name, a saved signal's or a mail's topic, and every name of that list here.
const char* MakeSignalNamed(const std::wstring& name);
const char* MakeMailNamed(const std::wstring& name);
bool DeleteNamed(bool mail, const std::wstring& name);
void NamesHere(bool mail, std::vector<std::wstring>& out);
bool SaveHostWorld();                         // HOST: the game's own save of the loaded slot; false when not run

// ---- one take of the guest's (ask_stuck_drill_take.cpp) ----
struct Ended {
    End end = End::None;
    int reason = 0;   // the host's refusal, when it answered one
    uint64_t ms = 0;
};
Miss TakePress(uint32_t eid, bool hold);      // the game's own take, or hold; Miss::None when it ran
bool TakePoll(Ended& out, Miss& miss);        // true once the take pressed last has ended
// The same take of a copy with no element id, which ends inside the call: `taken` when the copy went here, false when
// the call was refused as not ready.
Miss TakeUnbound(void* copy, bool hold, bool& taken);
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

// ---- the arms of many sessions (ask_stuck_drill_again.cpp) ----
void AgainInstall();                                // the slot's departure is heard, for `turns`
void AgainHostTick(coop::net::Session& session);
void AgainGuestTick(coop::net::Session& session);
void AgainNoSession(coop::net::Session& session);   // every frame no session runs
void AgainSessionEnded(coop::net::Session* session);
// GUEST, no session: dials the host again while the menu stands, at most once in a while; `nextMs` and `dials` are the
// caller's.
void DialTheHost(uint64_t& nextMs, int& dials);

// ---- the arms of the waiting rows (ask_stuck_drill_pause.cpp, ask_stuck_drill_pause_guest.cpp) ----
void PauseHostTick(coop::net::Session& session);
void PauseGuestTick(coop::net::Session& session);
void PauseLetGo();                                  // both lanes' holds go
void PauseReset();
// HOST, on the teardown of a session that lives on: true when the arm waits for its guest to leave, which it now has,
// or is past that leave in `pause_rejoin`.
bool PauseGuestGone();
// GUEST, on the end of its own session: true when `pause_rejoin`'s guest left, or is dialling, to join the host again.
bool PauseGuestRejoins();
void PauseNoSession();                              // every frame no session runs: that guest dials

// ---- the arm of the joiner's seed (ask_stuck_drill_seed.cpp, ask_stuck_drill_seed_guest.cpp) ----
void SeedHostTick(coop::net::Session& session);
void SeedGuestTick(coop::net::Session& session);
void SeedLetGo();                                   // every hold the arm set goes
void SeedReset();
// HOST, on the teardown of a session that lives on: true when the arm is at or past a leave of its guest's.
bool SeedGuestGone();
// GUEST, on the end of its own session: true when the guest left, or is dialling, to join the host again.
bool SeedGuestRejoins();
void SeedNoSession();                               // every frame no session runs: that guest dials

}  // namespace coop::dev::ask_stuck_drill::detail
