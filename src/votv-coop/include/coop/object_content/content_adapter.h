// coop/object_content/content_adapter.h -- what a KIND of object content is to the lane: one adapter per kind (a
// whiteboard's picture, a paper's, a printed photo, a bay window; later a clip), registered once from the kind's own
// Install. The lane (content_sink, content_state, content_join, content_send) knows no object and no image: it holds a
// stream to the adapter's bound, has the adapter walk the bytes, asks the adapter who may write, resolves the object
// through the adapter and has the adapter capture and apply. A kind is the file under kinds/ that fills this struct.
//
// THREADS are part of each member's contract, because the lane's three threads reach a kind: the net thread admits a
// stream, the bulk worker walks its bytes, and the game thread does everything that touches an object.

#pragma once

#include "coop/net/bulk/bulk_types.h"

#include <cstddef>
#include <cstdint>

namespace coop::object_content {

using Kind = uint16_t;   // the meta's kind number
using Key = uint64_t;    // the meta's object key: the wire form of the object's prop key

inline constexpr int kMaxKinds = 8;

// The most a picture may be on the wire whatever its object's own bound, in either direction: the lane's hard ceiling.
inline constexpr uint32_t kCeilingBytes = 2u << 20;

// What the game thread publishes about an object while it exists, for the threads that may not read the engine: its
// resolution, and the most bytes a picture of it may be on the wire (a kind derives that from the resolution, the
// derivation beside the kind's constant). A width and height of 0 is a size this peer does not know: a client's copy of
// the host's picture of an object it has not published yet, admitted under the hard ceiling (kCeilingBytes); the walk then
// checks the structure and not the size.
struct ObjectFacts {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t boundBytes = 0;
};

// How a structure walk ended. Ok is the only success. Grammar: the bytes are not the layout at all. AllowList: a
// well-formed piece the kind's layout does not allow (a chunk or segment the game's encoder never writes). Dimensions:
// the picture's own size is not the object's.
enum class FormatResult : uint8_t { Ok, Grammar, AllowList, Dimensions };

// How an adapter's Apply ended. Refused: this copy cannot go on this object now (its type or size is not the object's)
// and the object is untouched. DecodeFailed: the engine's decoder rejected bytes the walk passed.
enum class ApplyOutcome : uint8_t { Applied, Refused, DecodeFailed };

// What a kind's apply is handed.
struct Landing {
    const uint8_t* bytes = nullptr;
    size_t         len = 0;
    uint32_t       rev = 0;   // the revision the host sent the picture at (a client's copy of the host's picture; 0 on the host)
};

// A kind's own words to its game-side state, all optional.
struct Hooks {
    // Game thread: the picture this peer sent for `key` reached its end. `applied` is the host's verdict (the host's own
    // picture, applied where it was drawn, is applied). The kind drops what it held for the send.
    void (*onSendEnd)(Key key, bool applied) = nullptr;
    // Game thread: a WRITE's capture of `key` (this peer's own drawing, not a fan-out's) came back. True: `bytes` is the object as
    // its canvas opened, so nothing was drawn and nothing is sent; the write ends applied with no stream and no revision.
    bool (*unchangedSinceOpen)(Key key, const coop::net::bulk::Bytes& bytes) = nullptr;
    // Game thread: a write of `key` is due. True: it stays armed (its claim has no answer yet, and the host refuses a picture of a
    // peer that holds none); the kind's own bound ends one that waits too long.
    bool (*writeWaits)(Key key) = nullptr;
};

struct Adapter {
    Kind        kind = 0;
    const char* name = "";       // a static string, for logs
    uint8_t     directions = 0;  // coop::net::bulk::kHostToClient | kClientToHost

    // ---- any thread, from a snapshot the game thread publishes (a net or worker thread reads these) ----
    // The facts of the object `key` names; false for an object this peer has none of.
    bool (*facts)(Key key, ObjectFacts& out) = nullptr;
    // Whether `slot` could have reached the object, by the host's published view of that player; null = always.
    bool (*reaches)(int slot, Key key) = nullptr;
    // The structure walk of a picture's bytes (the worker, on every role; on a client a crash guard).
    FormatResult (*format)(const uint8_t* bytes, size_t len, const ObjectFacts& facts) = nullptr;

    // ---- game thread ----
    // The live object, or null.
    void* (*resolve)(Key key) = nullptr;
    // The writer rule, asked on the host: may `slot` write this object now (a claim holder); null = anyone.
    bool (*mayWrite)(Key key, int slot) = nullptr;
    // The host's judgement of an object against the facts the stream was admitted under: its type and its resolution
    // are still those; null = nothing more to judge.
    bool (*judge)(void* obj, const ObjectFacts& admitted) = nullptr;
    // Whether the object's class is `cls`: a birth of it may let a parked copy apply; null = never parks for a birth.
    bool (*ownsClass)(void* cls) = nullptr;
    // Whether a local canvas is open on the object: a copy never opens another while one is (a nested canvas breaks the board); null = no.
    bool (*canvasOpen)(void* obj) = nullptr;
    // The object's picture as the game's own encoder writes it (the LowEntry encode of its render target); false: none.
    bool (*capture)(void* obj, coop::net::bulk::Bytes& out) = nullptr;
    // Whether the object cannot be captured now (a canvas open on it, a signal playing): the lane asks again on a later tick and the entry stays
    // in the peer's send set. Null = never busy.
    bool (*captureBusy)(void* obj) = nullptr;
    // A kind that numbers its own stream of changes (the bay window's draws): the stream position, read on the same step as the capture, is the
    // picture's revision on the wire, and the picture is read fresh at every send, never served from the lane's cache. Null = the lane's own.
    uint32_t (*streamRev)(Key key) = nullptr;
    // Decodes the bytes and draws them into the object, inside the ProcessEvent firewall.
    ApplyOutcome (*apply)(void* obj, const Landing& in) = nullptr;
    // True for a kind whose apply makes a texture of the picture it decodes: the drain lands one such picture a tick.
    bool heavyApply = false;
    // The claims base's key string of the object, and back: the lane asks the claim table, and announces to joiners,
    // by that string. parseClaimKey false for a key that is not this kind's. Both or neither: a kind with no claim key
    // (a photo, a window) is streamed with no announce and applied on receipt.
    bool (*claimKeyOf)(Key key, wchar_t* out, size_t cap) = nullptr;
    bool (*parseClaimKey)(const wchar_t* claimKey, Key& key) = nullptr;

    Hooks hooks;
};

// Whether the host's picture of this kind is announced to a peer, which waits for the announce before it applies: only a
// kind with a claim key has one to announce by.
inline bool Announces(const Adapter& a) { return a.claimKeyOf != nullptr; }

// The registered adapters. Written at boot (each kind's Install), read from the net thread, the worker and the game
// thread: an entry is published with a release store once filled and never changes after.
// False when the adapter is invalid (kind out of range or taken, a required member missing).
bool Register(const Adapter& adapter);
// Null when the kind has none. Any thread.
const Adapter* Find(Kind kind);
// The adapter whose parseClaimKey accepts `claimKey`, with the object key it names; null when none does. Game thread.
const Adapter* ForClaimKey(const wchar_t* claimKey, Key& key);
// The registered adapters, in registration order. Game thread.
int Count();
const Adapter* At(int index);

const char* FormatName(FormatResult r);

}  // namespace coop::object_content
