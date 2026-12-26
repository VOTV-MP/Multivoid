// coop/player/hand_spend.h -- an item in a client's hand, spent by an act the host judges.
//
// A verb that consumes the held item (a toolbox use, an ATV module, a tower fuse, a generator upgrade) runs on its
// client first and sends its request after; the host cannot see the client's inventory, so the evidence that the act
// was paid is the hand lane's own record of that slot (coop/player/hand_item): its last held class, and the hold
// generation that record numbers. The request itself is the spend, judged when the lane judges the request (the tower
// and generator lanes as it arrives, the ATV at its take), as MTA's server checks a client's shot as it reads it
// (CBulletsyncPacket.cpp:193-201). Deliberate divergence: MTA checks a weapon table the server owns
// (CPlayerPuresyncPacket.cpp:215-231); the host has no record of a client's inventory, so the hand lane's last
// announce is the evidence and the use count of a hold bounds it.
//
// A hold announced after the last spend starts over; a request with no hold behind it finds none left. The state is
// per slot and clears with the slot's occupant. Game thread, host.

#pragma once

#include <cstdint>
#include <string>

namespace coop::hand_spend {

// Whether `slot`'s last held class is `cls` and its current hold generation (hand_item::HoldGeneration) has a use left of
// `uses`: if so one use is counted and true is returned. The number moves on each hold the client's own hand lane
// announces, so it is a rate bound on that announce (kHandBudget, charged as debt when the lane applies an owed hold at a
// request), not the identity of an item: a client that empties
// its hand and announces a hold again starts a new one. The item is spent on its copy by then, so a use is counted
// whatever the verdict after it.
bool Spend(uint8_t slot, const wchar_t* cls, uint32_t uses);

// The uses `slot`'s current hold has left of `uses`, counted by Spend, and none charged: a verb whose answer names the count (the
// office tape's) reads it before and after its Spend. A hold announced after the last spend starts over at `uses`. Game thread, host.
uint32_t Left(uint8_t slot, uint32_t uses);

// Left and Spend for the hold numbered `gen` that a judge saw earlier (hand_item::SeeHold), whatever the hand holds since: a
// client that lets its item go with its ask is judged and charged for that hold. A hold older than the last one spent has
// none left. Game thread, host.
uint32_t LeftOf(uint8_t slot, uint32_t gen, uint32_t uses);
bool SpendOf(uint8_t slot, uint32_t gen, uint32_t uses);

// The uses a held class gives its item, by the class's name; false when they do not read.
using UsesOf = bool (*)(const std::wstring& cls, uint32_t& uses);

// Spend for the class named `base` or any class descending from it (hand_item::ClassNameIsA): the duct tape is a
// toolbox. The uses are the last held class's own (`usesOf`): the toolbox's ten, the duct tape's one. `unread` is true
// when the class matched and its uses did not read: the request is refused and the caller counts that reason. Game
// thread, host.
bool SpendA(uint8_t slot, const wchar_t* base, UsesOf usesOf, bool& unread);

}  // namespace coop::hand_spend
