// coop/interactables/cremator_fuel.h -- the cremator's fuel, its valve and its nozzle are the host's, and the can its pour fills
// is the host's record.
//
// The machine makes fuel from what it burns (`gasAmount`); its valve (`pouring`) pours it, every 0.25 s, into a gas can
// (prop_gascan_C) under its nozzle, raising the can's `amount`. A client's copy holds none of it: its own pour and its pour
// timer are refused, and its valve press is an ask the host judges (cremator_intent, actions 2 and 3).
//   HOST   -- the machine's own functions are the marks (script-gate POST watches): updPour (the valve, the stream), pourOut
//             (the drain, and the fill of the can under the nozzle) and ReceiveTick (the burn's add to gasAmount, which has no
//             function of its own: it sits in the tick's ubergraph, so a burning machine is read there and an idle one
//             returns at one bool). Each mark sends CrematorFuel when the valve or the nozzle differ from what was last told
//             of that cremator, or the fuel moved a step or reached zero. The can a pour filled is published as its own
//             record (prop_save_data) and the host's count of it (item_contents) takes the new number. No timer, no scan.
//   CLIENT -- the copy takes the host's fuel, valve and nozzle, and shows the stream through its own updPour. Game thread.

#pragma once

namespace coop::net {
class Session;
struct CrematorFuelPayload;
}  // namespace coop::net

namespace coop::cremator_fuel {

void Install(coop::net::Session* session);
// Settles the watches (resolved on the game thread); nothing else runs here.
void Tick();

// HOST: slot `slot`'s connect replay: every cremator's fuel, valve and nozzle, to it alone.
void SendJoinSnapshotForSlot(int slot);

void OnCrematorFuel(const coop::net::CrematorFuelPayload& p);  // CLIENT
// CLIENT: the rows held for a cremator this copy had not resolved are applied once it does. The cremator channel's own per-tick
// hook (Adapter::TickApply, interactable_channel.h Tick) calls it, beside the channel's retry of its deferred applies.
void TickHeld();

void OnDisconnect();

}  // namespace coop::cremator_fuel
