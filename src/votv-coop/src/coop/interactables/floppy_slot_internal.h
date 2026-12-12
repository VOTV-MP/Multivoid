// coop/interactables/floppy_slot_internal.h -- what the floppy slot lane's two files share: a slot as the lane holds it, the
// seam back into floppy_slot_sync.cpp, and the contested-slot rules of floppy_slot_eject_back.cpp. Impl-private: nothing
// outside coop/interactables includes this. Game thread.

#pragma once

#include "floppy_slot_wire.h"

#include "ue_wrap/devices/floppy_slot.h"

#include <cstddef>
#include <cstdint>
#include <string>

namespace coop::floppy_slot_sync::detail {

namespace FS = ue_wrap::floppy_slot;

// The shadow and awaiting tables' key: one device of one kind.
inline uint32_t DeviceKey(FS::DeviceKind kind, size_t index) {
    return (static_cast<uint32_t>(kind) << 16) | static_cast<uint32_t>(index);
}

// Which disc a record names: its key, or its whole record when it carries none (two keyless discs are never one disc by their
// blank key).
inline std::wstring DiscIdentity(const std::wstring& objectData) {
    std::wstring k = FS::ObjectDataKey(objectData);
    return k.empty() ? objectData : k;
}

// floppy_slot_sync.cpp's own: write `s` to the device and prime its shadow to what was written (ApplySlot), take the
// laptop's generation a deferred canonical names, and whether two slots read equal for the lane's digest scope (SlotEquals).
bool ApplyAt(FS::DeviceKind kind, size_t index, void* device, const Slot& s);
void TakeLaptopGeneration(uint32_t gen);
bool SlotsEqual(FS::DeviceKind kind, const Slot& a, const Slot& b);

}  // namespace coop::floppy_slot_sync::detail

// Two peers' discs in one slot. The host's slot has one holder, and the second disc goes back to its owner (docs/base-computer.md,
// "The floppy slot"). MTA latches a contested element and fails the second attempt
// (reference/mtasa-blue/Server/mods/deathmatch/logic/CGame.cpp:3150, :3340-3370); we diverge on one point: the second peer's
// disc was destroyed by its insert, so the loser gets it back through the game's own eject.
namespace coop::floppy_slot_sync::eject_back {

namespace FS = ue_wrap::floppy_slot;
using detail::Slot;

// Register the finish watches and the world-change drop (idempotent, latched once taken); the lane's 1 Hz tick retries until
// they are in.
void EnsureWatches();

// CLIENT, 1 Hz: an eject the lane could not issue (the watches were not live, or the game's eject did not take) is issued
// again once they are live, and a pending entry whose device died unseen is dropped.
void RetryHeld();

// HOST: what a claim does against an occupied slot. Take: it is applied (an empty claim is a real eject, and a claim for the
// holder's own disc with other rows updates them). Refuse: it names another disc than the holder; counted, said once per cause,
// and the slot is left alone. Echo: it is the holder's own record (a re-sent claim) and changes nothing. The caller answers a
// refusal and an echo with the canonical. A record without a key compares by its whole record, never as equal by its blank key.
enum class Claim : uint8_t { Take, Refuse, Echo };
Claim JudgeClaim(FS::DeviceKind kind, size_t index, uint8_t senderSlot, const Slot& holder, const Slot& claim);

// CLIENT: this peer reports `cur` as its slot's disc (a claim sent, or refused by the transport and retried).
void NoteClaim(FS::DeviceKind kind, size_t index, const Slot& cur);

// CLIENT: the slot is the lane's own until its eject finishes, so the sweep and the claim path skip it.
bool IsPending(FS::DeviceKind kind, size_t index);

// CLIENT, one canonical entry, before anything writes the slot. `holds` is the slot's own content (only read when `held`),
// `ownClaim` that the slot holds another disc than this peer last applied or claimed there, or its claim waits for an answer.
// Apply: write it. Overwrite: write it and a disc of this peer's goes with it (the red arm only). Deferred: the lane took it
// and this peer's disc stays in the slot; it applies the canonical once the game's eject has finished.
enum class Take : uint8_t { Apply, Overwrite, Deferred };
Take AtCanonical(FS::DeviceKind kind, size_t index, void* device, bool held, const Slot& holds, const Slot& in,
                 uint32_t gen, bool ownClaim);

// A canonical entry landed (written, found equal, or overwrote), for the observer a drill sets.
void NoteLanding(FS::DeviceKind kind, size_t index, bool overwrote);

// Session end: pending ejects are counted and said, then dropped.
void Reset();

}  // namespace coop::floppy_slot_sync::eject_back
