// coop/dev/physmods_drill_detail.h -- what the module drill's three files share: the words, the reads and the staging of
// a peer's desk and hands (physmods_drill_world.cpp), and the clients' half (physmods_drill_guest.cpp). Game thread.
#pragma once

#include "ue_wrap/core/types.h"
#include "ue_wrap/desk/phys_mods.h"  // kSlots

#include <cstdint>
#include <vector>

namespace coop::net { class Session; }

namespace coop::dev::physmods_drill::detail {

// A marker is a word in the top byte, the sender's slot below it and a value in the low half. A client reports what it
// reads as Tally (the hand's type above the count of modules in its hand and bag), Seen (a slot above the byte it
// shows), Sounds and Canon, then Done with what its act saw.
enum class Word : uint8_t {
    Reds = 1, Tally, Seen, Sounds, Canon, Done, Stuck,  // a client to the host
    Stand = 20, Aim, Hand, Use, Carry, Drop, Throw, Take, Report, Clear, Ended, Abandon,  // the host to a client
};

inline constexpr uint32_t kRedEnd = 1, kRedMake = 2, kRedBirth = 4, kRedAsk = 8, kRedGuard = 16;

// Done's flags.
inline constexpr uint32_t kLeftBehind = 1;  // the module it let go is still in this world with no id
inline constexpr uint32_t kBoundNoAsk = 2;  // the module it let go got its id and no ask went to the host
inline constexpr uint32_t kLate = 4;        // the slot had changed before this client acted: not one step
inline constexpr uint32_t kEndedNoAsk = 8;  // the module it let go ended and no ask went for it
inline constexpr uint32_t kRefused = 16;    // its ask was answered, and not Ok
inline constexpr uint32_t kUnfit = 64;      // refused, and not because its slot was filled or its module gone
inline constexpr uint32_t kAstray = 128;    // the module it carried or threw never touched the slot meant
inline constexpr uint32_t kAbandoned = 32;  // the answer to Abandon: the words before it are over, whatever they did

// The desk's slots by their wire number, and the radar panel's first, which follows the desk's.
inline constexpr int kA = 0, kB = 1, kC = 2, kD = 3, kE = 4, kF = 5;
inline constexpr int kR = ue_wrap::phys_mods::kSlots;

uint32_t Token(Word word, int senderSlot, uint32_t value);
void Say(coop::net::Session& s, Word word, uint32_t value);           // a client to the host, the host to every client
void SayTo(coop::net::Session& s, int slot, Word word, uint32_t value);  // the host to one client

// ---- the world as this peer reads it ----
int SlotByte(int slot);                 // the byte a wire slot shows, 0 empty, -1 unread
int FilledSlots();                      // the desk's and the radar's slots that hold a module
uint8_t HandByte(void* player);         // the type of the module in the hand, 0 for none
void* Grip(void* player);               // what the grip holds, null once that is gone
int Carried();                          // the modules in the local player's hand and bag
std::vector<void*> WorldModules();      // every module actor of this world but the views in players' hands
void* NearestModule(uint8_t byte, const ue_wrap::FVector& at, float maxCm);
uint8_t Type(int n);                    // the n-th type the desk takes, 0 when it takes none
uint8_t RadarType();                    // the first type the radar takes, 0 when it takes none
bool SlotAt(int slot, ue_wrap::FVector& at);
bool SlotFacing(int slot, ue_wrap::FVector& out);  // level, out of the desk through its plate's opening; the desk's only
void KeepDeskCold();                    // the desk never explodes under the drill: its coldswap switch off

// ---- what the drill does ----
void LookAtPoint(void* player, const ue_wrap::FVector& at);
void* MakeModule(uint8_t byte, const ue_wrap::FVector& at);
bool PlugModuleInto(void* module, int slot, void* player);  // the desk's plugInModule
bool PressSlot(int slot, void* player);                      // a player's E on the slot
bool UseHeld(int slot, void* player);                        // the panel's playerUsedOn with the hand's module
bool DropHeld(void* player);                                 // the game's drop, placed where the player looks
bool PutBefore(void* module, int slot);                      // the module moved into the slot's trigger
bool DropInto(void* player, int slot);                       // the game's drop, its flight to the slot cut short
bool TakePlatesOff();                                        // the host: the two back plates before the desk's slots A to H

uint32_t LocalReds();                                        // the red arms armed on this peer

// ---- the clients' half ----
void GuestTick(coop::net::Session& s);
void GuestReset(uint32_t fromMarker);  // the words before `fromMarker` are not this client's

}  // namespace coop::dev::physmods_drill::detail
