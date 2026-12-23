// coop/session/local_grants.h -- which of the projected nodes this machine holds: the answer the
// dev features, the cheat tools and the moderation buttons read, from any thread. In a running
// session it is the host's grant for this machine (the host computes its own, a client is sent its
// own: coop/session/grants_sync); solo and the menu keep today's answer, true. A bit is display
// only: the host's own check judges every act. One packed word holds the session serial and the bits, so
// a reader never pairs one session's bits with another's; a word written for another serial reads
// as the role's default (coop/permissions/grants_core.h).
// The state is stamped by the session serial, not ended at a session-end seam, a divergence from
// both precedents: readers on several threads cannot take a clear mid-read, and a word of another
// session reads as the role default. Nearest shape: MTA's sync time context, a stamp the receiver
// compares instead of a reset (reference/mtasa-blue/Server/mods/deathmatch/logic/CElement.cpp:1281-1306).
#pragma once

#include "coop/permissions/grants_core.h"

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::session::local_grants {

// Once, at session bring-up, beside the other dev installs: the process's one long-lived Session.
void Install(coop::net::Session* session);

// May this machine use the local feature `n`? Any thread, lock-free. No session or not running:
// true. Running: the packed word read FIRST, then the current serial.
bool Has(coop::permissions::grants::Projected n);

// True when `Has` is true for any entry of the DevLocal origin (not the cheats right, which the player tools read
// themselves, and not a moderation action): the developer controls have something to show. Any thread.
bool AnyDevLocal();

// The serial the stored bits were written for (the packed word's high half; 0 before any write).
// Any thread.
uint32_t AppliedSerial();

// Game thread, the writer: one release store of the packed `serial` and `bits`, then every observer, in
// the order added, with what was written. They are called on EVERY call, whether or not the bits differ:
// a rejoin writes the same bits under a new serial, and a page open across it must read again.
void SetBits(uint32_t serial, uint32_t bits);

// Game thread: adds a function called after each SetBits with the serial and bits just written, so a surface re-reads
// what it shows: the pause menu's players page, the sandbox gate, the Tools window, the Settings screen, the nameplate's
// denial line, the guest's word about its cheats right and about what the host lets it do, and drills, which see each
// write as an event. At most kMaxBitsObservers, and a refusal is logged as an error once; a function added twice is kept
// once. False when the list is full or `fn` is null.
inline constexpr unsigned kMaxBitsObservers = 12;
bool AddBitsObserver(void (*fn)(uint32_t serial, uint32_t bits));

}  // namespace coop::session::local_grants
