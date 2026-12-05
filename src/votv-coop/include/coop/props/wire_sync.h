// coop/props/wire_sync.h -- a wire, its circuit and its parts are the host's. Game thread.
// A wire (wire_C, an actor_save keyed actor, not a prop) is drawn with the wire tool between two props, a building
// piece or another wire's end; its circuit is a pulse a frame through the wires' `pass` and the parts' `wirePass`.
//   WIRES   -- the host makes every wire: a client's drawing is taken down where it ends and asked (WireAsk), the host's
//              own and every granted one go to all as WireBorn with the save key, and a client's cut is refused on its
//              copy and asked (WireCut). A joiner gets every wire made and cut this session at its world-ready.
//   CIRCUIT -- only the host's runs: a client refuses every wire's `pass` and every part's `wirePass` but this lane's,
//              and its sparks, held sparks, button presses and switch flips are asked of the host (WirePulse). The
//              host judges each ask per sender (alive, the target and its reach, the spark in the hand) and runs it.
//   SWITCH  -- a wire switch's `active` is the host's: its flip goes to every peer (WireSwitchState), a refused ask is
//              answered with the host's state, and a joiner gets every switch at its world-ready.
//   PARTS   -- the host sends the parts its circuits turn on and off (WirePower); a client shows a light, pixel, buzzer,
//              laser, beam, piston or motor by running its `wirePass` while it is on, and a jet's or turbine's flame and
//              sound. A beam's teleport of a client's body is that client's TeleportClient order. A wire gun's shots are
//              world-actor mirrors (coop/creatures/npc_world_enum's spawn catch). A magnet and a gripper are the host's.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct WireAskPayload;
struct WireBornPayload;
struct WireCutPayload;
struct WirePulsePayload;
struct WirePowerPayload;
struct PropSwitchPayload;
}  // namespace coop::net

namespace coop::wire_sync {

void Install(coop::net::Session* session);
void Tick();

// Every receive below takes the sender's slot; each checks it and every ranged field before it uses any.
void OnAsk(int senderSlot, const coop::net::WireAskPayload& p);
void OnBorn(int senderSlot, const coop::net::WireBornPayload& p);
void OnCut(int senderSlot, const coop::net::WireCutPayload& p);
void OnPulse(int senderSlot, const coop::net::WirePulsePayload& p);
void OnPower(int senderSlot, const coop::net::WirePowerPayload& p);
void OnSwitchState(int senderSlot, const coop::net::PropSwitchPayload& p);

// HOST: the joiner `slot`'s world is ready: the wires cut and made this session, the parts on and every wire switch.
void SendJoinSnapshotForSlot(int slot);
// CLIENT: a prop copy was bound to `eid`: a wire, a switch state or a part's look held for it is taken now.
void OnBound(uint32_t eid, void* actor);

// Why the host refused a client's ask.
enum class Why : uint8_t {
    Dead,        // the sender is dead
    QueueFull,   // the sender's queue is full
    BadField,    // a field out of its range
    NoEnd,       // a wire's end names nothing here
    NoWire,      // no wire under the key
    NoTarget,    // the target does not resolve, or is no part
    WrongKind,   // the target is not the kind the ask names (a button, a switch)
    OutOfReach,  // the target is out of the sender's reach
    NoPlace,     // the target's place does not read, so its reach cannot be measured
    NoSpark,     // a spark's ask from a sender whose hand holds none
    NotMade,     // the wire's own attach took it down
    NotRun,      // the switch's own body left it as it was
    Count
};
const char* WhyName(Why w);

// The lane's counts this session, for the drill.
struct Counts {
    uint32_t made = 0;          // wires made from a word (an ask on the host, a birth on a client)
    uint32_t cuts = 0;          // cuts done
    uint32_t pulses = 0;        // HOST: sparks, holds, presses and flips run for a client
    uint32_t partsOn = 0;       // parts this peer turned on
    uint32_t passRefused = 0;   // CLIENT: `pass` or `wirePass` calls refused on its copies
    uint32_t asked = 0;         // CLIENT: asks sent
    uint32_t refused = 0;       // HOST: asks refused, by every reason
    uint32_t answered = 0;      // HOST: a refused ask answered with the host's state
    uint32_t flips = 0;         // HOST: switch flips sent; CLIENT: switch states taken
    uint32_t held = 0;          // CLIENT: births and states held for a copy not here yet
    uint32_t queued = 0;        // HOST: asks waiting in the senders' queues
    uint32_t tpSeen = 0;        // HOST: a beam's teleport of a client's body, once a second
    uint32_t tpOrdered = 0;     // HOST: those sent to the client as its TeleportClient order
    uint64_t ticks = 0;         // the lane's ticks (a client's replay runs once a tick)
    uint32_t why[static_cast<int>(Why::Count)] = {};
};
Counts Read();
// Whether this peer shows the part `eid` on: a client, the host's word; the host, its edge sent on.
bool PartShown(uint32_t eid);
// A wire switch's `active` on this copy; false when it does not read.
bool SwitchActive(void* sw, bool& on);

void OnDisconnect();

}  // namespace coop::wire_sync
