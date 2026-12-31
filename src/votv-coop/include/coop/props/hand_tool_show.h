// coop/props/hand_tool_show.h -- what a held tool does is seen by every player.
//
// A tool in a player's hand runs its own verbs on that player's machine alone; every other peer holds a display mirror of it
// (coop/player/hand_item) that runs none. This lane says the tool's STATE (a flamethrower burning, an arir gun open) or a CUE
// (one crank of a crank flashlight, one shot of the gun) and shows it on each peer's mirror of that hand. The holder's own
// verbs are watched, and its hold change: an arir gun taken out open is open. A copy's gun is opened and closed by these words
// alone: a write of the hand's record into it keeps its own (KeepShown). A client's word goes to the host, which takes it
// only when that slot's hand holds the tool's class, within a per-slot budget (an off is always taken), and sends it on
// with the slot filled in. A mirror casts nothing of its
// own: the flame's effect and sound are set active without the tick that runs fireRay, so the holder's ignites stay the fire
// lane's (coop/props/prop_act_fire_ask). An arir beam's hits run on the host alone: a client cancels every beam's begin play
// and draws its look, and a loose gun's hard hit fires on the host, which names the gun by element id; a gun a client threw
// or syncs hits on that client, which asks the host to fire it. hand_item builds a
// mirror in its own tick and announces none, so while a state is lit Tick compares the slot's mirror and shows the state on
// a new one. A joiner is sent every lit state at its world-ready; a cue is a moment. Game thread.
#pragma once

#include "ue_wrap/actors/save_record.h"  // RecordField

#include <cstdint>
#include <vector>

namespace coop::net {
class Session;
struct HandToolShowPayload;
}  // namespace coop::net

namespace coop::hand_tool_show {

// Keep the session and register the watches on the tools' verbs and on this player's hold change. Idempotent.
void Install(coop::net::Session* session);

// A lit state is shown on a mirror built since, looked for each frame because nothing announces a hand copy's birth on a
// client; the host closes its window of refusals. A peer with no state lit pays one compare a slot.
void Tick();

// The fields of the copy `mirror`'s record that this lane sets, added to `keep`: an arir gun's `opened`. The record lane
// keeps the copy's own value there, since a hand's record says what the gun was when it was read. Game thread.
void KeepShown(void* mirror, std::vector<ue_wrap::save_record::RecordField>& keep);

// A state or a cue, checked for role and length by the dispatch: the HOST's from the client in `senderSlot`, a CLIENT's from
// the host with the holder's slot in it.
void OnWire(const coop::net::HandToolShowPayload& p, int senderSlot);

// HOST, at a joiner's world-ready edge: every lit state, to that slot.
void OnPeerWorldReady(int slot);

// A peer left: its state ends here and, on the host, is said off to everyone.
void OnPeerLeft(int slot);

// Session end: the other players' states and the counters go. This player's own state stays: its hand is lit or not whatever
// the session did.
void OnDisconnect();

// What this peer did, for the drill: the words it sent, the states and cues it put on a mirror, the loose guns a host fired
// on a client's ask, and the words it refused.
struct Counts {
    uint32_t sent = 0, shown = 0, cues = 0, asked = 0, refused = 0;
};
Counts GetCounts();
// Whether `tool`'s state is lit for `slot`'s hand, as this peer was told.
bool Lit(uint8_t slot, uint8_t tool);

}  // namespace coop::hand_tool_show
