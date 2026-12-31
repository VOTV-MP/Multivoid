// coop/props/wire_sync_types.h -- the wire lane's public types (coop/props/wire_sync). A leaf: it uses no other file of the
// lane, so the lane's files share them without using each other.

#pragma once

#include <cstdint>

namespace coop::wire_sync {

// Why the host refused a client's ask.
enum class Why : uint8_t {
    Dead,        // the sender is dead
    QueueFull,   // the sender's queue is full
    BadField,    // a field out of its range
    NoEnd,       // a wire's end names nothing here
    NoWire,      // no wire under the key
    OutOfReach,  // the target is out of the sender's reach
    NoPlace,     // the target's place does not read, so its reach cannot be measured
    Outside,     // an end lies outside its actor's bounds: a part that stands differently on the two games can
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

}  // namespace coop::wire_sync
