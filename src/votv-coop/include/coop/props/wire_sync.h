// coop/props/wire_sync.h -- a wire is the host's. Game thread.
// A wire (wire_C, an actor_save keyed actor, not a prop) is drawn with the wire tool between two props, a building
// piece or another wire's end. The host makes every wire: a client's drawing is taken down where it ends and asked
// (WireAsk), the host's own and every granted one go to all as WireBorn with the save key, and a client's cut is refused
// on its copy and asked (WireCut). The host judges each ask per sender: alive, the wire or the ends here, the reach, and
// for a draw the wire tool in the sender's hand (a cut is anyone's). A joiner gets every wire drawn in the host's world
// and every cut of this session at its world-ready. The circuit a wire carries still runs on each machine by itself.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct WireAskPayload;
struct WireBornPayload;
struct WireCutPayload;
}  // namespace coop::net

namespace coop::wire_sync {

void Install(coop::net::Session* session);
void Tick();  // HOST: the waiting asks served

// Every receive below takes the sender's slot; each checks it and every ranged field before it uses any.
void OnAsk(int senderSlot, const coop::net::WireAskPayload& p);
void OnBorn(int senderSlot, const coop::net::WireBornPayload& p);
void OnCut(int senderSlot, const coop::net::WireCutPayload& p);

// HOST: the joiner `slot`'s world is ready: the keys cut this session, and every wire that stands.
void SendJoinSnapshotForSlot(int slot);

// Why the host refused a client's ask.
enum class Why : uint8_t {
    Dead,        // the sender is dead
    QueueFull,   // the sender's queue is full
    BadField,    // a field out of its range
    NoEnd,       // a wire's end names nothing here
    NoWire,      // no wire under the key
    OutOfReach,  // the target is out of the sender's reach
    NoPlace,     // the target's place does not read, so its reach cannot be measured
    NotMade,     // the wire's own attach took it down
    NoTool,      // a draw, and the sender's hand holds no wire tool and held none within the window
    Count
};
const char* WhyName(Why w);

// The lane's counts this session.
struct Counts {
    uint32_t made = 0;     // wires made from a word (an ask on the host, a birth on a client) or drawn by the host
    uint32_t cuts = 0;     // cuts done
    uint32_t asked = 0;    // CLIENT: asks sent
    uint32_t refused = 0;  // HOST: asks refused, by every reason
    uint32_t why[static_cast<int>(Why::Count)] = {};
};
Counts Read();

void OnDisconnect();

}  // namespace coop::wire_sync
