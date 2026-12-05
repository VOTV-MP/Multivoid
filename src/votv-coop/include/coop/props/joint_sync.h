// coop/props/joint_sync.h -- a weld, a strut and a glue point are the host's. Game thread.
// Each ties two props, and each was made on the machine of the player who made it, so the props stood tied there alone:
//   WELD  -- weld_C.weld (the welder, and the toolgun's weld tools) attaches prop A to prop B. A client's weld is taken
//            down where it ends and asked (WeldAsk); the host judges it per sender (alive, both props here, prop B
//            within reach) and welds. The host's own and every granted one go to all (WeldBorn) with the save key, and
//            every peer welds its copies. A joiner is sent every weld made this session.
//   STRUT -- the strut maker's release spawns a prop_gst_C between two ends and ties it there (`attach`). A client's
//            release is refused on its copy and asked (GstAsk); the host judges it (alive, the maker in the sender's
//            hand, the ends here, end B within reach) and makes the strut. The strut crosses as the host's prop, and
//            each tie goes to all (GstTie), a joiner every one, so every copy is tied as the host's.
//   GLUE  -- a glue bottle's tick leaves a gluePoint where its nozzle touches; two that meet tie their props. A client
//            refuses the bottle's own tick; the host's points on a prop go to all (GlueBorn), a joiner every one.
// No tool here spends anything (the welder, the strut maker and the bottle keep no charge), so a refused ask has nothing
// of the asker's to give back: its copy was never made.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct WeldAskPayload;
struct WeldBornPayload;
struct GstAskPayload;
struct GstTiePayload;
struct GlueBornPayload;
}  // namespace coop::net

namespace coop::joint_sync {

void Install(coop::net::Session* session);
void Tick();

// Every receive below takes the sender's slot; each checks it and every ranged field before it uses any.
void OnWeldAsk(int senderSlot, const coop::net::WeldAskPayload& p);
void OnWeldBorn(int senderSlot, const coop::net::WeldBornPayload& p);
void OnGstAsk(int senderSlot, const coop::net::GstAskPayload& p);
void OnGstTie(int senderSlot, const coop::net::GstTiePayload& p);
void OnGlueBorn(int senderSlot, const coop::net::GlueBornPayload& p);

// HOST: the joiner `slot`'s world is ready: every weld, strut tie and glue point on a prop made this session.
void SendJoinSnapshotForSlot(int slot);
// CLIENT: a prop copy was bound to `eid`: a weld, a tie or a glue point held for it is made now.
void OnBound(uint32_t eid, void* actor);

// Why the host refused a client's ask.
enum class Why : uint8_t {
    Dead,        // the sender is dead
    QueueFull,   // the sender's queue is full
    BadField,    // a field out of its range
    NoProp,      // a prop the ask names is not here
    OutOfReach,  // the place the ask acts at is out of the sender's reach
    NoPlace,     // the prop's place does not read, so its reach cannot be measured
    NoMaker,     // a strut's ask from a sender whose hand holds no strut maker
    NotMade,     // the game's own weld or spawn did not make it
    Count
};
const char* WhyName(Why w);

// The lane's counts this session, for the drill.
struct Counts {
    uint32_t welds = 0;         // welds made from a word (an ask on the host, a birth on a client) or sent
    uint32_t struts = 0;        // HOST: strut ties sent; CLIENT: struts tied as the host's
    uint32_t glues = 0;         // glue points sent (host) or made as the host's (client)
    uint32_t asked = 0;         // CLIENT: asks sent
    uint32_t refused = 0;       // HOST: asks refused, by every reason
    uint32_t tickRefused = 0;   // CLIENT: glue bottle ticks and strut `attach` calls refused on its copies
    uint32_t held = 0;          // CLIENT: births, ties and points held for a copy not here yet
    uint32_t queued = 0;        // HOST: asks waiting in the senders' queues
    uint32_t why[static_cast<int>(Why::Count)] = {};
};
Counts Read();

void OnDisconnect();

}  // namespace coop::joint_sync
