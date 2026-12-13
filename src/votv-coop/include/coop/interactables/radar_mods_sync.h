// coop/interactables/radar_mods_sync.h -- the radar panel's own four module slots are the host's (Ghezra/Multivoid issue 74).
//
// 0.9.0n panel_radar_C keeps its physical modules in its own `upgrades`, four bytes apart from the desk's twelve
// (coop/interactables/physmods_sync). A module dropped on a slot plugs in by the slot's overlap (setUpgSlot); the action-4 press
// on a looked-at slot pulls it out into the presser's hand; updModules applies the slots (the radar's point colours, radius,
// tracking). Each ran on the one machine, so a module one player plugged worked for that player alone.
// The radar is one actor of the base, found by its class; it has no element id. The lane rides the desk lane's message
// (PhysModsState): op 4, the host's four slots (`bytes`), sent at each run of the host's updModules and to a joiner at its
// connect replay; op 5, a client's pull (`byte` the module its copy showed in the looked-at slot). A client's copy runs no
// setUpgSlot (a module it drops lands on the host's copy too, whose overlap plugs it) and its pull is cancelled and asked. The
// host judges each sender's pulls from its own queue and budget: the sender alive, its body within reach of the radar, the
// module in a slot. It empties the slot, drops the module before the radar (the asker's hand is not the host's to fill) and
// runs updModules, whose POST tells every client; a refused pull is counted by its reason and answered with the host's slots.
// A client writes the host's slots and runs updModules. Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct PhysModsStatePayload;
}  // namespace coop::net

namespace coop::radar_mods_sync {

inline constexpr uint8_t kOpRadarState = 4;
inline constexpr uint8_t kOpRadarPull = 5;

// The reasons a host refuses a client's pull, counted apart.
enum class Why : uint8_t { Dead, NoRadar, NoModule, OutOfReach, Emptied, QueueFull, kCount };
const char* WhyName(Why why);

void Install(coop::net::Session* session);
// The watches' resolve until settled; HOST: each sender's queued pulls, served at its budget.
void Tick();
// Op 4 or 5 from the wire, after the desk lane's size check: the sender's slot and every module byte are checked here.
void OnPayload(const coop::net::PhysModsStatePayload& p, uint8_t senderSlot);
// HOST: the radar's slots to one joiner, at its connect replay.
void SendTo(int slot);
void OnDisconnect();

namespace dev {
// The radar's four slots on this peer, false when the radar or its slots do not read.
bool ReadSlots(uint8_t (&out)[4]);
// HOST: the pulls run for a client, and the refusals counted under `why`.
uint32_t PullsRun();
// HOST: whether a pull of `slot`'s waits in its queue.
bool Queued(uint8_t slot);
uint32_t Refused(Why why);
// HOST: the slot states it sent. CLIENT: the pulls this client asked; the setUpgSlot runs of its copy cancelled, and run
// under radar_mods_plug_off.
uint32_t PullsAsked();
uint32_t PlugsCancelled();
uint32_t PlugsRun();
uint32_t StatesSent();
}  // namespace dev

}  // namespace coop::radar_mods_sync
