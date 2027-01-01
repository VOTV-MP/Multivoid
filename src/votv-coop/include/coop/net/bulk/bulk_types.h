// coop/net/bulk/bulk_types.h -- what a customer of the bulk transfer registers and what the transfer hands it
// back. A TYPE (the world save, a picture, a drill's stream) is one TypeSpec: its bounds, its directions, whether
// it deflates, whether it may arrive before the world is up, its priority on the link, and its SINK, the four
// calls through which the receiver gives the type a stream. Customers register from their own Install into the
// process's registry; the receiver and the sender read it by the type byte of the wire.
//
// The sink's contract, for every Begin that passes the id check and names a registered type: exactly ONE of
// Apply or Aborted runs for it, whatever happens (a refusal at the Begin, a cancel either way, a drop, a stale
// result, a disconnect, a session stop, a failed Apply step; an Apply that throws is followed by Aborted). Two
// stated exceptions, neither a stream of the type: a Begin refused for its DIRECTION reaches no sink, and a HOST's
// Begin that meets a full outbox (a flood while the game thread is busy) is dropped, counted, before any sink.

#pragma once

#include "coop/net/bulk/bulk_wire.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace coop::net::bulk {

using TypeId = uint8_t;
// The registry is a fixed array indexed by the wire's type byte: a byte at or past this is unregistered.
inline constexpr size_t kMaxTypes = 16;

using Bytes = std::vector<uint8_t>;
using BytesPtr = std::shared_ptr<const Bytes>;

// TypeSpec::directions, a bit set: which way a stream of the type may flow.
inline constexpr uint8_t kHostToClient = 1;
inline constexpr uint8_t kClientToHost = 2;

// The far end of a connection, as the session knows it. `fromClient` is true on the host (the peer is a seated
// client) and false on a client (the peer is the host): it picks the receiver's budget, its flood bucket and its
// malformed-stream policy (bounds apply to clients only; a host's bad stream never ends the client).
struct Peer {
    uint32_t connection = 0;  // the transport's handle; 0 is none
    int      slot = -1;
    bool     fromClient = false;
};

// One stream, as every sink call names it. `totalBytes` and `rawBytes` are the Begin's own announcement (the bytes the
// chunks carry, and the bytes after inflate; equal for a type that never deflates), so a sink holds the stream to its own
// bound in AdmitBegin, before a byte of it is received.
struct StreamRef {
    int      slot = -1;
    uint32_t connection = 0;
    uint32_t id = 0;
    TypeId   type = 0;
    uint8_t  meta[kMetaBytes] = {};
    uint32_t totalBytes = 0;
    uint32_t rawBytes = 0;
};

// What the sink's Validate made of the raw bytes, on the worker: `ok` false is a refusal (the stream ends
// sink-refused); `data` is the sink's own product (the Save's parsed sidecar and staged file), handed back to
// Apply, or to Aborted when the stream ends after Validate.
struct Result {
    bool                  ok = false;
    std::shared_ptr<void> data;
    // The Apply builds an engine object of a decoded picture (a texture and its resource update): the receiver's drain lets one
    // such apply run per game-thread tick and keeps the rest queued, in order.
    bool                  heavyApply = false;
};

// kAdmitted: the value AdmitBegin returns when the stream may start; any other Reason refuses it.
inline constexpr Reason kAdmitted = Reason::Applied;

class Sink {
public:
    virtual ~Sink() = default;
    // Net thread, no engine object, and it must not call back into the bulk transfer: it runs under the receiver's
    // table lock. It may latch its type's own state (the Save's "one per arm"); the type releases that latch itself
    // (the Save's is released when the next join arms it).
    virtual Reason AdmitBegin(const StreamRef& ref) = 0;
    // Worker thread, no game state. The whole raw stream, inflated and CRC-checked.
    virtual Result Validate(const StreamRef& ref, const Bytes& raw) = 0;
    // Game thread. False is a failed step: the stream ends sink-refused and Aborted is NOT called after it, so Apply
    // cleans up after itself on that path.
    virtual bool Apply(const StreamRef& ref, Result& result) = 0;
    // Game thread. `finished` is the product of a Validate that completed before the stream ended, else null, so a
    // type that staged a file in Validate deletes it here.
    virtual void Aborted(const StreamRef& ref, Reason why, Result* finished) = 0;
};

struct TypeSpec {
    TypeId   type = 0;
    uint32_t maxBytes = 0;      // the bytes on the wire
    uint32_t maxRawBytes = 0;   // the bytes after inflate: the bomb bound
    bool     allowDeflate = false;
    uint8_t  directions = 0;    // kHostToClient | kClientToHost
    bool     emptyAllowed = false;
    bool     preWorld = false;  // may be received and sent before the world is up, and ignores world changes
    uint8_t  priority = 0;      // between our queued chunks and worker jobs; lower goes first
    Sink*    sink = nullptr;    // not owned; outlives the registry entry

    bool SameAs(const TypeSpec& o) const;
};

// The registered types. Written at boot (the customers' Install), read from the net thread, the worker and the
// game thread: an entry is published with a release store once filled and never changes after.
class TypeRegistry {
public:
    // False when the spec is invalid (type out of range, no sink, no direction) or `spec.type` is already
    // registered with a DIFFERENT spec. Registering the same spec again is true and changes nothing.
    bool Register(const TypeSpec& spec);
    // Null when the type is unregistered. Any thread.
    const TypeSpec* Find(TypeId type) const;

private:
    struct Slot {
        std::atomic<bool> set{false};
        TypeSpec          spec;
    };
    Slot slots_[kMaxTypes];
};

// The process's registry, and the call each customer's Install makes.
TypeRegistry& Types();
bool RegisterType(const TypeSpec& spec);

// A malformed stream or a flood from a CLIENT peer: the session ends that client (the callback every module takes,
// so none of them depends on the session). Called with no bulk lock held.
enum class Violation : uint8_t { Malformed, Flood };
using ViolationFn = std::function<void(const Peer&, Violation, const char* what)>;

// A static name for a reason, for logs and the refusal tally.
const char* ReasonName(Reason r);

}  // namespace coop::net::bulk
