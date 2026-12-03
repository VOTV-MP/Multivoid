// coop/net/bulk/bulk_dev.h -- [dev] what the bulk drill (coop/dev/bulk_drill) breaks in the transfer and what it reads back.
//
// DevReds are the drill's red arms: each breaks ONE rule of the transfer on the side that owns it, so the leg that judges
// that rule must FAIL. The session sets them from their [dev] rows only while the row `bulk_drill` is set, before the
// transfer runs; nothing else reads them.
// DevEvents count the module's named log lines where it says them (a stale chunk, a class switch, a closed connection, a
// host's malformed stream the client stays through, a client the host ended, a host the client left), so a drill ends a
// leg on the event itself instead of reading the log. They are counted whatever the rows, never reset, and read by the
// drill against a baseline it takes at the leg's start.

#pragma once

#include <atomic>
#include <cstdint>

namespace coop::net::bulk {

struct DevReds {
    bool boundOff = false;            // the receiver lets a stream past its type's maxBytes or maxRawBytes through
    bool crcSkip = false;             // the receiver does not compare a stream's CRC
    bool priorityOff = false;         // the sender hands its streams over oldest first, not by class
    bool disconnectKeep = false;      // the sender keeps a closed connection's streams and ends none
    bool hostMalformedLeave = false;  // a client takes a host's malformed stream as the host takes a client's: it leaves
    bool malformedTolerate = false;   // the host takes a client's malformed stream as a client takes the host's: it stays
};

struct DevEvents {
    std::atomic<uint32_t> staleChunks{0};         // the stale-chunk line, said only while the drill's row logs it
    std::atomic<uint32_t> lastStaleId{0};         // the stream id that line named
    std::atomic<uint32_t> classSwitches{0};       // the class-switch line
    std::atomic<int32_t>  lastSwitchFrom{-1};     // the class it left
    std::atomic<int32_t>  lastSwitchTo{-1};       // the class it went to
    std::atomic<uint32_t> connClosed{0};          // the sender's closed-connection line
    std::atomic<int32_t>  lastClosedStreams{-1};  // the number of streams that line counted
    std::atomic<uint32_t> hostStayed{0};          // the receiver's line that a host's malformed stream ended and it stays
    std::atomic<uint32_t> clientEnded{0};         // the host ended a client (a malformed transfer MV-H37, or a flood MV-H32)
    std::atomic<uint8_t>  lastClientEnd{0};       // the EndReason of that end, stored before clientEnded counts it
    std::atomic<uint32_t> hostLeft{0};            // the client left the host over a malformed stream (the red)
};

inline DevEvents& Events() {
    static DevEvents events;
    return events;
}

}  // namespace coop::net::bulk
