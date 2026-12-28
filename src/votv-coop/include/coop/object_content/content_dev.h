// coop/object_content/content_dev.h -- [dev] what the content drill (coop/dev/content_proof) reads of the object-content lane
// and what it breaks in it. Nothing here runs unless a drill or a red row asks for it.
//
// The OBSERVER is called on the game thread where the lane's own named events happen (a picture applied, a capture taken, a
// refusal, a strike, a stream handed to a peer, a pen-down granted or cancelled); it queues, never acts, and the bytes an event
// carries are valid only inside the call. The REDS are read once from their [dev] rows, each breaking ONE rule of the lane on the
// peer the row names, so the leg that judges that rule must FAIL. The TRIGGERS are the stimuli a drill cannot make through the
// game: a host's revision moved without a picture, a picture sent from a peer that holds no claim, a revision announced to a peer.

#pragma once

#include "coop/object_content/content_adapter.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

namespace coop::object_content::detail { struct Copy; }

namespace coop::object_content::dev {

enum class Seen : uint8_t {
    Applied,       // a picture was applied here. slot: the author's slot on the HOST (0 its own), -1 on a client. rev: its revision.
    Captured,      // this peer read its own board back to send it (bytes: the capture, before any red changes it).
    SendEnded,     // the send of this peer's picture ended. arg: 1 the host applied it.
    Refused,       // HOST: a client's picture was not applied. slot: its author. arg: a Refusal code below.
    Struck,        // HOST: a strike counted against slot. rev: its count now. arg: a Strike code below.
    Kicked,        // HOST: the third strike ended the client.
    StreamOut,     // HOST: a picture of the board was handed to slot's connection. rev: its revision. bytes: the picture sent.
    Owed,          // HOST: a joiner is owed the board at revision rev.
    Drained,       // HOST: slot's send set is empty and no stream of it is on its way.
    JoinCut,       // HOST: the world capture for a joining slot was taken.
    CopyEnded,     // CLIENT: a copy of the host's picture ended without applying (the gate it owed is settled).
    PenGranted,    // the whiteboard lane's pen-down on a board holds the claim (as this peer's table has it).
    PenCancelled,  // a pen-down was refused here. arg: kCancelHolder or kCancelGate; arg2: the holder.
    PenRan,        // a pen-down passed the lane's checks. arg2: the holder this peer's table names (0xFF none).
    PenForced,     // the lane ended its own stroke. arg: a Force code below; arg2: the host's refusal reason for a Lost.
    RowHeld,       // CLIENT: a claim row of the board was held back from the mirror (content_hold_claim_rows_ms).
    CopyHeld,      // CLIENT: the host's picture of the board was held back from its apply (content_hold_copy_ms).
    NoInk,         // this peer's write of an object read it back as its canvas opened: nothing was drawn, nothing is sent.
    Unsent,        // this peer's claim of a paper ended before its drawing was sent: the player was told it is not saved.
};

inline constexpr uint32_t kRefuseNotWriter = 1, kRefuseObject = 2, kRefuseDecode = 3;
inline constexpr uint32_t kStrikeMalformedMeta = 1, kStrikeUnknownKind = 2, kStrikeDirection = 3, kStrikeGrammar = 4,
                          kStrikeAllowList = 5, kStrikeDimensions = 6, kStrikeDecodeFailures = 7;
inline constexpr uint32_t kCancelHolder = 1, kCancelGate = 2;
inline constexpr uint32_t kForceBusy = 1, kForceLost = 2, kForceExpired = 3, kForceRequested = 4;

struct Event {
    Seen what;
    Kind kind = 0;
    Key key = 0;
    int slot = -1;
    uint32_t rev = 0;
    uint32_t arg = 0;
    uint32_t arg2 = 0;
    const uint8_t* bytes = nullptr;
    size_t len = 0;
    explicit Event(Seen w, Kind k = 0, Key ky = 0, int s = -1, uint32_t r = 0, uint32_t a = 0, uint32_t a2 = 0)
        : what(w), kind(k), key(ky), slot(s), rev(r), arg(a), arg2(a2) {}
};
using ObserverFn = void (*)(const Event&);
void SetObserver(ObserverFn fn);
// Called by the lane where an event happens. A null observer: nothing.
void Note(const Event& e);

// The reds, read once from their rows.
struct Reds {
    bool claimOff = false;        // CLIENT: a pen-down on a board another peer holds is not cancelled
    bool crossOff = false;        // CLIENT: the lane ignores the loss of a crossing claim
    bool holderOff = false;       // HOST: the writer rule is not asked
    bool capOff = false;          // HOST: the whiteboard class has no age cap
    bool onePerSlotOff = false;   // HOST: the whiteboard class has no cap of rows a peer holds
    bool reachOff = false;        // HOST: the whiteboard's reach judge says every client is within reach
    bool revOff = false;          // CLIENT: no pen-down waits for the host's copy
    bool gateOpenOff = false;     // CLIENT: a copy that ended without applying does not open the gate
    bool relayRaw = false;        // CLIENT: the picture sent has its image data in two chunks; HOST: the client's bytes are sent on
    bool joinOff = false;         // HOST: a joiner is announced its owed boards and sent none
    bool structureOff = false;    // HOST: the structure walk passes every picture
    bool strikeOff = false;       // HOST: three strikes do not end the client
    bool budgetOff = false;       // HOST: the lane's egress budget lets every picture through
    bool paperKindOff = false;    // ANY: the paper kind (2) is not registered on this peer
    bool newBirthOff = false;     // CLIENT: a paper made by a pencil is not told to the host
    bool newClaimEarly = false;   // ANY: a new paper is claimed and sent at once, and the host wants its target made
    bool newRecordSent = false;   // CLIENT: a new paper's save record goes with its birth
    uint32_t capSec = 0;          // HOST: the whiteboard class's age cap in seconds; 0 the product's
};
const Reds& Red();

// For the boot selftest: on the thread that holds one, Red() answers every red off, whatever the rows say, so a drill's red on a
// peer cannot fail the checks of the product's own rules. Other threads read the rows.
class NoRedsScope {
public:
    NoRedsScope();
    ~NoRedsScope();
    NoRedsScope(const NoRedsScope&) = delete;
    NoRedsScope& operator=(const NoRedsScope&) = delete;
};

// ---- holds ----

// CLIENT: two test-only holds that let a leg's race be made on a fast link, each off at 0 and read once from its row. Claim
// rows: a verdict row of a whiteboard key waits content_hold_claim_rows_ms before the claims base's mirror applies it (the
// claims base's dev gate, set here when the row is above 0). Copies: the host's picture waits content_hold_copy_ms before
// the sink applies it. Each hold and its release is logged by key, and the observer sees the hold (RowHeld, CopyHeld), so a
// leg can tell its hold was applied.
void InstallHolds();
// The sink hands over a copy it is about to apply: true when the hold took it (it lands later through the sink's own apply).
bool HoldCopy(const detail::Copy& c);
// Each client tick: the copies whose hold is over land.
void TickHeldCopies(uint64_t nowMs);
// A world change drops what is held.
void ClearHeldCopies();

// ---- triggers ----

// This peer sends `bytes` as the picture of the object `key` of `kind` to `slot` (0 the host), the meta carrying `metaRev`, the
// way the lane's own sender does and with no claim, no capture and no judgement of its own. `onEnd(true)` when the receiver
// applied it, `onEnd(false, reason)` for any other end, `reason` the bulk transfer's own number for it (0 when applied). False
// when no sender is up. Raw by design: the host's announce of the revision
// that the lane's own sender adds is not sent (a drill that needs it calls HostAnnounce).
bool SendRaw(int slot, Kind kind, Key key, uint32_t metaRev, std::vector<uint8_t> bytes, std::function<void(bool, uint8_t)> onEnd);
// HOST: tell `slot` the host's revision of the object is `rev` (a free that ends no row), as it does a joiner. False for a kind
// with no claim key.
bool HostAnnounce(int slot, Kind kind, Key key, uint32_t rev);
// HOST: the object's revision moves as if a picture had been applied, and its fan-out to every ready peer is owed. 0 for a kind
// with no claim key.
uint32_t ForceBump(Kind kind, Key key);
// A PNG with its first image-data chunk cut into two; the bytes unchanged when it has none.
std::vector<uint8_t> SplitIdat(const std::vector<uint8_t>& png);

}  // namespace coop::object_content::dev
