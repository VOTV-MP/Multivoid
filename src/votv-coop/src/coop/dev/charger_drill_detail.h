// coop/dev/charger_drill_detail.h -- the charger drill's shared parts (private to its units): the words between the two
// peers, what could not be measured, and what a peer reads and does in its own world.

#pragma once

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/types.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace coop::net { class Session; }

namespace coop::dev::charger_drill::detail {

// A marker's top byte is its word; the low 24 bits are its argument. A command's argument is its slot in the low byte and
// its number above; a report ends with that number. An energy travels as tenths plus one, 0 an empty slot.
enum class Word : uint32_t {
    // the guest's
    Arrived = 1,    // bit 0: the walk reached the host
    Back = 2,       // the guest that came back stands ready
    Missed = 3,     // a Miss the guest could not measure
    Slot = 4,       // one slot of the guest's copy: the slot in bits 16..23, its energy word in the low 16
    Plugged = 5,    // the copy's plugged count
    InvCount = 6,   // the drill's batteries in the guest's inventory
    InvEnergy = 7,  // the first one's energy word
    Hand = 8,       // 1 when the guest's hand holds a battery
    Done = 9,       // the report's end
    // the host's
    ChargerLow = 16,   // the two halves of the charger's element id
    ChargerHigh = 17,
    Report = 18,    // report what the copy, the inventory and the hand hold
    Take = 19,      // press the slot, wait the ask out, report
    Put = 20,       // the same, with a battery in the hand
    TakeHeld = 21,  // the same, the commit held back
    Release = 22,   // send the held commit, report
    AwaitHand = 23, // wait for the battery given into the hand, report
    Leave = 24,     // leave the session, to be launched again
};
inline constexpr size_t kWords = 32;

// What could not be measured, each one a clause of the INVALID verdict.
enum class Miss : uint32_t {
    None = 0,
    GuestNeverReady, GuestWalk, GuestBody, HostBody, Spawn, NoEid, NoSpot, HandNotEmpty, Fields, Inventory, HostHold,
    HostOwnPut, PressStub, NoCopy, NoAsk, GuestSilent, GuestHold, CommitNotHeld, GuestNeverLeft, GuestNeverBack,
    LateForJoin, HostUnseen, Count,
};

inline constexpr int kSlots = 4;
inline constexpr int kGuestSlot = 1;
inline constexpr uint64_t kBoundMs = 60000;      // a wait past this is not measured
inline constexpr uint64_t kWalkBoundMs = 200000;
inline constexpr uint64_t kRejoinBoundMs = 600000;

inline uint32_t EnergyWord(float v) { return v < 0.f ? 0u : static_cast<uint32_t>(v * 10.f + 0.5f) + 1u; }
inline float EnergyOfWord(uint32_t w) { return w == 0 ? -1.f : static_cast<float>(w - 1) / 10.f; }

// ---- words and the verdict (charger_drill.cpp) ----
uint64_t Now();
void Fact(const char* fmt, ...);
void Send(Word word, uint32_t arg = 0);
bool NextWord(Word& word, uint32_t& arg);     // the next unread word of this session
void Invalid(Miss what);                      // the host says the verdict; the guest tells the host
void Failed(const char* fmt, ...);            // host: the FAIL, with what was read
void Passed();                                // host: PASS
bool Over();                                  // a verdict was said or sent: no later step runs

// ---- this peer's world (charger_drill_world.cpp) ----
struct Slots {
    float b[kSlots] = {-1.f, -1.f, -1.f, -1.f};
    int plugged = 0;
};
void* Me();
uint32_t EidOf(void* actor);
void* SpawnCharger(const ue_wrap::FVector& at);                  // frozen, no cord
void* SpawnBattery(const ue_wrap::FVector& at, float energy);
bool ReadSlots(void* charger, Slots& out);
// The point on the ground between `a` and `b`, `aside` cm off their line, on ground as high as `a`'s own.
bool GroundBetween(const ue_wrap::FVector& a, const ue_wrap::FVector& b, float aside, ue_wrap::FVector& out);
// The game's own actionOptionIndex action 4 on `charger` with `lookingAt` written to `slot`, as the local player's press.
bool PressSlot(void* charger, int slot);
bool HandEmpty();
bool HandBattery(float* energy);                                 // the hand holds a battery; its energy when asked
bool HoldBattery(void* battery);                                 // the game's Hold Object on it
// The keys of the batteries in this player's inventory now; the energies of those whose key is not in `baseline`.
bool InventoryKeys(std::vector<std::wstring>& out);
bool InventoryNew(const std::vector<std::wstring>& baseline, std::vector<float>& energies);
// The live batteries of this world, a hand's own copy and every hand mirror left out; those of `baseline` left out.
void WorldBatteries(std::vector<void*>& out);
int WorldNew(const std::vector<ue_wrap::CachedObjRef>& baseline);

// ---- the two peers (charger_drill_host.cpp, charger_drill_guest.cpp) ----
void HostTick(coop::net::Session& session);
void HostReset();
void GuestTick(coop::net::Session& session);
void GuestReset();

}  // namespace coop::dev::charger_drill::detail
