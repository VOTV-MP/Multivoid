// coop/dev/bulk_drill_detail.h -- what the bulk drill's files share: the verdict, the markers, the legs' streams and the sink
// that judges what lands. Internal to the drill (src tree, not include/); see coop/dev/bulk_drill.h.

#pragma once

#include "coop/net/bulk/bulk_dev.h"
#include "coop/net/bulk/bulk_send.h"
#include "coop/net/bulk/bulk_types.h"

#include <cstddef>
#include <cstdint>

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::dev::bulk_drill_detail {

namespace B = coop::net::bulk;

inline constexpr const char* kVerdictTag = "bulk";
inline constexpr char kLifeDoneLine[] = "[BULK-DRILL] CLIENT LIFE 1 DONE";
// A wait that the other peer or the link never ends: INVALID only, never a verdict.
inline constexpr uint64_t kBoundMs = 240000;

// One stream of the drill, named once for both peers: what it is, how big, what its bytes are, and whether it may land.
// A stream is identified on the wire by its index in this list (the Begin's meta `leg`).
enum Leg : uint8_t {
    kS1B, kS56K, kS56K1, kS1MZ, kS1MX, kS24M,              // sizes; kS1MZ is zeros (it deflates), the rest xorshift
    kRefused,                                               // DevLow 32 MiB + 1: past its bound
    kDirection,                                             // the Save type, sent client to host
    kSecA, kSecB,                                           // a second Begin of DevHigh while kSecA is open
    kCancel, kAfter,                                        // a cancel at 50%, then the next stream
    kStale,                                                 // a cancel with one chunk after it
    kCorrupt,                                               // a flipped byte after the CRC
    kHostSkip, kHostAfter,                                  // the host's skipped id, then a 1 B stream
    kPrioLow, kPrioHigh,                                    // a low class stream, a high class one begun in its middle
    kDisc,                                                  // a stream held at 50% while the link closes
    kL2Mib,                                                 // life 2: a stream lands
    kCmalA, kCmalB,                                         // life 2: a client's skipped id, then a 1 B stream
    kLegCount
};

inline constexpr uint8_t kPatZero = 0;
inline constexpr uint8_t kPatXor = 1;

struct LegSpec {
    const char* name;
    uint8_t     type;     // the bulk type (kTypeDevHigh, kTypeDevLow or the Save's)
    uint32_t    bytes;
    uint8_t     pattern;  // kPatZero | kPatXor
    bool        lands;    // false: the receiver's Apply for it is a FAIL
};
const LegSpec& SpecOf(int leg);

// ---- bulk_drill.cpp: the verdict, the log, the markers ------------------------------------------------------------
bool IsHost();
char Who();
bool IsOver();
void Fail(const char* fmt, ...);
void Invalid(const char* fmt, ...);
void Pass(const char* fmt, ...);
void Note(const char* fmt, ...);
uint64_t NowMs();
// The markers: tokens only, one outstanding each way (a peer sends the next after the other answered the last).
inline constexpr uint32_t kTokHello = 0x1000;    // client -> host: | the life (1 or 2)
inline constexpr uint32_t kTokDone = 0x2000;     // client -> host: | the phase it finished
inline constexpr uint32_t kTokGo = 0x3000;       // host -> client: | the phase that starts
inline constexpr uint32_t kTokLifeEnd = 0x4000;  // host -> client: life 1 is over, say so for the rig
bool TakeToken(uint32_t& token);   // the marker received since the last call; false when none
void QueueToken(uint32_t token);   // sent from the next Tick, retried until the session takes it
void PumpToken(coop::net::Session& s, int toSlot);   // toSlot 0: to the host (a client)
bool TokenPending();

// ---- bulk_drill_legs.cpp: the streams the legs send ---------------------------------------------------------------
enum class Want : uint8_t { Done, Refused, Cancelled };
enum class Prog : uint8_t { Running, Ok, Over };  // Over: the drill's verdict (a FAIL, an INVALID, a PASS) is already said

struct Sent {
    bool             started = false;
    bool             ended = false;
    B::Handle        h;
    B::SendStatus    st;
};
void ResetSent();
const Sent& Of(int leg);
// Queues the leg's stream to `slot` with the dev `opts` the leg needs. False: INVALID said (no sender).
bool Start(int slot, int leg, B::SendOptions opts = {});
// Whether the leg's handle has reached its end, and whether the end is the wanted one (a FAIL is said when it is not).
Prog Judge(int leg, Want want, B::Reason why = B::Reason::Applied);
// A Done stream's wire size: deflated for the zeros, raw for the rest (a FAIL when it is not).
bool WireOk(int leg);
// The same legs one after the other: Start, Done, WireOk, the next. Running until all are Done.
Prog RunSequence(int slot, const uint8_t* legs, int count, int& at);

// A leg's bytes: zeros, or an xorshift32 stream seeded by the leg (sequential, so it is generated, not indexed).
class Pattern {
public:
    Pattern(uint8_t pattern, uint32_t leg) : xor_(pattern == kPatXor), x_(2463534242u + leg * 2654435761u) {}
    void Fill(uint8_t* out, size_t n) {
        for (size_t i = 0; i < n; ++i) {
            if (!xor_) {
                out[i] = 0;
                continue;
            }
            x_ ^= x_ << 13;
            x_ ^= x_ >> 17;
            x_ ^= x_ << 5;
            out[i] = static_cast<uint8_t>(x_ >> 8);
        }
    }

private:
    bool     xor_;
    uint32_t x_;
};

// ---- bulk_drill_sink.cpp: the Dev types and what lands ------------------------------------------------------------
void RegisterTypes();
uint32_t Applies(int leg);       // streams of the leg this peer's sink has applied
uint32_t AdmittedId(int leg);    // the id the sink's AdmitBegin last saw for the leg; 0 before any

// ---- the two halves ------------------------------------------------------------------------------------------------
void HostTick(coop::net::Session& s);
void HostLinkClosed();
void ClientTick(coop::net::Session& s);
void ClientReset();

}  // namespace coop::dev::bulk_drill_detail
