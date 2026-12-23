// coop/dev/laptop_power_drill_detail.h -- what the halves of coop/dev/laptop_power_drill share: the arm, the marker
// words between the peers and the one verdict. Private to the drill's sources.

#pragma once

#include "coop/interactables/laptop_power.h"
#include "coop/session/rig_verdict.h"

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::dev::laptop_power_drill::detail {

enum class Arm : uint8_t { Off, Walk, JoinOn, JoinMid, Alone };
Arm ArmNow();

inline constexpr uint8_t kPowerAction = 8;  // actionOptionIndex's power button
inline constexpr uint8_t kEnterAction = 4;  // actionOptionIndex's other action of the same entry

// A marker's token: the word in the top byte, its argument below.
enum class Word : uint32_t {
    // client to host
    Ready = 1,   // joined, its computer watched
    AtComputer,  // beside the computer
    Pressed,     // arg: the step whose press it has made (sent behind the press's own request)
    ChainStart,  // arg: the tick count's low 24 bits at a press that started its chain
    Report,      // its settled state, the bits below
    // host to client
    Walk,        // walk to the computer
    Press,       // arg: the step
    Ask,         // arg: the bits below
    Leave,       // end this session
};
// From a client to the host, from the host to slot 1. Game thread.
void SendWord(coop::net::Session& s, Word word, uint32_t arg);

// Report's argument: the Ask's number in bits 0-7, then flags, then three counts of four bits.
inline constexpr uint32_t kReportOpened = 1u << 8;
inline constexpr uint32_t kReportHostKnown = 1u << 9;    // a level from the host has arrived
inline constexpr uint32_t kReportFirstChain = 1u << 10;  // the first one said a chain
inline constexpr int      kSoundsShift = 12;     // the refusal sounds since this client's last press
inline constexpr int      kPressesShift = 16;    // the lane's presses that started a chain
inline constexpr int      kShortenedShift = 20;  // those of them it shortened
// Ask's argument: its number in bits 0-7, then the host's computer.
inline constexpr uint32_t kAskOpened = 1u << 8;
inline constexpr uint32_t kAskPowered = 1u << 9;

// The run's verdict, said once; nothing of the drill runs after it.
void Finish(coop::rig_verdict::Outcome outcome, const char* fmt, ...);

// The local player's press of the computer, as the game dispatches it. False, the run INVALID, when it did not run.
bool Press(uint8_t action);

// Whether a computer rests: its own chain over, by the tracker and by the game's `anim`.
inline bool Settled(const coop::laptop_power::View& v) {
    return v.computer && !v.tracker.InFlight() && !v.power.anim;
}

namespace client {
void Tick(coop::net::Session& s);
void OnWord(Word word, uint32_t arg);
void OnFollowed(const coop::laptop_power::Followed& f);  // inside the VM's call: queues only
void Reset();
}  // namespace client

namespace host {
void Install();  // the claim driver of the held step
void Tick(coop::net::Session& s);
void OnWord(Word word, uint32_t arg);
void OnFollowed(const coop::laptop_power::Followed& f);  // inside the VM's call: notes only
// The session ended for the last client. A step that asked for it goes on; any other end of a begun run is INVALID.
void OnDisconnect();
}  // namespace host

}  // namespace coop::dev::laptop_power_drill::detail
