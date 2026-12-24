// coop/interactables/floppy_slot_eject_back.h -- the name the floppy slot lane gives a device across peers, and the [dev]
// surface of its contested-slot rules: what they did this session and an observer of every canonical entry the client
// settles. The surface is defined in floppy_slot_eject_back.cpp; it sits below floppy_slot_sync so the eject-back needs
// nothing of the sync.

#pragma once

#include "ue_wrap/devices/floppy_slot.h"

#include <cstdint>

namespace coop::floppy_slot_sync {

// One disc device across peers: its kind, and its id within the kind -- a server box's is coop/interactables/server_farm's,
// the one laptop's is kLaptopId.
struct DeviceKey {
    ue_wrap::floppy_slot::DeviceKind kind;
    uint32_t id;
};
inline constexpr uint32_t kLaptopId = 1;

inline bool operator==(const DeviceKey& a, const DeviceKey& b) { return a.kind == b.kind && a.id == b.id; }
inline bool operator!=(const DeviceKey& a, const DeviceKey& b) { return !(a == b); }
inline bool operator<(const DeviceKey& a, const DeviceKey& b) { return a.kind != b.kind ? a.kind < b.kind : a.id < b.id; }

}  // namespace coop::floppy_slot_sync

namespace coop::floppy_slot_sync::dev {

// [dev] What the contested-slot rules did this session (the HOST's refusals of a claim naming another disc than the holder, the
// CLIENT's ejects of its own disc and their ends), and an observer of every canonical entry the client's lane settles, for the
// disc race drill. Game thread.
struct SwapCounts {
    uint32_t refused;      // HOST: claims refused for naming another disc than the holder
    uint32_t ejected;      // CLIENT: ejects of its own disc issued and taken, the disc coming back out through the game's own eject
    uint32_t finished;     // CLIENT: ejects that ended and applied the canonical after it
    uint32_t replaced;     // CLIENT: canonicals that replaced the pending one (the newest wins)
    uint32_t overwrote;    // CLIENT: own discs a canonical was written over (the red arm disc_swap_off only)
    uint32_t dropped;      // CLIENT: pending ejects dropped (their device was destroyed, the world changed, the session ended)
};
SwapCounts Counts();

// How a canonical entry ended on this client: written or found equal (Landed), applied after the eject that brought this
// peer's own disc back out (EjectedBack), or written over this peer's own disc (Overwrote). Called after the slot holds
// what it will hold, on the game thread, from a chunk or from the finish watch.
enum class Landing : uint8_t { Landed, EjectedBack, Overwrote };
using LandingFn = void (*)(DeviceKey key, Landing how);
void SetLandingObserver(LandingFn fn);

}  // namespace coop::floppy_slot_sync::dev
