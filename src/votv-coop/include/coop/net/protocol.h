// coop/net/protocol.h -- the wire format.
//
// Sits above the transport and below the session: packed little-endian POD structs and their
// (de)serialisation, nothing about sockets and nothing about the engine. Both peers are x86-64
// Windows, so structs go raw; the magic and the protocol version guard a mismatch.
//
// Rules of the file. The build number (build_number.h) bumps on every change a peer would parse
// differently and on every release; it lives apart, since this header reaches most of the mod.
// A retired wire value is never reused. Every reliable payload fits one datagram
// (kMaxReliablePayload) unless the session diverts the kind to the bulk receiver. The
// direction, the trust and the late-join answer of each kind are stated at the kind; which lane
// it rides, whether the host relays a client's copy and whether it may be sent before the
// joiner's world exists are the tables in session_lanes.h. The subsystem pages under docs/
// carry the why.

#pragma once

#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "coop/player/slot_count.h"  // kMaxPeers: the length of the per-slot acknowledgement arrays

namespace coop::net {

// Magic guard: rejects a stray datagram that hits our port. The spelling is "VMTP".
inline constexpr uint32_t kMagic = 0x564D5450u;

// This file is past the 1500-line hard cap and stays there: it is the single-feature exception the
// rule names. One wire format, whose enum, payload structs and static_asserts are read together;
// splitting it would put a kind's number in one file and its bytes in another.

// Default LAN port (overridable via multivoid.ini "net.port=").
inline constexpr uint16_t kDefaultPort = 47621;

// What the direct-connect box starts with. It must name kDefaultPort: a prefilled address is the
// only port most players ever see, and replacing the address while keeping the port is the natural
// edit, so the static_assert couples the string to the constant.
inline constexpr const char* kDefaultDirectAddr = "127.0.0.1:47621";
static_assert(kDefaultPort == 47621,
              "kDefaultDirectAddr spells kDefaultPort out -- update both, or the "
              "direct-connect box teaches a port nothing listens on");

// The official master server, the "Public" slot (coop/net/master_slots.h). There is ONE: a
// player far from it uses a master of their own (net.master_custom), Join by IP or a VPN LAN.
// A public connection endpoint, not a secret: the master hands out its own signaling token and
// TURN credentials, never compiled in. The URL grammar is schemeless = secure: a bare host:port
// means TLS, and only an explicit http:// opts a self-hoster down to cleartext. The root domain is
// proxied and must never be used here; the proxy does not pass custom ports. Every earlier release
// pins this same address, so old and new builds meet on it.
inline constexpr const char* kOfficialMaster = "master.multivoid.dev:10443";

// The signaling relay's port on a master's host (server/src/bin/signaling.rs's default). A lobby's
// rendezvous comes from its master's answer; only a P2P session dialled with no master reads this.
inline constexpr uint16_t kSignalingPort = 10000;

// Where a person fetches a newer build: one constant for every update-available surface.
inline constexpr const char* kReleasesUrl = "github.com/VOTV-MP/Multivoid/releases";

// Datagram types. The pose kinds are unreliable and newest-wins by header seq; Reliable wraps a
// ReliableKind. The values are stable and a retired value is never reused.
enum class MsgType : uint8_t {
    // A player's pose; unreliable, newest wins. PosePacket.
    PoseSnapshot = 2,

    // An ordered, delivered message wrapping a ReliableKind payload.
    Reliable = 4,

    // A held prop's world transform; unreliable, per frame while held. PropPosePacket.
    PropPose = 8,

    // A ragdolling player's pelvis transform and velocity; unreliable, per frame while
    // ragdolled. RagdollPosePacket.
    RagdollPose = 16,

    // Host to all: a batch of character poses keyed by element id; unreliable, newest wins.
    // EntityPoseBatchHeader plus N EntityPoseSnapshot.
    EntityPose = 32,

    // Host to all: a batch of world-actor transforms with full rotation (ships bank and roll).
    // EntityPoseBatchHeader plus N WorldActorPoseSnapshot.
    WorldActorPose = 33,

    // Host to all, host-originated so the grabbing or sweeping client sees its own clump move:
    // carried, thrown and swept trash clumps keyed by eid, gated by the carry generation.
    // EntityPoseBatchHeader plus N TrashClumpPoseSnapshot.
    TrashCarryPose = 34,

    // The held hand item's view-relative transform; unreliable while holding. HandPosePacket.
    HandPose = 35,

    // The desk's live cursor; unreliable while the desk is claimed and the cursor moves.
    // DeskCursorPosePacket.
    DeskCursorPose = 36,

    // Host to all: the world clock, newest wins, each time it has moved half a game minute and at
    // least twice a second. ClockPosePacket.
    ClockPose = 37,

    // Host to all: the desk download simulation's outputs, about 10 Hz, with the needle's crossing count, canDL and
    // the download's identity, which order the host's edges with the outputs. DeskSimPosePacket.
    DeskSimPose = 38,

    // Host to all: moving dish rows at 4 Hz, then a settle tail. DishPosePacket.
    DishPose = 39,

    // Host to all: the wall unit's reel accruals at 1 Hz while a slot is occupied. ReelPosePacket.
    ReelPose = 40,

    // Host to all: props in motion under something other than a hand -- a hook's constraint, a
    // body still sliding after the hook let go -- keyed by key and eid, ctx carrying the claim
    // generation; an entry for a prop that moved since its last one, or a still one's again each second. EntityPoseBatchHeader
    // plus N PropDriveRow; PropDriveEnd closes each eid's stream. A client that syncs a prop its
    // interaction moves (PropSyncClaim) sends the same batch to the host alone, which judges every
    // row by the sender, the eid's row and its generation before it relays one.
    PropDrivePose = 41,

    // Host to all: the state of one running 3D print, about ten times a second while it runs, one datagram per printer
    // (no cap on how many run): its element id, job and sample number, the reveal, the height, the head and the mover. A
    // receiver keeps the newest row per printer. PrinterProgressPacket.
    PrinterProgress = 42,

    // RPG flight transforms and the hand-held laser point, batched by shooter. RpgPosePacket.
    RpgPose = 43,

    // One 20 ms Opus frame: a stream, not a state. The receiver queues every arrival per sender
    // and the payload's own seq orders the jitter buffer, so the newest-wins drop of the pose kinds
    // does not apply. The host relays it to every other ready slot. VoiceFramePayload.
    VoiceFrame = 64,
};

// The value space of ReliableKind that a per-kind table sizes for: every kind is below it (reliablekind_gate holds
// it), and a received kind at or past it is counted nowhere.
inline constexpr size_t kReliableKindSpace = 1024;

// Payload kinds carried inside a Reliable message. A retired value is never reused: 16, 17, 21,
// 22, 24, 26, 29, 43, 44, 46, 69, 71, 106, 138, 188, 306, 307, 308, 309, 317 and 318 stay unassigned; 32 and 128 are reserved. Two bytes on the wire
// (ReliableHeader::kind), so a kind may take any value below kReliableKindSpace. The first kind at or past 256
// ships with a kProtocolVersion bump: an older build reads only the low byte.
enum class ReliableKind : uint16_t {
    // Each peer to the other, once after admission: the sender's Player element id, then the nick,
    // the skin record, the display flags, the nick colour, the game target, the build claim's hash (the
    // build's SHA-256, 32 bytes; a signed build's signature goes ahead of the Join, in
    // BuildSignature) and the game build the sender runs (coop/game_build's key), parsed field by
    // field. The receiver compares the game target, then the game build, with its own and refuses
    // the connection on a mismatch, before any identity side effect; a host then judges the build
    // claim; then it establishes the mirror for the slot and names the puppet.
    Join = 1,

    // The holder released a held prop: the prop by key, the inherited linear and angular velocity,
    // and for a keyless trash entity the eid and its generation. The receiver re-enables physics,
    // writes the velocities and, when the release carries a throw sequence, fires the prop's own thrown
    // event. PropReleasePayload.
    PropRelease = 2,

    // A prop was born: an inventory drop, a spawner, a container extract, or a save-loaded prop in
    // the connect snapshot. The receiver spawns deferred, writes the key and the parity fields before
    // FinishSpawningActor so init() constructs the true prop, then registers the mirror. The host
    // authors every keyed prop; a client authors only the keyless trash families. PropSpawnPayload.
    PropSpawn = 3,

    // A prop died: the key plus the sender's element id (a keyless entity resolves by eid). The
    // receiver destroys its actor and drains the mirror binding; the destroy it runs is echo-suppressed.
    // PropDestroyPayload.
    PropDestroy = 4,

    // Host to all: a character of an allowlisted class exists. A client fresh-spawns a mirror, or
    // adopts its own save-loaded twin by class when the flag says the host's copy came from the save.
    // EntitySpawnPayload.
    EntitySpawn = 5,

    // Host to all: the character with this element id is gone. EntityDestroyPayload.
    EntityDestroy = 6,

    // Host to all, a dev key: every peer maxes out its own food, sleep and health. No payload.
    RestoreVitals = 7,

    // Host to one client: teleport your player to this pose; the join placement and a dev key.
    // TeleportClientPayload.
    TeleportClient = 8,

    // Host to all: a base door's open state, keyed by the door lane's key. A door re-drives its own
    // state (its autoclose), so the host is the single syncer: it sends a door when its state verbs
    // run and a full snapshot to a joiner; a client renders the state and refuses its own local
    // state verbs, and its own press, hit and pry reach the host as DoorVerbIntent. Trust:
    // host-authored, so refused from a client and never relayed. KeyedTogglePayload.
    DoorState = 9,

    // Any peer, relayed by the host: a light switch's own toggle bit, keyed by the switch. The
    // lamps it drives are gated by their group root and ride LightGroupState. KeyedTogglePayload.
    LightState = 10,

    // Any peer, relayed by the host: a swinger lid (cabinet, fridge, safe) open or closed, keyed
    // by the prop's key. KeyedTogglePayload.
    ContainerState = 11,

    // Host to all: the weather scheduler's state. The client suppresses its own four scheduler
    // functions on the day-night cycle and applies the host's state through the cycle's own mutators;
    // the host sends on change and on a connect edge. WeatherStatePayload.
    WeatherState = 13,

    // Host to all: the red-sky story visual toggled; the client runs the same gamemode calls.
    // RedSkyPayload.
    RedSky = 15,

    // Host to all: a lightning strike at this location; the client spawns the strike actor there.
    // LightningStrikePayload.
    LightningStrike = 14,

    // Client to host: the sender used its lightning rod, whose own strike is a show on its machine. It names its camera's
    // place and forward; the host judges the hand, the origin, the aim and the pace (coop/world/rod_strike), runs the rod's
    // line itself and bears the strike, which goes out as LightningStrike to every client but the sender. Never relayed; not
    // pre-world. Late join: none, a request is an act. RodStrikeAskPayload.
    RodStrikeAsk = 652,

    // Client to host: the sender's player swung beside a following Ariral, which its own copy never hears. No payload. The
    // host judges the hand, the life and the pace and runs the own answer of every following Ariral in reach of the sender
    // for it (coop/world/arir_rep_sync). Never relayed; not pre-world. Late join: none, a request is an act.
    AriralSwingAsk = 561,

    // Any peer: an equipment item's world effect changed, the flashlight first. Names the item
    // class, the sender's element id, the state and the light cone; the receiver applies it to that
    // peer's puppet. ItemActivatePayload.
    ItemActivate = 12,

    // Host to one client, right after the admission exchange: your slot and the host's Player
    // element id, which the client mirrors in slot 0. Its arrival is the admission signal.
    // AssignPeerSlotPayload.
    AssignPeerSlot = 18,

    // Host to all: the current occupant of one slot, as state, re-sent by a repair pulse; it may
    // describe slot 0 and the receiver's own slot. Parsed field by field: the slot, the player number,
    // the element id, the link kind and ping, the context, the host's mark on the player's build, the nick,
    // the skin record, the display flags (with the host's mute of the player) and the colour. A
    // player number of 0 means the slot is empty (that is how a departure arrives); a changed number
    // is a replacement, and the receiver drains the outgoing occupant first.
    RosterRow = 19,

    // Host to one client: a parked creature's hit on your puppet; run the same verb (addDamage or
    // punch) on your own player, whose own armor mitigates it. Never relayed: a client may not author the
    // kind (the host's receive edge refuses it, client_authorship.h) and a client hears only the host.
    // PlayerHitPayload.
    PlayerHit = 20,

    // Host to all: the shared balance, absolute. The host sends when its addPoints has run,
    // when its world begins and on a connect edge; a client writes the value directly. BalancePayload. Value 24 was the
    // client-to-host delta and stays retired: no client authors the economy.
    BalanceSync = 23,

    // Host to all: what one keypad just did, keyed by the keypad's Key -- a verb the host's copy ran
    // (a digit, an open with its verdict, the guesser, the set-new-code mode, a false entry), which
    // every client replays on its own copy, or the state a chain settled on at its setActive(false).
    // A client's own keypad entries reach the host as KeypadIntent and nothing else of a client's
    // moves a keypad. Trust: taken from the host's slot only. Late join: the connect snapshot sends
    // each keypad's state. KeypadSyncPayload.
    KeypadState = 25,

    // Host to one client: the connect snapshot starts, with the prop count as the progress
    // denominator. Rides the Default lane ahead of every PropSpawn it introduces. SnapshotBeginPayload.
    SnapshotBegin = 27,

    // Host to one client: the last PropSpawn of the snapshot has been sent; the client lifts its
    // loading cover. Same lane, so it lands after the props and the sends the join gate held. SnapshotEndPayload.
    SnapshotComplete = 28,

    // Any peer, relayed by the host: a base window's dirt scalar decreased (a wipe), keyed by the
    // window's Key. The receiver applies the minimum of local and wire; a connect snapshot applies
    // the host's value as is. KeyedScalarPayload.
    WindowCleanState = 30,

    // One grime decal's change, named by the decal's element id (coop/interactables/grime_decal_host): host to clients, kFall
    // and kEnd to every slot that holds the decal's bind, kAnswer to an asker alone with what the host holds (a refused ask, or a
    // cut one); client to host, kAsk, which the judge (coop/interactables/grime_judge) grants cut to one call of the game's own
    // fall when the sender holds the verb's tool within its reach or the host is raining on a decal the rain washes. Every
    // change carries the eid's gen; a receiver drops one for an eid it holds no bind for or holds under another gen. Never
    // relayed. Late join: the drain of DecalBind rows comes first, so no change reaches a decal before its bind. GrimeChange.
    GrimeState = 31,

    // Any peer, relayed by the host: the garage door's open state, keyed by the garage's
    // level-export name (its save key can be None after a reload). KeyedTogglePayload.
    GarageDoorState = 33,

    // Host to all: the star dome's world rotation, the moon phase and the sky eye, about once a
    // second and at a joiner's world-ready. SkyStatePayload.
    SkyState = 34,

    // Any peer, relayed by the host: a simple on/off appliance (faucet, sink, shower, oven, server
    // box, wall-unit tapes), keyed by the actor's Key; the adapter in ue_wrap/appliance maps the class
    // to its field and refresh verb. KeyedTogglePayload.
    ApplianceState = 35,

    // The base's power panel, gamemode.powerControl. Client to host: my player pressed breakers (a lever,
    // or the laptop's breaker page), the ones it flipped. Host to all: the breakers and `disabled`, the
    // canonical, each time the panel's own apply runs with them changed or a press taken, and at a joiner's
    // world-ready; a refused press is answered to its author alone. Never relayed. PowerPanelPayload.
    PowerControlState = 36,

    // The ATV's pose, velocity and condition from its syncer, the machine the host assigned: a client
    // syncer's block goes to the host alone, which applies it and re-sends it to every other client
    // stamped with the host's seat, syncer and passenger rows; the host's own copy goes out while it drives or carries,
    // and at 5 Hz on change while it syncs an idle ATV. A receiver keeps simulating and is corrected
    // toward the wire; presence fields (tires, spare) are taken from the host's own copy only. Keyed by
    // the ATV's Key; never relayed; the host snapshots every ATV's stamped block to a joiner.
    // AtvStatePayload.
    AtvState = 37,

    // Host to all: the delivery drone's transform, activity bits and dust anchor, at most about 20 Hz,
    // while it moves and as its state changes. The client suppresses its own drone tick and drives the
    // transform. DroneStatePayload.
    DroneState = 38,

    // Client to host: a laptop shop order, as list_store row names only. The host prices it from
    // its own table, checks its own balance and commits it through the native order call. Chunked:
    // OrderRequestHeader plus packed items. Never relayed.
    OrderRequest = 39,

    // Any peer, relayed by the host: my firefly spawner spawned an emitter here; every other peer
    // spawns one too. FireflySpawnPayload.
    FireflySpawn = 40,

    // The trash entity with this eid changed form: pile to clump on a grab, clump to pile on a
    // landing. The receiver re-skins its single rendering of the eid in place. PropConvertPayload.
    PropConvert = 41,

    // Client to host, once, from the menu: send me your world save. No payload. The host answers with a bulk
    // transfer of the Save type (coop/net/bulk).
    SaveTransferRequest = 42,

    // Client to host: my world is loaded. The only trigger of the host's connect replay. No payload.
    ClientWorldReady = 45,

    // Any peer, relayed by the host: I collected an item here; other peers play the pickup cue at
    // that position. InventoryPickupPayload.
    InventoryPickup = 47,

    // Client to host only: a typed chat line and the channel it is written to. The host answers with ChatSpeaker and
    // ChatLine to who hears it, or with ChatAnswer. ChatMessagePayload.
    ChatMessage = 48,

    // Host to all, about once a second per turbine: the six driver floats of a wind turbine, keyed
    // by quantized position; the receiver writes them raw and the turbine's own tick does the rest.
    // TurbineStatePayload.
    TurbineState = 49,

    // Any peer, relayed by the host: a locker or drone-console hinged door, keyed by the actor's
    // level-export name. KeyedTogglePayload.
    LockerDoorState = 50,

    // Client to host as a claim or release; host to all with the arbitration result. One peer may
    // be inside an enterable screen device at a time; a losing claimant is told the winner's slot and
    // exits. Keyed by the shared-widget identity. The host also asks a holder to end its claim, tells all that
    // it ended one, and refuses a claim to its asker, on the same kind (the ops). DeviceClaimPayload.
    DeviceClaim = 51,

    // Host to all: the set of sky signals, in parts of up to three rows with a generation byte. A
    // client kills its own roller and mirrors the set. SkySignalStatePayload.
    SkySignalState = 52,

    // The signal-catch replay, host to clients: kind 0 the host's catch (its own ping's, or a
    // client's verdict it rolled), 2 a connect seed or a catch whose pinger left. Carries the caught
    // row; a client replays the catch's identity half. SkySignalCatchPayload.
    SkySignalCatch = 53,

    // Host to one client at the connect edge only: the desk's scalar snapshot with adopt set. Live
    // input rides DeskInput and the simulation rides DeskSimPose. DeskStatePayload.
    DeskState = 54,

    // From the desk occupant, relayed: the committed coordinate locks and the direction toggle,
    // change-gated and snapshotted on connect. The live cursor rides DeskCursorPose.
    // DishAimStatePayload.
    DishAimState = 55,

    // Any peer, relayed by the host: one new email as a chunked blob (BlobChunkPayload); the
    // receiver replays the gamemode's addEmail.
    EmailAppend = 56,

    // Any peer, relayed: an email deleted, named by the content hash of its append blob (wire
    // indexes differ per peer). ContentHashPayload.
    EmailDelete = 57,

    // Any peer, relayed: one saved-signal row appended, as a chunked blob with its photo when it
    // fits; the receiver replays the gamemode's saveSignal.
    SavedSignalAppend = 58,

    // Any peer, relayed: a saved signal deleted by content hash. ContentHashPayload.
    SavedSignalDelete = 59,

    // From the host, whose machine alone runs the refiner's decode: the decode pane's scalars about once
    // a second while it decodes, on its edges and on a completion, and as a joiner's seed. Clients render
    // and never latch the decode themselves. CompStatePayload.
    CompState = 60,

    // From the host: the refiner's loaded signal as a chunked blob, on change edges and as a joiner's
    // seed. BlobChunkPayload.
    CompData = 61,

    // Any peer, relayed: mic muted and voice disabled, display only. VoiceStatePayload.
    VoiceState = 62,

    // Client to host: turn this kerfur on or off. The client's gate refused the verb; the host runs
    // the real verb and a conversion rides KerfurConvert. KerfurConvertPayload.
    KerfurConvertRequest = 63,

    // Any peer, relayed: a wall-attach component committed its stick at this pose, and the receiver
    // re-poses and replays the component's own forceStick; or it came unstuck (flags 0), by a grab or
    // a pry, and the receiver replays the component's own unstick and lets its copy go.
    // PropStickStatePayload.
    PropStickState = 64,

    // Any peer, relayed: one event line of the coordinates terminal, from the peer whose action
    // wrote it; the receiver appends it natively. DeskLogLinePayload.
    DeskLogLine = 65,

    // Both directions on one kind, multiplexed by op: a client's rest state to the host, the
    // host's own sleeping flag to the clients, and one peer's rest state relayed to the clients.
    // SleepStatePayload.
    SleepState = 66,

    // Host to one client: the killer wisp grabbed your puppet; die for real after killDelayMs.
    // WispGrabPayload.
    WispGrab = 67,

    // Host to all: play the wisp's fatality tear on its mirror and attach the victim's puppet to it.
    // WispTearPayload.
    WispTear = 68,

    // Client to host: a kerfur radial-menu verb for this kerfur. The host runs it; Follow follows
    // the requesting player's puppet, which the Blueprint cannot do for a remote player. A chunked blob
    // (coop::kerfur_command_wire): a KerfurCommandPayload head, and for a get_reports with a floppy disc in the
    // client's hand, that disc's record. Never relayed.
    KerfurCommand = 70,

    // Host to all: an ATV with this game Key exists; a receiver that holds none under that Key
    // spawns a native idle ATV carrying it. The host announces every ATV its world holds to a joiner
    // and each ATV its index gains. AtvSpawnPayload.
    AtvSpawn = 72,

    // Host to all: the ATV with this game Key is gone. The receiver destroys the actor its row names, else the
    // game's key map's copy under that Key. AtvDestroyPayload.
    AtvDestroy = 73,

    // Host to all: a kerfur changed form. Carries the kerfur id, the old and new element ids, the
    // new form's class and pose; every client destroys its old-form mirror and materialises the new
    // form. KerfurConvertBroadcastPayload.
    KerfurConvert = 74,

    // Host to all: a cosmetic emitter cue (a starfall) at this position; clients spawn the emitter.
    // Id 102 is a vent crawl's start (coop/world/vent_crawler_sync).
    // EventCuePayload.
    EventCue = 75,

    // Host to all: a non-character event actor exists (a saucer, a ship, a coin, the pyramid).
    // WorldActorSpawnPayload, with the class-interpreted birth blob.
    WorldActorSpawn = 76,

    // Host to all: the world actor with this element id is gone. EntityDestroyPayload.
    WorldActorDestroy = 77,

    // Client to host: I want to grab this pile (by eid). The host validates, grabs it on my puppet
    // and broadcasts the PropConvert. GrabIntentPayload.
    GrabIntent = 78,

    // Client to host: release or hard-throw what my puppet holds, a clump or an Erie's drag; a hard throw carries
    // my camera direction and the host applies the native launch with the real mass.
    // ThrowIntentPayload.
    ThrowIntent = 79,

    // Client to host: reserved for a drain-survive resync. The id is taken; no sender or handler exists
    // yet, so the host refuses it at receipt until one is built (client_authorship.h).
    PileResyncRequest = 80,

    // Host to one joiner: a save-authoritative pile the host moved during your join window is here
    // now; snap your bound native to it at the quiescence sweep. PropSnapPosPayload.
    PropSnapPos = 81,

    // A player's skin changed: [u8 slot][skin record] (coop/net/skin_record.h). Client to host with its own
    // slot (anything else is refused), then host to everyone else; host to all with slot 0 for its own.
    // The at-join skin rides Join and RosterRow. Pre-world sendable.
    SkinChange = 82,

    // A player toggled its own nameplate: [u8 slot][u8 visible]. The trust shape of SkinChange;
    // pre-world sendable.
    NameplateChange = 83,

    // Host to all: a scheduled or story event fired. Clients replay the native verb only for the
    // rows the per-row policy allows; rows another lane carries are never replayed. EventFirePayload.
    EventFire = 84,

    // Host to all: the pyramid committed a wisp gather; clients run the game's own gather commit on their
    // mirrors, held for a mirror that is not bound yet. Re-sent to a joiner while a gather is in flight.
    // PyramidGatherPayload.
    PyramidGather = 85,

    // Host to one joiner at its world-ready edge: one in-flight event registry entry; the receiver
    // replays replay-safe rows with the active override. EventSnapshotPayload.
    EventSnapshot = 86,

    // Both directions: host to all on any observed alarm transition and to a joiner unconditionally;
    // client to host when its own scan toggled the alarm. Applied through the trigger's idempotent
    // runTrigger. AlarmStatePayload.
    AlarmState = 87,

    // A player picked a nickname colour: [u8 slot][u8 has][r][g][b]. The trust shape of SkinChange;
    // pre-world sendable.
    NickColorChange = 88,

    // What a player's hand shows: [u8 slot][u8 has][u8 clsLen][cls][u8 nameLen][name][u8 itemLen]
    // [item], then, when it has one, the hold transform (relPos, relRot: six floats). `item` is the
    // name the hold slot holds it under. The trust shape of SkinChange. Receivers keep a display-only
    // mirror on the puppet; the host replays every non-empty hand to a joiner.
    HandItem = 89,

    // Client to host: I placed this keyed prop I had picked up; spawn it by key at this transform
    // and broadcast it. Sent only after the pickup's destroy went out, so the host never holds two.
    // PropDropIntentPayload.
    PropDropIntent = 90,

    // Host to all, on change at about 1 Hz and to a joiner: the signal-server simulation, the farm's
    // totals and each box's state under its id, in as many pages as the farm needs, and the repair record
    // the host pays against; the client writes the state and re-skins. ServerStatePayload.
    ServerState = 91,

    // Host to all: the roach infestation as a paged snapshot; the client applies by ordinal.
    // RoachStatePayload.
    RoachState = 92,

    // Client to host: a roach was eaten or stomped locally, the one the last snapshot had at this position;
    // the host deletes its nearest roach, leaving its husk for a crushed one. RoachConsumedPayload.
    RoachConsumed = 93,

    // From the owning peer, relayed: my own stalker entity exists at this pose, keyed by (sender
    // slot, seq); re-sent as a keepalive, which also reaches a late joiner. OwnerEntitySpawnPayload.
    OwnerEntitySpawn = 94,

    // From the owner, relayed: the entity moved. OwnerEntityPosePayload.
    OwnerEntityPose = 95,

    // From the owner, relayed, or from the host on a leaver's behalf: the entity is gone (seq 0 =
    // all of that slot's). OwnerEntityDestroyPayload.
    OwnerEntityDestroy = 96,

    // From the presser, relayed to everyone but the origin: one desk input field changed.
    // DeskInputPayload.
    DeskInput = 97,

    // From the presser, relayed: the quick scan fired; mirrors replay its visual. DeskScanEventPayload.
    DeskScanEvent = 98,

    // Host to all: the download's arm or reset, with the host's decoded and polarity; a joiner's reset
    // and arm at its world-ready. DishArmPayload.
    DishArm = 99,

    // Host to one joiner: every dish's pose and the active mask. DishSnapshotPayload.
    DishSnapshot = 100,

    // Host to all: the precision of the dishes whose values changed on the host, all of them when
    // its baseline primes, and the live dishes a client's intent named, as the host then holds them,
    // once it performed any of them; host to one: those dishes to the intent's author when it
    // performed none, and all of them to a joiner at its world-ready. A client sends none.
    // DishCalibPayload.
    DishCalib = 101,

    // From the presser, relayed: a wall-unit reel slot insert or eject. ReelSlotPayload.
    ReelSlot = 102,

    // Host to all, and to a joiner at its world-ready: the daily task mirror. TaskNewStatePayload.
    TaskNewState = 103,

    // Client to host: my eject birthed this prop in my hands; author it. PropDropIntentPayload;
    // class-whitelisted to the fresh-birth lineages; Default lane, so a pocket destroy cannot overtake
    // it. The prop's own state follows on PropSaveDataIntent, in the same FIFO.
    ReelEjectIntent = 104,

    // From the presser, relayed: play a desk one-shot cue, or switch a desk loop on or off, on this
    // component. DeskSndFxPayload.
    DeskSndFx = 105,

    // From the presser, relayed: deck playback play or stop, generation-guarded. PlayDeckEventPayload.
    PlayDeckEvent = 107,

    // Client to host: an ask, to plug a module prop into a named desk or radar slot or to take that slot's module out.
    // Host to all: the canonical array. Host to one client: the answer to its ask. PhysModsStatePayload.
    PhysModsState = 108,

    // Any peer to the host: a drive slot's occupancy line, idempotent. The host relays a line it
    // accepted to every other client, and answers one it refused, a conflict included, to its source
    // alone with the slot as it stands. DriveSlotStatePayload.
    DriveSlotState = 109,

    // Host to all, or to a joiner at its world-ready: one drive's data row as a chunked blob. Client to host: the
    // row of a drive that client brought into the world; the host answers a row it refuses with its own. Never
    // relayed.
    DrivePayload = 110,

    // Peer to host: set or take a rack row; host to all: the canonical rack; host to one peer: a
    // denial. A blob headed by RackStateHead.
    RackState = 111,

    // Any peer, relayed: one laptop database row appended, as a chunked blob.
    MeadowAppend = 112,

    // Any peer, relayed: one database row deleted by content hash. ContentHashPayload.
    MeadowDelete = 113,

    // Client to host with its order after a move; host to all with the canonical order. A blob of
    // content hashes in array order; clients apply host-authored lines only.
    MeadowOrder = 114,

    // Client to host: an edit-script batch over the laptop's file buffers; host to all: the
    // canonical quad, which is also the acknowledgement. Both carry the laptop's slot generation
    // (FloppySlotState's) and ride the Default lane behind it. Chunked blob.
    LaptopQuad = 116,

    // Client to host: push or pop on a disc crate; host to all: the canonical arrays; host to one
    // peer: a denial. Chunked blob, eid-addressed.
    FloppyBoxState = 117,

    // A world container's contents as state, eid-addressed. The host publishes it; a client authors
    // one kind only, the birth slice of a container it threw, which the host applies and relays to
    // everyone but the author. Any other client slice is refused and answered with the host's truth.
    // Chunked blob; personal inventories are skipped. The blob's header is [u8 op][u32 eid][u16 n][u8 flags]: the
    // flags byte is the host's reading of the container's overlap arming (bit 0 armed; coop/props/container_arming).
    ContainerContents = 118,

    // Host to who hears it, the origin included: one chat line of a channel. A line everyone hears carries the
    // host-assigned sequence that orders the conversation; a nearby line has none and is recorded nowhere. Flag bit 0
    // marks a join-seed row, which lands retained and never live. Always preceded by ChatSpeaker. ChatLinePayload.
    ChatLine = 119,

    // Host to who gets the line: who the following ChatLine is from (nick, colour, slot), sent before every
    // live line and once per speaker in a seed burst. ChatSpeakerPayload.
    ChatSpeaker = 120,

    // Host to one client: the order you forwarded was not performed, and why. The host also sends
    // that client its balance, and the client rebuilds its cart. OrderRefusedPayload.
    OrderRefused = 121,

    // Client to host: I shot this prop with the coin gun, named by key with the eid as the keyless
    // fallback. The client sells nothing itself; the host prices the prop from its own copy, mints the
    // coins and ends the prop on every machine, or refuses and it stands. CoinGunSellPayload.
    CoinGunSell = 122,

    // Client to host: I pressed this coin (a host-minted world actor, named by eid; the client's
    // own press is cancelled); the host runs the coin's own verb. CoinCollectPayload.
    CoinCollect = 124,

    // Host to one client: what your sale did: sold with the host's price, or a named refusal.
    // CoinGunResultPayload.
    CoinGunResult = 123,

    // Client to host, the first message on a connection: the client's nonce. AuthHelloPayload.
    // The three admission kinds are the only ones an unadmitted connection may carry; they ride lane 0 outside
    // the send backlog, with no world gate, since the peer holds no seat yet. Neither side's public key is on the
    // wire: each end reads the other's identity off its own connection, and the signature is what a
    // peer presenting a stolen identity cannot produce.
    AuthHello = 125,

    // Host to client: the host's nonce, its signature over both identities and the client's nonce,
    // and whether a password is wanted. The client verifies against the identity bytes its connection
    // handed it before sending anything further. AuthChallengePayload.
    AuthChallenge = 126,

    // Client to host: the client's signature over both identities and the host's nonce, plus the
    // optional password tag. On a good verify the host seats the peer; the AssignPeerSlot that follows
    // is the admission signal. AuthProofPayload.
    AuthProof = 127,

    // Host to all: a light group's active state, keyed by its root's Key. The switch's own bit rides
    // LightState; the lamps are gated by the root, which the host owns because most things that move
    // a group are host-owned world systems. A client's press still reaches the host as a LightState
    // edge. KeyedTogglePayload.
    LightGroupState = 129,

    // Host to all: one prop's OWN save record, the bytes its getData produced, addressed by the
    // prop's Key inside the blob body (a chunk header carries no key). Chunked; rides the Default lane
    // behind PropSpawn, so a record can never overtake the birth it belongs to. A record for a prop this peer
    // has not got yet is parked BY KEY and applied when that prop appears -- an identity, unlike an
    // element id, is still the same identity after the actor it named has been destroyed and
    // remade.
    PropSaveData = 130,

    // Client to host: the same record for a prop the client just authored -- an eject, a drop, a
    // hand release. The host validates it (size and rate; the content is the holder's claim, which
    // is what a blob the arbiter cannot parse costs) and re-publishes it as PropSaveData. Never
    // relayed: a client's record reaches other peers only after the host has taken it.
    PropSaveDataIntent = 131,

    // A prop's nametag, named by the prop's key (coop/props/prop_nametag). A chunked blob on the Default lane, so it
    // is ordered with the hand state and the spawn it follows. op 1 (CLIENT->HOST): this client's player used a nametag
    // item on the prop, which the client refused there; the request carries the tag the item reads. The host judges it
    // (a prop of that key here within the sender's reach, a nametag in the sender's hand, the tag well formed, the sender
    // within its budget), applies the tag and publishes it. op 2 (HOST->ALL): the prop of that key carries this tag now,
    // and `author` names the slot whose item it was: every client applies it, and the author's held item is spent. op 3
    // (HOST->the requester): its request was refused, with a reason, the item stays, and the client may use it again; a
    // client asks once until op 2 for it or op 3 arrives. Never relayed. Late join: a joiner's save carries the tags that
    // stood at its cut, and its connect replay sends it, alone, an op 2 for each prop whose tag this session published,
    // ahead of the snapshot's props: a copy the save loaded takes it, a prop the snapshot births waits for it by key.
    PropNametag = 261,
    // HOST->ALL: a cover's state (coop/world/cover_sync), when it changes and to a joiner at its ready edge. The signal
    // desk's four back plates: which are on and which are unbolted, written into the desk and shown through its own
    // updPanels. A transformer station's (generator_C) maintenance door: open or shut, shown through its own openDoor.
    // Op 5, HOST->that client: its ask was answered, with a CoverReason (a granted take-off carries the prop's element
    // id). Never relayed; not pre-world. CoverPayload.
    CoverState = 266,
    // CLIENT->HOST: this client's player unbolted or bolted a back plate (op 1, the state it wants), took one off (op 2),
    // set one back (op 3, the plate prop's element id), or pressed a transformer station's door (op 4, the state it
    // wants). The host judges the sender's reach and its own desk's or station's state, runs the change on its copy, and
    // CoverState answers.
    // Never relayed. CoverPayload.
    CoverIntent = 267,
    // A player's held item's own save record (coop/player/hand_record_sync), chunked (BlobChunkPayload) as
    // [u8 slot][the record]: its owner's, when the item or its record changes, a client's to the host, which decodes it,
    // checks the sender's applied hand holds that class, stores its own copy and sends that on to every peer but the
    // sender, the host's own to everyone, and every hand's to a joiner at its ready edge. Each peer writes it into its
    // mirror of that hand through the item's own loadData.
    HandRecord = 268,
    // HOST->ALL: a fire extinguisher's foam (coop/props/fireext_sync). Op 0, sent by the thrust lane
    // (coop/props/fireext_thrust_sync): a world extinguisher's runaway thrust (its `active` with charge left) and its charge,
    // when it begins, twice a second while it runs, when it ends, and to a joiner at its ready edge; a client's copy shows
    // the thrust's foam and sound and never runs the thrust itself. Op 1: a player's spray from the extinguisher in its
    // hand, on or off, with the host's count of its charge, sent twice a second while it runs: the sprayer's hand and every
    // mirror of it take it. Never relayed; not pre-world. FireExtPayload.
    FireExtState = 264,
    // CLIENT->HOST: this client's player started or stopped spraying the extinguisher in its hand (op 2), with the hand's
    // charge. The host judges the sender's spray budget and its hand, shows the spray on its mirror, drains its own count
    // of the charge, never above the hand's word, and sends op 1 to every peer; every peer casts the game's own
    // extinguishing ray from its mirror of that hand. Op 3: this client's copy of an extinguisher took damage that would
    // start its runaway (`eid` names the copy): the host judges the sender's ask budget, its reach and the copy, and
    // answers with the game's own verb on its copy, so the thrust reaches every peer as op 0; a refusal sends nothing.
    // Never relayed. FireExtPayload.
    FireExtIntent = 265,

    // A disc-holding device's slot, the device named by its kind and its id. Host
    // to all with the canonical set; a peer to the host with the outcome of a slot its own game
    // changed, which the host validates and answers with that canonical. Chunked blob; on
    // the Default lane with PropDestroy, so a claim cannot overtake the destroy of the disc it absorbed.
    FloppySlotState = 132,

    // A deployed grappling hook that still belongs to the player who fired it, keyed by (sender
    // slot, seq): create-or-update in one kind, so a mirror can never receive a pose for a hook it
    // was never told about. From the owner, relayed; re-sent on a slow keepalive, which is also how
    // a late joiner gets one. The pull the hook applies is written to the LOCAL player, so it
    // cannot be run anywhere but on its owner's machine and no peer ever sends this for someone
    // else's hook.
    HookState = 133,

    // That hook is gone: released, cancelled, or its owner left (seq 0 = every hook of originSlot).
    // From the owner, relayed, or from the host on a leaver's behalf. An owner-phase hook only:
    // an anchored one is told gone by HookRetrieve.
    HookDestroy = 134,

    // Client to host: the hook I fired has anchored both ends, so it stops being mine. The payload
    // is the record the hook's own getData produced -- both attach keys, both component names, both
    // component-space offsets and the cable length -- which is the game's own cross-peer name for
    // whatever it is tied to. The host validates the sender could reach it, spawns the hook and
    // hands the record to its loadData, and from then on the hook is an ordinary save actor of the
    // host's. Chunked blob; never relayed, and the host's own HookAnchored is the answer.
    HookAnchorCommit = 135,

    // Host to all: an anchored hook exists, as the same getData record. A receiver spawns it and
    // lets the game's own loadData re-resolve both attach keys in its own world, so the mirror is
    // parented to its copy of what the original was tied to and needs no pose stream at all -- a
    // hook tied to the ATV rides that peer's ATV by itself. Chunked blob, on the Default lane,
    // so the answer cannot overtake the commit.
    HookAnchored = 136,

    // An anchored hook taken off the world, named by its save key (coop/items/hook_retrieve). op 0
    // (CLIENT->HOST): this client's player used its copy of the hook, the game's own pickup, which the
    // client refused there. The host judges it (a hook of that key standing here, an end within the
    // sender's reach), destroys its hook without a drop and answers. op 1 (HOST->ALL): the hook of that
    // key is gone on the host, however it ended (a granted pickup, the host player's own, a lifespan),
    // and every client takes its copy away; `taker`, when it names a client, replays the pickup on that client's
    // copy, so the item lands in that player's inventory and nowhere else. A refused op 0 is answered
    // with op 2 (HOST->that client): the copy stays and the player may use it again; a client asks once
    // per hook until op 1 or op 2 for it arrives. Never relayed; not pre-world. Late join: the save carries
    // the hooks that stand; an op 1 is not sent to a slot before its world-ready, so the connect replay
    // sends that slot, alone, an op 1 for each hook that ended since its save was cut.
    // HookRetrievePayload.
    HookRetrieve = 260,

    // Host to all: the driven prop at eid has come to rest, or a hand took it -- its final pose and
    // velocity, and the claim generation its stream carried. A receiver hands the prop its physics
    // back and drops every later-arriving pose of that generation. A client that syncs the prop sends
    // the same payload to the host alone when its copy rests; the host admits it when the sender is
    // the row's syncer and the generation matches, applies it and re-publishes it to all. Not
    // relayed by the session; not pre-world. PropDriveEndPayload.
    PropDriveEnd = 137,

    // Client to host: a broom stroke the client refused at its own montage notify, as what that
    // stroke read of its holder -- the reach segment `arm` returned, the heading and the velocity.
    // The host runs the game's stroke on its mirror of that client's broom with the three answered
    // in place of the host's camera and the puppet's own, so the clumps it makes, the trash it
    // dispenses and the props it pushes reach every peer on their own channels. Trust: both ends
    // of the segment are reach-checked against the sender's body, the heading must be a unit
    // vector, the velocity at most terminal, and a sender's strokes run no faster than a bounded
    // rate from a bounded queue. Late join: nothing to replay, since a stroke the host has not run
    // changed nothing.
    // BroomStrokePayload.
    BroomStroke = 139,
    // The host tells ONE client that its GrabIntent was not performed, and why. HOST->CLIENT,
    // addressed with SendReliableToSlot, never relayed (the OrderRefused shape). A grab that is
    // performed is answered by the PropConvert{kToClump} every peer receives; a refusal used to be
    // answered by nothing, so the requester kept waiting and took the NEXT ToClump for that eid,
    // somebody else's grab, as its own. Late join: nothing to replay, a refusal is an answer to
    // one request. GrabRefusedPayload.
    GrabRefused = 140,

    // Either peer to the other, and echoed straight back as LinkProbeReply: a token and the
    // prober's send time, so the prober times one round trip over the lane its realtime traffic
    // rides. Answered on the NET THREAD in both directions -- through the game-thread inbox the
    // reading would carry that thread's frame time, which on a joiner loading a world is tens of
    // seconds. Trust: the reply is honoured only for a token this peer minted and has outstanding,
    // so an echo cannot invent a round trip. Pre-world sendable, because a joiner's download is
    // the window the measurement is for. Late join: nothing to replay, a probe asks about now.
    // LinkProbePayload, both directions.
    LinkProbe = 141,
    LinkProbeReply = 142,

    // Host to ONE joiner, once a second, while the host is doing a phase of that join: what it is
    // doing and how far in. The joiner waits on this token instead of on a wall clock, so a phase
    // that is merely slow reads as working and a host that went silent is named as the side that
    // stopped -- the failure dialog used to guess "lost SnapshotComplete or a stalled drain" from a
    // 240 s budget and nothing else. Explicitly sent while a snapshot is DEFERRED, the one state
    // whose silence no other message covers. High lane and exempt from the send buffer's headroom
    // reserve: the buffer is at the brim exactly while the world blob streams, which is when the
    // joiner most needs to hear the host. Trust: host-authored, never relayed, and the joiner only
    // ever reads it as "still working" -- a forged one cannot lengthen a budget past its own phase.
    // Late join: nothing to replay, it describes a join in flight. JoinPhaseNotePayload.
    JoinPhaseNote = 143,

    // Client to host: bag the trash pile or clump this element id names, with a folded bag or a bag
    // roll. The client's own pack authors nothing the host can see -- a client's prop birth is
    // refused at the door and a pile carries no Key a keyed destroy could name -- so the client
    // refuses its own body at the script-body gate and asks here instead. Trust: the target is
    // resolved through the sender's own reach token, must be of the pile or clump family, must not
    // be under an open carry, and a sender's packs run no faster than a bounded rate from a bounded
    // queue. The host spawns the bag and destroys the target itself, so the prop seams carry both.
    // Late join: nothing to replay, since a pack the host has not run changed nothing.
    // PackTrashIntentPayload.
    PackTrashIntent = 144,

    // Client to host: press one of the garage console's two faces -- the keyboard (call/send) or the
    // leave timer (toggle) -- or take the sack off the drone. Every peer's console holds its own drone
    // as a level reference, so a client's press reached only its own suppressed mirror and the drone
    // never moved; the client refuses its own body at the script-body gate and asks here instead. The
    // console is NOT named here: it is baked into the level and no lane keys it, so the host resolves
    // the console the sender stands at from its own world. Trust: that resolve IS the sender's reach
    // token, the console's lid must be open on the host, and a sender's presses run no faster than a
    // bounded rate from a bounded queue. The host runs the keyboard's own verb, drone.triggerFly, whose
    // body owns every condition, and the flight reaches the peers on the pose stream; the timer face
    // flips the host drone's leaveAfter5min, which reaches the peers as DroneState bit 3, and its click
    // plays on the presser's machine and on the host. The take-off crosses the same way: the host runs
    // dropSack, the sack reaches the peers as a prop and hasSack as DroneState. Late join: nothing to
    // replay, since a press the host has not run changed nothing, and the timer rides every DroneState.
    // DroneFlyIntentPayload.
    DroneFlyIntent = 145,

    // Host to all: the signal machine's eighteen upgrade levels, absolute. The levels are one
    // persistent struct on the save, so they rode only the transferred save, once, and a level
    // bought mid-session diverged silently until the next join. Polled for change on the host,
    // which is what catches every writer -- the laptop panel, the physical server and transformer
    // upgrades, a cheat -- rather than only the purchase this file also carries. Trust: absolute
    // host state, written straight into the client's struct, the same shape as BalanceSync.
    // Late join: sent at the joiner's world-ready edge, since the save it loaded was taken at the
    // handshake and the host may have bought since.
    // UpgradeLevelsPayload.
    UpgradeLevels = 146,

    // Client to host: buy or sell one row of the laptop panel. A client's press was entirely
    // client-local -- it debited the CLIENT's own balance and raised the CLIENT's own level, so the
    // group paid nothing and the host's next balance broadcast handed the money back, which made a
    // client's upgrades free for everyone but the host. The client refuses its own body at the
    // script-body gate and asks here instead, so it never debits itself. Trust, by `dir`: 0 and 1
    // name one of the fifteen LEVEL rows, and the host re-derives the price and the bounds from its
    // own table and its own level; 2 and 3 name a MODULE row, and the host presses its own row of
    // that index, so the game's body decides the price and the bounds, and a module row the host's
    // panel does not own is refused with the host's balance and levels sent back to the sender.
    // Nothing about a purchase is taken from the sender. A sender's presses run no faster than a
    // bounded rate from a bounded queue. The host charges and writes, then republishes
    // UpgradeLevels; the money moves on the balance lane, which watches the charge.
    // Late join: nothing to replay, since a purchase the host has not run changed nothing.
    // UpgradeIntentPayload.
    UpgradeIntent = 147,

    // CLIENT to HOST: one sponge dab of a sponge this client owns, on the base's bay window (Ad_window_C), whose dirt is a render
    // target wiped one dab at a time rather than a scalar like the small windows. The client has already drawn it (a prediction); the
    // host draws it on its own window, numbers it, and sends every client the draw as a WindowDraw, so the host's world -- and its
    // save -- carries every peer's wipes. The dab's pixel, its edge and the brush's opacity and colour travel with a client sequence
    // the echo is matched by. Trust: each field is range-checked at the receiver, since they land in a canvas draw. Never relayed.
    // WindowStrokePayload.
    WindowStroke = 148,

    // Client to host: my player pressed, hit or pried this base door. A client's copy of a door is
    // render-only, so the client refuses the door's entry verb at the script-body gate --
    // actionOptionIndex, addDamage, door_pryable_C::crowbarOpen -- and asks here; the host runs the
    // same verb on its own copy, where the door's body decides the press (its power gate and the
    // blackout clause, a swing already moving, the alienated branch) and the pry, and the result
    // reaches every peer as DoorState. A damage the client's player did not author is refused at
    // the client and never sent: a world event is the host's to run. Trust: the door must be one
    // the host's door lane indexes and within the sender's reach, the verb and the damage are
    // range-checked, and a sender's verbs run no faster than a bounded rate from a bounded queue.
    // Never relayed. Late join: nothing to replay, since a verb the host has not run changed
    // nothing and one it ran is in the door's state. DoorVerbIntentPayload.
    DoorVerbIntent = 149,

    // Client to host: my player typed a digit on this keypad, submitted, cancelled, swiped a keycard
    // or used a pass changer on it. A client refuses those at the keypad's own verbs (inputNumber,
    // open, reset) and asks here; the host runs the verb on its own copy, which judges a submit
    // against its own password, and the result reaches every peer as KeypadState. Trust: the keypad
    // must be one the host indexes and within the sender's reach, a keycard or pass changer must be
    // what the sender holds, and a sender's intents run at a bounded rate from a bounded queue. Never
    // relayed. Late join: nothing to replay, as for DoorVerbIntent. KeypadIntentPayload.
    KeypadIntent = 150,

    // The kitchen oven's repair, keyed as ApplianceState keys the oven. Its `fixed` goes false to true
    // once, in its fix() (the repair widget's last step; loadData calls it for a saved repair), and
    // nothing sets it back. Host to all, and to an asker alone for an oven already fixed: the state,
    // which a receiver writes and repaints on 1 and refuses 0. Client to host: an ask, action 1 alone,
    // sent where the client's own fix() was cancelled; the host judges the oven, the sender's reach of
    // its switch box and the lid in its record of the steps, runs its own fix() on a grant, and the
    // state then reaches every peer. Never relayed. Late join: the transferred save carries `fixed`,
    // and the connect snapshot says it again. KeyedTogglePayload.
    OvenRepairState = 151,

    // Host to all: the delivery order queue (saveSlot.orders), which a client mirrors and never
    // writes itself -- reset, an order appended at the end, or the first order popped, as the host's
    // own addOrderCart and removeOrderCart ran. A joiner gets a reset and every queued order at its
    // world-ready. OrderQueueHeader, then an append's packed items, by row or by class.
    OrderQueue = 152,

    // Host to all: a plain kerfur's (the Kerfus, p_kerfus_C) live state -- whether it is on, whether
    // it is charging, its energy -- by its prop eid. A client never runs the Kerfus's brain, so this
    // is the only writer of those fields there; it applies them and runs the game's own refresh.
    // Sent on an edge and on an energy step, at most once a second a Kerfus for energy alone. Late
    // join: every Kerfus's state again at the joiner's world-ready. KerfusStatePayload.
    KerfusState = 153,

    // Client to host: my player used this Kerfus -- turned it on or off, sent it to fix the servers,
    // or patted it. A client refuses those at the Kerfus's own verbs and asks here; the host runs the
    // same verb on its copy, whose result reaches every peer as KerfusState and through the lanes the
    // verb touches. Trust: the Kerfus must be one the host holds and within the sender's reach, and a
    // sender's intents run at a bounded rate from a bounded queue. Never relayed. Late join: nothing
    // to replay, as for DoorVerbIntent. KerfusIntentPayload.
    KerfusIntent = 154,

    // Host to all: the dishes' hash codes, the text the rollover's generteHashcode writes, by
    // gamemode.dishs index -- the dishes the host's rollover rewrote, sent the next tick, and every
    // dish to a joiner at its world-ready (the broadcast skips a world that is not up). A client
    // writes them and never rolls its own. BlobChunkPayload: [u8 rows][u8 index][u32 chars + UTF-16].
    DishHashcodes = 155,

    // The signal servers' physical upgrades. Client to host: my player installed an upgrade into a box
    // or took one out, the box by its id, sent from the box's verb as it ran. Host to all:
    // every box's level, the canonical, in pages, after it applied an op or its own verb ran, and at a
    // joiner's world-ready. Host to one: a refusal of that client's op, which lost a race, before the
    // canonical. Never relayed. ServerUpgradeOpPayload, ServerUpgradeCanonicalPayload (the op byte tells them apart).
    ServerUpgradeState = 156,

    // The SAT consoles' shared commands. Client to host: a typed line whose command rests on the shared
    // world, with its terminal's context (its dish or ROOT, its name, the panel last used, which names the
    // console); the host runs the line on the terminal it keeps for that console. Host to every client: each
    // console's printed lines and its busy flag as they change, and to the typist alone the answer to a line
    // it refused. Never relayed; a joiner gets every console's lines and flag at its world-ready.
    // BlobChunkPayload: [u8 op] then the op's fields (sat_console_sync).
    SatConsole = 157,

    // Client to host: the dishes whose precision this client's player just set with a verb of its
    // own (the toolgun's calibration tool, the uncalibrator), their new values; the host performs
    // what it can and answers with every live dish named in a DishCalib, to all once it performed
    // any and to this client alone otherwise. Never relayed. DishCalibPayload.
    DishCalibIntent = 158,

    // The base's generators. Host to all: every generator's row (broken, wear, upgrades) by its
    // gamemode.generators place, its repair puzzle with it, after each of the host's break, repair, wear and
    // upgrade verbs and each change of a puzzle, and at a joiner's world-ready; a client runs the verbs itself
    // from the rows and never breaks, repairs or rolls a generator on its own. Client to host: my player
    // pressed a generator's Activate button, installed an upgrade into one, hit one, or set a value on its
    // puzzle panel; a refused op is answered to its author alone. Never relayed. PowerGridPayload.
    PowerGridState = 159,

    // A press on the main desk's save family: SAVE and DELETE, the deck's drive button and send, the
    // refiner's upload, start and stop. Client to host: a press the client's gate refused, with what the
    // button acts on as the client saw it; the host finds each on its own desk, within the sender's reach,
    // and replays the press with the sender's puppet as the player, its writes reaching every peer on their
    // own lanes. Host to that client alone: the verdict; the profile stat of a decode its start began (the
    // press's own glossary entry and sounds ride RequesterFeedback).
    // Never relayed; a sender's presses run at a bounded rate from a bounded queue. Late join: nothing to
    // replay. DeskVerbPayload.
    DeskVerb = 160,

    // Client to host: my player pressed the drive eraser's delete button with this drive seated; the host
    // presses its own eraser once its slot holds that drive, and the wipe crosses as the host's drive row.
    // Host to clients: what its eraser did, a press and its resume, for each client's eraser to show; a press
    // it refused, to its presser alone. Never relayed. EraserPressIntentPayload.
    EraserPressIntent = 161,
    // The fuse towers, of two kinds: the three coordinate towers (by their id) and the radio tower (one, id 0).
    // Host to all: every tower's row (broken, fuses, puzzle, the panel and the levers, and the radio tower's stolen-tower
    // hiding) whenever one changes, and at a
    // joiner's world-ready; a client never rolls a tower and shows the rows through the tower's own painters and
    // verbs. Client to host: my player's press of a puzzle button, a lever or the panel's retract, which the host
    // runs, and a fuse my player pulled or inserted, which the host takes or refuses. Never relayed.
    // FuseTowerPayload.
    FuseTowerState = 162,

    // The ping's verdict on the main desk. Client to host: the client's own ping, or its cheat menu's insta-catch,
    // reached its verdict, which its gate refused, with the view and the aim the verdict's circle and the dishes'
    // target come from; the host rolls the verdict on its own desk from them, an insta-catch's only where its own game
    // lets a player cheat. Host to that client alone: a refusal with its reason, and after a catch the find for the
    // pinger's own profile. Op 4, the scan's progress: the pinger streams it to the host every 100 ms and once more
    // when the scan ends; the host stamps `pinger` with the sender's slot and relays it to the other clients, and sends
    // the ending itself when the pinger leaves. A receiver writes the values into its desk and keeps coord_isPing
    // clear. Late join: the next progress snapshot or the ending. DeskPingVerdictPayload.
    DeskPingVerdict = 163,

    // Client to host: my player finished the repair minigame on this server box, by its id; the
    // host runs the box's fix when it is broken and within the player's reach, and a refusal is answered to the
    // presser alone with the state row (ServerState). It carries the minigame's lol mode and solve time, the
    // client's own report, which the host pays the reward from; a time under a second settles no record.
    // Never relayed. ServerRepairPayload.
    ServerRepair = 164,

    // Host to client: one server-scope setting of the session, a row named by its KEY (as Source names a
    // replicated cvar on the wire by its name -- the SDK's SavedConvar message, gamerules.cpp:906-907;
    // NET_SetConVar's format is the engine's) and its value as text. The join carries every replicated row when the
    // slot is ready, a change carries each again. A flags byte precedes the text: bit 0 says the change is
    // announced (a notify row's value changed), which the join never sets. A client never sends it. Never relayed.
    // Pre-world. ServerSettingPayload.
    ServerSetting = 165,

    // Client to host: one chat line that began with `/`, the text after the slash, as a command for the host to run
    // for the sender. The host answers with CommandReply lines to that client alone. Never relayed. Late join: none
    // (a command carries no state). Trust: the host resolves the sender from the connection and checks its node; a
    // client never acts on a CommandRequest. CommandRequestPayload.
    CommandRequest = 166,

    // Host to one client: one line answering that client's command, a private feed line that never enters the chat
    // history; a command that can answer only later sends its line when it is ready. Never relayed. Pre-world: the
    // answer to a line typed while loading still arrives. Late join: none. Trust: only the host sends it; a line
    // from any other slot is dropped. CommandReplyPayload.
    CommandReply = 167,

    // host -> one client, not relayed, the host trusted: this machine's projected grants, the rights the host
    // projects to it (coop/session/grants_sync); a late joiner gets them at its proof
    PermissionGrants = 168,

    // Host to one client: set one row of that player's stat table, add a status effect or remove one. The owner
    // applies it and answers with StatOrderReply, after its own fresh profile. Never relayed. Late join: none (the
    // host sends only to a world-ready slot). Trust: a client takes it only from the host (slot 0); an order it
    // cannot apply is answered, never dropped. StatOrderPayload.
    StatOrder = 169,

    // Client to host: what became of a StatOrder (its token, a result, the value now in force). Never relayed.
    // Late join: none. Trust: the host takes it only from the slot its token went to, and checks every byte before
    // using it. StatOrderReplyPayload.
    StatOrderReply = 170,

    // Host to one client: read the whole stat table and the effect list of that player. Never relayed. Late join:
    // none (the host sends only to a world-ready slot). Trust: a client takes it only from the host (slot 0), one
    // query outstanding per slot. StatQueryPayload.
    StatQuery = 171,

    // Client to host: the answer to a StatQuery under its token: every row's value with a mask of the rows that
    // read, the first five effect entries and the effect total. Never relayed. Late join: none. Trust: as
    // StatOrderReply. StatQueryReplyPayload.
    StatQueryReply = 172,

    // Client to host: my player opened this point sack; the host pays the sack's own points from its copy
    // and destroys it, within the player's reach. Never relayed. Late join: none -- the sack is its own
    // record, gone once opened. Trust: the amount is the host's copy's and the reach the host's pose of the
    // sender; the client names the sack and nothing else. PointSackRedeemPayload.
    PointSackRedeem = 173,

    // Client to host: my player pressed the tool gun's remover on this element, seen from this camera point at
    // this hit point. The host judges the sender's right, the element, who holds it and whether the sender could
    // see it, and removes the prop itself; the client's own press is cancelled. Never relayed. Late join: none --
    // a request is an act, and a joiner's snapshot no longer holds a prop the host removed. Trust: the eid is
    // re-resolved by the host and the origin and the hit point are a claim the host re-traces.
    // RemoverRequestPayload.
    RemoverRequest = 174,

    // Host to one client: what the host did with its RemoverRequest. Never relayed. Late join: none -- it
    // answers a live request. Trust: from the host alone. RemoverResultPayload.
    RemoverResult = 175,

    // Host to all: whether a Bad Sun exists -- the gamemode's badSun after a `Spawn Bad Sun` call (1), or 0 when a
    // copy's own remove() ran. A client holding none spawns one through the same verb; on a 0 it destroys its
    // inactive copies and lets an active one end by its own clock. Never relayed; a client's own is refused at
    // the host's receive edge. Late join: the seed at the joiner's world-ready, the same payload. Every state is
    // absolute. BadSunPayload.
    BadSun = 176,

    // CLIENT->HOST: a client asks to take or use a shared prop before its verb runs (coop::prop_act_host), or to put an
    // outfit item on an Omega or take one off. Never relayed. Late join: not pre-world; a request before the sender's world
    // is ready waits in the host's queue. Trust: the host judges the prop, its family, who holds or reserves it, and the
    // reach; an Omega's outfit row is judged against the game's own rules and the hand lane's record (coop::prop_act_omega).
    PropActRequest = 178,

    // HOST->CLIENT: the host's answer to one PropActRequest: granted (the prop is reserved for the sender) or refused
    // with a reason. Never relayed.
    PropActReply = 179,

    // CLIENT->HOST: the client's verb ran (committed: the prop is gone on the client) or did not (aborted). Rides Default
    // with PropDestroy and PropDropIntent, so a later drop of the item cannot overtake it. Never relayed.
    PropActCommit = 180,

    // Host to all: a security camera's `active` bit (the LED, the click, the laptop's camera list), by the camera
    // lane's key, absolute, whoever wrote it -- a player's use, a wisp, the gray events, the cursed camera's night roll.
    // A client renders it and never authors it; a client's own copy is refused at the host's receive edge. Never
    // relayed. Late join: the host's state for every indexed camera at the joiner's world-ready. KeyedTogglePayload.
    CameraActiveState = 181,

    // Host to all: a security camera's `isLight` bit (the spotlight), the same shape and rules as CameraActiveState.
    CameraLightState = 182,

    // Client to host: my player pressed this camera's use or the laptop's camera-light button. A client refuses both
    // at their own bodies and asks here; the host judges the sender's reach and sets the bit to the value the sender
    // wanted, and the result reaches every peer as CameraActiveState or CameraLightState. A bit already at the wanted
    // value changes nothing and is sent again to the sender alone. Never relayed. Late join: nothing to replay -- a
    // request is an act. Trust: the key must be one the host indexes, the bit and the value are range-checked, the
    // sender must be within reach of the camera (the use) or of a device showing the laptop interface (the light),
    // and its intents run from a bounded queue at a bounded rate. CameraToggleIntentPayload.
    CameraToggleIntent = 183,

    // Host to all: a creature's whole count of running events -- the host's net count of the `setEvent(true)` calls
    // that creature made, by its element id, absolute. A client applies it to its mirror's registration in the
    // gamemode's event count and never authors it; a client's own copy is refused at the host's receive edge. Never
    // relayed. Late join: the host's count for every creature that holds one, at the joiner's world-ready. Trust:
    // the id must be host-allocated and the count at most 8. CreatureEventActivePayload.
    CreatureEventActive = 184,

    // Client to host: the PC's user switched the laptop widget's tab. Sent only by the peer that holds the "laptop"
    // device claim, at the POST of the widget's switcherSwitched and of its floppy and sub-game tab clicks, when the
    // index differs from the last one this peer reported. The host drops a report from a peer that is not the holder
    // and an index past its own switcher's tab count, applies the rest to its own widget's switcher and sends
    // LaptopTabState to every client but the sender. Not relayed (the host validates first). Rides the Default lane with
    // DeviceClaim, so a claim, its tabs and its release arrive in the order they were made; a leaving
    // holder's last tab is sent before its release. Late join: LaptopTabState. LaptopTabPayload.
    LaptopTabReport = 185,

    // Host to client: the tab the PC's user is on, absolute. A client shows it by writing the switcher's index and
    // nothing else, unless the host's claim table (HolderOf, not the client's own optimistic entry) names this client
    // the PC's user, or the state comes from a slot other than the host's: those it drops. An entrant the host has not
    // yet confirmed shows it like a viewer, one index. The host's own widget is the canonical, and the host sends this
    // when it is the holder or after it applied a report. Never relayed; a client's own copy is refused at the host's
    // receive edge. Late join: the host's widget index to the joiner, after its world-ready. LaptopTabPayload.
    LaptopTabState = 186,

    // Client to host: my player's swing hit the mirror of an entity the host owns. A creature: the client plays the
    // hit's feedback at once, a cosmetic prediction, and cancels the mirror's own body; the host judges the swing (the
    // sender's held item, its reach, its sight, the point on the target) and runs the verb on its real entity. A prop:
    // the swing runs on the client's copy, which the shove moves, and the intent carries the swing's sequence; the host
    // judges the same way and elects the sender the prop's syncer (PropSyncAnswer, kind Throw, echoing the sequence),
    // or streams the prop's own pose back when it refuses. The verb is generic (0 addDamage, 1 exploded, 2 ignite) and
    // the host judges 0 only. Never relayed; a creature's death arrives as its destroy. Late join: none -- a request
    // is an act. Trust: the id must name a live host element that is a hit target (a creature of a parked family, a basalt
    // pillar, its point judged to its body, a prop, a health wall or a nail: customWall_C and its wet and radioactive
    // subclasses, nail_C and its six subclasses, the point judged by the swing's own line trace), the damage is positive
    // and clamped to the held item's, and intents run from a bounded queue at a bounded rate.
    // HitIntentPayload.
    HitIntent = 187,
    // Host to client: an explosion the host's game ran, with its class, transform and parameters; the client
    // spawns its own copy there in the lane's scope (its own game's explosions are dissolved at birth). Never
    // relayed. Late join: none -- a one-shot cue. Trust: host-authored only (a client's copy is refused at the
    // host's receive edge); the receiver drops a malformed one and counts it. ExplosionSpawnPayload.
    ExplosionSpawn = 177,
    // CLIENT->HOST: an explosion this client's own player caused was dissolved here; the host performs it
    // natively and ExplosionSpawn carries it to every peer. Never relayed; not pre-world. A projectile's request
    // names its shot, a ShotReport's number, in shotId.
    ExplosionRequest = 189,

    // Client to host: unfold a packed sleepingbag, take a mattress off a bunk bed, or fold a
    // deployed bed. The host runs the source actor's own Blueprint; host_spawn_watcher and
    // prop_lifecycle carry the replacement birth and source death. Late join: host save plus the
    // ordinary prop snapshot. Never relayed.
    SleepingbagIntent = 190,

    // CLIENT->HOST: the ATV this client syncs exploded here and its blast was dissolved; the host judges the sender
    // is that ATV's syncer and that it has not just blown, then spawns the blast at the ATV's own `tp`, and
    // ExplosionSpawn carries it to every peer. Never relayed; not pre-world. Late join: none, a request is an act.
    // AtvExplodeRequestPayload.
    AtvExplodeRequest = 191,

    // Host to a joining client: where an OPEN swinger lid rests on the host. The game saves nothing for a
    // swinger and the container lane's connect snapshot carries only open or closed, so a joiner's open lid
    // would sit at its hinge default; the host sends each open lid's place right after that snapshot, under the
    // lane's portable key. The joiner applies it once its copy reads open (a physics teleport, zero velocity,
    // still simulating), and parks it until the key resolves and the open state has landed. A lid a remote drag
    // drives is left to that stream. Never relayed; a client's copy is refused at the host's receive edge. Late
    // join: this is the late-join answer; a joiner mid-drag or mid-coast gets this, then the live stream, then
    // the release. Same lane as ContainerState. SwingerRestPosePayload.
    SwingerRestPose = 192,

    // CLIENT->HOST: this client's player lit a prop with an igniting tool (the lighter's ignite, the torch's, the flamethrower's, the
    // toolgun's, a flare's, the sauce's; for a salt rocket also the lighter's attemptIgnite), or by a hit on a prop its own hit
    // lights (verb 2), which the client's own copy refused to run. The host judges the sender's reach and the tool its hand
    // held, then runs the same verb on its own copy; the rocket's fire() then claims the flight and EX-1 applies the
    // blast. Never relayed; not pre-world; a running client's own, never parked. Late join: a rocket lit before the
    // joiner's world is ready is a claimed row on the host, which the drive lane's world-ready answer replays.
    // PropIgniteIntentPayload.
    PropIgniteIntent = 193,

    // CLIENT->HOST: this client's player sat in an ATV's driver seat or a passenger seat, or left it. The host judges
    // the request (world-ready, key, seat, sender alive, pace, one seat at a time, the seat free, reach; for a
    // passenger seat also that the ATV has a driver) and answers every one with AtvAnswer. Never relayed; not
    // pre-world; a client sends none before its own world-ready. Late join: none, a request is an act; the rows it
    // wrote reach a joiner in the ATV's connect stamp. AtvSeatPayload.
    AtvSeat = 196,
    // CLIENT->HOST: this client's player took hold of an ATV with the grav hand. The host judges it as AtvSeat
    // (an ATV nobody sits in, nobody else carries, within reach) and answers every one with AtvAnswer. Never
    // relayed; not pre-world. Late join: none. AtvTakeoverPayload.
    AtvTakeover = 197,
    // HOST->CLIENT: the host's verdict on one AtvSeat or AtvTakeover, to its sender alone, with the seat and the
    // syncer the host holds for that ATV; the request's seq is echoed. Never relayed; not pre-world; lost only
    // with the session. Late join: none. AtvAnswerPayload.
    AtvAnswer = 198,
    // HOST->CLIENT: the host's ATV connect snapshot is complete. It follows the snapshot's AtvSpawns on one lane and
    // carries the count of distinct keys they named; the joiner then removes every ATV it holds that no AtvSpawn since
    // the previous edge named, so an ATV its save holds and the host's world does not goes. Sent at every connect
    // replay (the first world-ready announce and a world-change re-announce), and withheld when the host could not
    // walk its ATVs completely, in which case the joiner removes nothing and the host owes the edge, retried while
    // the slot is world-ready. Host-authored: refused from a client at the host's receive
    // edge; never relayed; not pre-world; a copy landing before the joiner's world is ready waits for it.
    // AtvSetCompletePayload.
    AtvSetComplete = 199,

    // One corded prop's cord-to-socket link, decided by the host. A client claims the outcome of its own player's
    // plug or unplug (op 0, client to host, never relayed); the host answers every claim with the cord's link as it
    // now stands (op 1, seq = the claim's, to the sender) and broadcasts every change of a link (op 1, seq 0); at a
    // joiner's world-ready it sends every corded prop's link, then op 2 (the seed's end). Rides the Default lane behind PropSpawn, so
    // a link never passes the birth of the prop it names. Not pre-world. CordLinkPayload.
    CordLinkState = 195,

    // CLIENT->HOST: this client's own interaction moves a prop (a keyed prop with a host eid, in no hand) and it
    // asks to be the prop's syncer, once per claim episode. The host judges the sender (world-ready, pace, the
    // prop, no hand, no host-authored row, no other syncer, reach) and answers every one with PropSyncAnswer; a
    // grant opens the row the client's PropDrivePose rows are then admitted against. Never relayed; not pre-world;
    // a client sends none before its own world-ready. Late join: none, a claim is an act (a prop a joiner finds
    // under a client's row is replayed by the drive lane's world-ready answer). PropSyncClaimPayload.
    PropSyncClaim = 201,
    // HOST->CLIENT: the host's verdict on one PropSyncClaim, to its sender alone (Granted or Refused, the claim's
    // seq echoed), or the end of a row it granted (Revoked, the ended generation). Host-authored: refused from a
    // client at the host's receive edge; never relayed; not pre-world; lost only with the session. Late join:
    // none. PropSyncAnswerPayload.
    PropSyncAnswer = 202,
    // HOST->CLIENT: developer only, read by the prop syncer drill's load arm (coop/dev/prop_syncer_drill): one of N
    // messages of a filler the host queues to the kicking client, so a drill can stand a transfer the size of a join
    // burst on the Transfer lane (a drill knob moves it to Default) ahead of the syncer's messages. Nothing
    // reads the fill; the receiver counts. Never relayed; not pre-world. DevLoadFillerPayload.
    DevLoadFiller = 204,
    // CLIENT->HOST: developer only, read by the pile deferral drill (coop/dev/pile_defer_report): a chunked blob, the
    // joiner's own report of every trash element it has bound, [u32 count] then count DevParityEntry rows, sent once
    // after its join so the host can compare each pose with its own. Dropped at the host unless the drill row is on.
    // Rides the Default lane; never relayed; not pre-world. Late join: none, a report is a reading.
    DevParityReport = 205,
    // CLIENT->HOST: developer only, read by the container join drill (coop/dev/container_parity): a chunked blob, the
    // joiner's own report of the content hash of every world container, [u32 count] then count DevContainerParityEntry
    // rows, sent once after its join so the host can compare each with its own. Dropped at the host unless the drill
    // enabled it. Rides the Default lane; never relayed; not pre-world. Late join: none, a report is a reading.
    DevContainerParity = 206,
    // HOST->CLIENTS: the host saved the world, or tried to -- the game's own save of the hosted world, by the player
    // or the autosave, written to its slot; a join's scratch capture and the save-slot menu's own writes are not.
    // While the game counts an event as running its save is refused, or with bypassEvent writes the slot without
    // gathering the world; either is a failed save, and the outcome says so (a write whose event state could not be read
    // is its own outcome: it may not have taken). A client writes no world save of its
    // own, so this is how it learns of one: it shows the chat line the host shows.
    // Host-authored: a client's copy is refused at the host's receive edge; never relayed; not pre-world. Late join:
    // none, a save is an act. WorldSavedPayload.
    // MTA precedent: CChatEchoPacket to every joined player (CPlayerManager.cpp:159). Diverges in two places: a typed
    // outcome the client renders from its own locale where MTA sends the text, and the Default lane where MTA keeps
    // chat on PACKET_ORDERING_CHAT (CChatEchoPacket.h:48-51), since a late notice is harmless.
    WorldSaved = 211,
    // HOST->CLIENTS: two players reached for one keyed prop and the host keeps the hold it saw first. A client's
    // hold of a prop the host's player holds, or that another client's hold already drives on the host, is refused:
    // the host closes that hold and tells every client, so the refused holder lets go and sends no release, and
    // every other peer drops that hold's drive. Host-authored: a client's copy is refused at the host's receive
    // edge; never relayed; not pre-world. Late join: none, a refusal is an act; a joiner gets the kept hold's
    // stream. PropHoldRefusedPayload.
    PropHoldRefused = 210,
    // HOST->ALL: a world food's temperature, ripeness and use count, sent when they move, and its poison (the two floats a
    // bite adds as an effect), which every send carries. A client's food is refused its tick at the gate, so these are its
    // values. Not pre-world. Late join: every food again at the joiner's ready edge, on the poll's budget, poison included.
    // FoodStatePayload.
    FoodState = 217,
    // CLIENT->HOST: this client's player bit a world food. Its copy ran the bite; the host takes one use off its own
    // count and the next FoodState answers. Not relayed, not pre-world. Late join: none. FoodBitePayload.
    FoodBite = 218,
    // CLIENT->HOST: this client's player threw or dropped a food it held. Its copy has the condition the hand kept, and
    // the host's new copy has none of it, so this names it once; the host writes it and its FoodState answers. Not
    // relayed, not pre-world. Late join: none. FoodStatePayload.
    FoodRelease = 219,
    // ANY->ALL: the condition of the food in this peer's hand, for the copy the others show there. A client's is
    // relayed. Sent when it moves and every few seconds while held, which is also a joiner's copy. FoodHandPayload.
    FoodHand = 220,
    // HOST->ALL: a plant's identity, place and values, at once on an edge a viewer sees and every few seconds while it changes,
    // or its end. Not relayed, not pre-world. Late join: every plant again at the ready edge. PlantStatePayload.
    PlantState = 224,
    // CLIENT->HOST: what this client's player did to a plant, its new values, its removal, a plant it planted, or its harvest of a
    // ripe crop (plant_edit::kHarvest), which the host runs so the yield is the host's. Never relayed.
    // The host judges it (coop/world/plant_edit_gate) and answers a refused edit of a plant it holds with that plant's
    // PlantState, and a refused planting with that plant's end. PlantStatePayload.
    PlantEdit = 225,
    // CLIENT->HOST: this client's player pressed the toolgun's prop-properties tool on a keyed prop, with the tool's
    // own static, frozen, active and sleep, seen from this camera point at this hit point. The host judges the sender's
    // right, a toolgun in its hand, who holds the prop and the sight, applies the tool's values through the game's
    // setter and publishes the prop's flags (PropPropsState); the client's own press is cancelled. Never relayed.
    // Late join: none -- an act; a joiner's flags come from the save and the join-window correction. Trust: the eid
    // is re-resolved by the host
    // and the origin and hit are a claim it re-traces. PropPropsIntentPayload.
    PropPropsIntent = 235,
    // HOST->CLIENT: a keyed prop's static, frozen and sleep as the host's copy holds them, read back after the tool
    // set them and the active value it applied (reason Applied, to every peer, the sender included), or the host's
    // current flags with the reason it refused a press (to the sender alone; the flags are the host's when it
    // resolved the prop, else zero). Host-authored: refused at the host's receive edge; never relayed; not pre-world. Late join: none, the save and the join-window correction carry the
    // flags (static included), the snapshot rows frozen and sleep. PropPropsStatePayload.
    PropPropsState = 236,
    // HOST->CLIENT: one decision of a Geom Octa, to be replayed into the client's own Blueprint (coop/creatures/
    // geom_octa_relay): op 0, an Aggro, the Octa took a target (the replay calls the class's event `aggro` with the
    // target's counterpart here), carrying the host's verdict count as the base; op 1, a FireVerdict, the host's
    // number n for one fire-finish and whether the Octa fires again. The Octa is the NPC element `octaEid`. Rides the
    // Default lane, so an event is ordered behind its Octa's EntitySpawn; the host sends none for an Octa whose
    // EntitySpawn it has not sent. Host-authoritative: a client's copy is refused at the host's receive edge; never
    // relayed; not pre-world. Late join: a joiner's snapshot of an Octa mid-attack carries one Aggro to that
    // slot alone, the target now and the host's verdict count as its base. Divergence from MTA, whose
    // ped is simulated by the nearest client it picks as syncer
    // (reference/mtasa-blue/Server/mods/deathmatch/logic/CPedSync.cpp:141-163): the game's AI has one simulator and the
    // host is a listen server, so the host is the only sender. GeomOctaEventPayload.
    GeomOctaEvent = 200,

    // HOST->ALL: a woodchipper of the host's, its fuel and whether it is on (op 0), when either changes and every second
    // while its fuel falls; to a joiner at its ready edge, every one (op 0, since the prop record lane
    // does not carry the class). A client's copy takes it without running the chipper. Reliable, not relayed, not
    // pre-world. WoodchipperPayload.
    WoodchipperState = 232,
    // CLIENT->HOST: this client's player poured a gas can into a woodchipper (op 1, the fuel its own copy gained) or
    // pressed its button (op 2, the state it wanted). Never relayed; the host judges it (reach, rate, the can in the
    // sender's hand, the room in the tank), does it on its chipper, and its WoodchipperState answers, to the sender alone
    // when it refused. WoodchipperPayload.
    WoodchipperIntent = 233,
    // HOST->ALL: an ATV of the host's beyond its rig -- its fuel and health, its modules, whether it is empty or broken
    // and its state sequence (op 16) -- when one of them changed, and every ATV again at a joiner's ready edge, to that
    // slot alone; the answer to a client's request, to its sender alone (op 17, the request's id, the verdict and the
    // host copy's state). A client's copy takes it. Not relayed, not pre-world. AtvHostPayload.
    AtvHostState = 240,
    // CLIENT->HOST: this client's player refuelled or repaired an ATV (op 1, 2, the gain), fitted or took off a module
    // (op 3, 4, the module's value), each with a request id, or adopted a copy holding no state of the host's and asks
    // for it (op 6, with a request id). Never relayed, never relayable; the host judges it on the game thread, writes its
    // own copy and answers every request. AtvHostPayload. The syncer's horn is no message: it rides AtvState's stateBits.
    AtvRequest = 239,
    // HOST->ALL: a placed radio's or TV's track, time, play state and mode, and a TV's channel, picture and the camera on
    // its screen, on a change and every few seconds while it plays. A track is a hash a peer looks up in its own catalog.
    // CLIENT->HOST: what this client's player changed through its interface; never relayed, the host's next state answers,
    // and an edit the host refuses is answered to that client alone, marked `refused`. Not pre-world. Late join: every
    // device again at the ready edge. MediaDeviceStatePayload.
    MediaDeviceState = 304,

    // CLIENT->HOST: this client pressed a coffee vending machine or a coffee maker (action 4), which its own copy
    // refused to run. The host resolves the device by its key, judges the sender's reach and that the key is
    // exactly one of the two classes, then runs the game's own action on its copy with the sender's puppet as the
    // player; the debit crosses by BalanceSync and the cup by PropSpawn, ordered behind it on the Default lane. Never relayed; not pre-world;
    // a press whose sender has no body on the host yet waits in its queue. Late join: none, a press is an act.
    // CoffeeActionIntentPayload.
    CoffeeActionIntent = 194,

    // CLIENT->HOST: a client asks to take a record out of a world container, to put one in, or to put on a backpack, before
    // its own verb runs (coop::props::container_act_host): a chunked blob, coop::props::container_act_wire's request. Never
    // relayed; not pre-world; rides the Default lane. Late join: a request before the sender's world is ready waits in the host's
    // queue. Trust: the host re-judges every field (the family, the container, the record's address, the reach); a
    // put's record is the client's word, bounded at the host's judge.
    ContainerActRequest = 207,

    // HOST->CLIENT: the host's answer to one ContainerActRequest: granted (the host holds the record in escrow, or room
    // in a reservation, for the sender; a backpack is already handed over) or refused with a reason.
    // ContainerActReplyPayload. Never relayed; not pre-world.
    ContainerActReply = 208,

    // CLIENT->HOST: the client's verb ran (committed) or did not (aborted), closing the host's hold: a chunked blob,
    // coop::props::container_act_wire's commit. Never relayed; not pre-world; the same lane as the request, so an act's
    // end cannot overtake its start.
    ContainerActCommit = 209,
    // HOST->ALL: a spilled liquid's decal on the host (a coffee cup, beer, wine, a gas bottle), where it landed. A client
    // makes the same decal there, so the grime lane's position key names it on both. Not relayed, not pre-world. Late
    // join: every live spill again at the ready edge, a client keeping one it already has there. SpillPayload.
    SpillState = 212,
    // CLIENT->HOST: a liquid this client's player held spilled, and its decal landed here; the client's own decal is
    // removed. Never relayed; the host checks the class and the reach and makes it, and its SpillState answers.
    // SpillPayload.
    SpillIntent = 213,
    // HOST->ALL: a bottle on the host poured, or a client's pour the host relays: each peer that did not pour it plays the
    // bottle's pour sound there. Not relayed further, not pre-world, nothing at late join. SpillPourPayload.
    SpillPour = 214,
    // CLIENT->HOST: a bottle in this client's player's hand poured. Never relayed; the host plays it and sends it on as a
    // SpillPour naming this client. SpillPourPayload.
    SpillPourIntent = 215,
    // HOST->CLIENT: where the vent crawler's crawl stands (VentCrawlStatePayload): 1 under way, with the seconds since
    // its cue, or 2 over; a crawl not begun is never sent. The cue (EventCue 102) is the live start; this is what a peer
    // that joined after it needs, so its vent, signal room door power and sounds are the host's. Sent by the join replay
    // to the joiner's slot alone. Host-authored: a client's copy is refused at the host's receive edge; never relayed;
    // Default lane, held until the joiner's world is ready (not pre-world). Late join: this is it, one message at the
    // joiner's world-ready edge when a crawl began in this world.
    VentCrawlState = 216,
    // HOST->ALL: a walking tree's random size and whether it has landed, when the host reads it at the tree's birth and
    // again at its landing (its mirror's begin play rolls its own and its movement never lands). Not relayed, not
    // pre-world. Late join: every tree again at the ready edge, to the joiner alone. AmbientTreeStatePayload.
    AmbientTreeState = 221,
    // HOST->ALL: the place of a dirt hole, a beehive branch, a picnic warp arrow or a murder kerfur's grave, once, and
    // the end of all but a hole (a hole ends by each viewer alone). A branch carries the key its nest was born with and
    // whether it holds the nest now, a grave its step, and each goes again when that changes. Not relayed, not
    // pre-world. Late join: every one again to the joiner alone, then a census-end (family 2), by which the joiner ends
    // each loaded one of these nothing named; a peer that has the number keeps what it has. AmbientFixtureStatePayload.
    AmbientFixtureState = 222,
    // CLIENT->HOST: a thing this client's own spawner rolled around its camera and did not bear: the product and the
    // place. Never relayed, not pre-world. The host judges it and makes the thing, which reaches every peer as any host
    // birth does (a sus hole by AmbientFixtureState). A refused intent loses that roll. Nothing at late join (what the
    // host made is a joiner's world). SpawnerRollIntentPayload.
    SpawnerRollIntent = 223,
    // HOST->CLIENT: a cremator's `isActive` after its handle finished (the lever run is on or off), keyed by the
    // cremator's lane key. The receiving copy drives its own handle to match once it is at rest. Host-authored: a
    // client's copy is refused at the host's receive edge; never relayed; Default lane, not pre-world (a pre-world
    // copy waits for its index). Late join: the connect snapshot sends every indexed cremator's state to the
    // joiner's slot at its world-ready edge. KeyedTogglePayload.
    CrematorState = 226,
    // CLIENT->HOST: my player pressed this cremator's handle, which the client's own copy refused to run. The host
    // resolves the cremator by its key, judges the sender's reach and that its own handle is at rest, and pulls its
    // lever; the run reaches every peer as CrematorState. Never relayed; Default lane, not pre-world; a press whose
    // sender has no body on the host yet waits in its queue. Late join: none, a press is an act. KeyedTogglePayload;
    // its action is the state the press wants (1 on, 0 off) for the handle, and 2 open or 3 shut for the fuel valve; the host
    // refuses a press whose state already holds, or that comes while its own handle moves.
    CrematorIntent = 227,
    // HOST->OWNER: a cremator on the host hurt this peer's puppet, and the peer's own machine applies it to its own
    // player. Verb 0 is the machine's damage call (the owner decides the amount: the Blueprint's own split on its
    // health), verb 1 its ignite (igniteSeconds, clamped by the receiver); a fire or a burning creature on the host that reaches the puppet sends the ignite
    // too, with an empty key. The key is the cremator's lane key, which
    // the owner's copy resolves. Host-authored: a client's copy is refused at the host's receive edge; sent to one
    // slot, never relayed; Default lane, not pre-world. Late join: none, a hit is an act and the machine hits again
    // each second. PROVISIONAL number, final at landing. CrematorHitPayload.
    CrematorHit = 228,

    // HOST->CLIENT: what a verb the host ran on a client's behalf showed or played on the host, refused there and
    // sent to that client alone for its own machine to show: a hint (lib_C::addHint), a glossary entry
    // (lib_C::addGloss) or a 2D sound (PlaySound2D) (coop::requester_feedback). Host-authored: refused at the
    // host's receive edge; never relayed; not pre-world; the Default lane. Late join: none, an act sent to its
    // requester, not state. RequesterFeedbackPayload.
    RequesterFeedback = 229,

    // HOST->CLIENT: the host's answer to a KerfurCommand it judged and did not run at once -- refused, with the
    // reason as an enum the client words itself, or waiting for the host's body of its sender -- or that ran on the
    // disc it carried and took it (consumed-held: the client destroys its own). Names the request by the id the
    // client sent. Host-authored: refused at the host's receive edge; never relayed; not pre-world; the Default
    // lane. Late join: none, an act sent to its requester, not state. PROVISIONAL number, final at landing.
    // KerfurCommandAnswerPayload.
    KerfurCommandAnswer = 234,
    // CLIENT->HOST: whether this client's player has a walking mannequin's copy on screen, a LEVEL for every copy it has, sent for
    // a new copy at once and then on each change; a copy's end takes back a "seen". The host answers the walker's own gaze reads
    // true while a living client within reach says "seen". Never relayed, not pre-world, nothing at late join (a joiner judges
    // its copies as it binds them). WalkerSeenPayload.
    WalkerSeen = 230,
    // HOST->ALL: a walking mannequin of the host's: whether it stands still (`looking`) and the player it hunts, sent at its
    // claim, on each change of either and again to a joiner alone at its ready edge. A client holds one for a copy not here yet and
    // applies it at the copy's birth. Not relayed, not pre-world. WalkerStatePayload.
    WalkerState = 231,
    // HOST->ALL: the host's base computer shorted (a liquid on it, the host's own or a client's it judged): every client
    // runs its own copy's shortCircuit, which sparks and then puts the base on solar power (`on` 1). Never relayed, not
    // pre-world. Sent again to a joiner alone at its ready edge when the host's desk is still shorting, and to a refused
    // or redundant asker alone with the host's own flag (`on` 0: it does not short). DeskShortPayload.
    DeskShortState = 243,
    // CLIENT->HOST: this client's liquid reached its copy of the base computer, whose own call the gate cancelled. The host
    // checks the sender's world, that it is alive, its reach and its budget, and runs its own desk's shortCircuit, whose
    // DeskShortState answers every client. Never relayed. DeskShortPayload, `on` always 1.
    DeskShortRequest = 244,
    // HOST->ALL: the cargo lift's direction (cargoLift_C's `dir`, the base's elevator) after a press, keyed by the lift's
    // level-export name. Host-authored: a client's copy is refused at the host's receive edge; never relayed; not
    // pre-world (a pre-world copy waits for its index). A client presses its own copy to the direction, once that copy
    // has stopped. Late join: the connect snapshot sends every indexed lift's direction at the joiner's world-ready edge.
    // KeyedTogglePayload; its action is the direction (1 up, 0 down).
    CargoLiftState = 241,
    // CLIENT->HOST: a client pressed the cargo lift's call button; its action is the direction the press wants. The host
    // resolves the lift by its key, judges the sender's reach and that its own lift is not moving, and presses it; the
    // run reaches every peer as CargoLiftState. Never relayed; not pre-world; a press whose sender has no body on the
    // host yet waits in its queue. Late join: none, a press is an act. KeyedTogglePayload.
    CargoLiftIntent = 242,
    // HOST->CLIENT: the black orb's encounter (npc_orborb_C), which the host judges (coop/creatures/orb_authority).
    // Begin, to every client: the host's orb began its encounter, and each client's copy runs its own begin. Death, to
    // the toucher alone: the orb caught that player, whose machine answers the run's end as a death. Never relayed; not
    // pre-world (a Begin for a copy not yet made is dropped). Late join: none is owed. The encounter is about 5.1 s (the
    // timeline's last key is at 5.0 s, then the end's own 0.1 s delay) and a copy born inside it stands still with no
    // fade until the host's destroy takes it; MTA replays no one-shot event to a joiner (CGame.cpp Packet_ExplosionSync,
    // the join stream carries elements only). Host-authored: a client's copy is refused at the host's receive edge.
    // OrbEventPayload.
    OrbEvent = 258,
    // HOST->CLIENT: the gamemode's ambient UFOs (coop/world/ufo_sync). A path, to every client after the UFO's
    // WorldActorSpawn: what the host's copy rolled at its birth (a ball's turn and two ends, a boo's flight spline in
    // chunks of 16 points), written over the client copy's own roll so every copy flies one path. MidasRun, to every
    // client: the host's level-placed Midas UFO took off, and each client's own runs its flight. Never relayed; not
    // pre-world (a path for a copy not yet made waits ten seconds). Late join: the host sends the path of every UFO
    // still flying and the Midas run while it lasts. Host-authored: a client's copy is refused at the host's receive
    // edge. UfoEventPayload.
    UfoEvent = 259,
    // HOST->ALL: a robot cleaner (prop_roomba_C) of the host's switched on or off (coop/props/roomba_sync), when its
    // `active` changes and to a joiner at its ready edge; a client's copy takes it through the cleaner's own `use`. While
    // it runs, the host's copy drives and its pose rides PropDrivePose. Never relayed; not pre-world. RoombaPayload.
    RoombaState = 245,
    // CLIENT->HOST: this client's player pressed a robot cleaner's switch (action 5); `active` is the state it wants.
    // The host judges the sender's reach and presses its own cleaner, whose RoombaState answers. Never relayed.
    // RoombaPayload.
    RoombaIntent = 246,
    // HOST->ALL: a state family's prop (coop/props/prop_act_state: the treasure chest, the bee box, the switches) whose state a verb or its
    // own tick changed, or that the host expressed with a state past its class's default; to a joiner, every live prop of
    // every state family at its ready edge (`join`); to one asker, the state of a commit it aborted or of a press that changed nothing,
    // and to a client whose report of kind 19 it refused. A client writes it
    // through its family's own `write` and holds one for a copy not bound yet. CLIENT->HOST: kind 19 alone, a prop's health that
    // the client authors (the family's `acceptReport` judges it); the host relays an accepted one to every other client. The
    // receiver refuses a kind no family owns, bytes the family's `valid` refuses (its exact length among them), a join snapshot of an event, and a
    // non-zero pad. A state is keyed by its kind: a class has one level kind and any number of event kinds. The wire is 8 bytes and `len`
    // bytes of the family's state.
    // PropActStatePayload.
    PropActState = 358,
    // BOTH WAYS, DEV: a drill's reliable ordered marker (coop/dev/drill_marker), so a verdict can be decided at the point
    // after which the lane's own earlier messages have landed: what the sender sent on this stream before the marker has
    // been received before it. Dropped by the receiver unless a drill row is on (said once); never relayed; not
    // pre-world; no late join. DevDrillMarkerPayload.
    DevDrillMarker = 316,
    // HOST->ALL: an open container's contents (the keys of the props its itemsInside lists) and whether it can be held
    // and collected, when any changes, and every container again to a joiner at its ready edge. A client's copy writes the
    // flags and the list and glues the props as the container's own glue does, once every listed prop is here. A chunked
    // blob on the Default lane (a body past the blob ceiling is logged on the host and not sent). Host-authored: refused
    // at a client from any slot but 0 and dropped on the host; never relayed; not pre-world. See kGarbageBinVersion.
    GarbageBinState = 262,
    // CLIENT->HOST: a prop with a break body of its own (a container, a barrel, a present) that this client authors (it
    // holds it, threw it or syncs it) took a lethal impact or fire here, which the client cancelled: op 1, the request;
    // the host breaks its own copy by the same lethal call, so what the break makes is the host's. Or the client's
    // hacksaw is about to complete a cut (sawn): op 1 asks the host to make it,
    // and the host does the whole completion on its own prop. HOST->the requester alone: op 2, the host's refusal with
    // its reason; op 3, the cut is made, and the client's saw ends it. Never relayed. Late join: none, a break is an act.
    // ContainerBreakPayload.
    ContainerBreakRequest = 263,
    // CLIENT->HOST: a photo this client's player took, its camera's place and flash (coop/photo/photo_flash_sync); the
    // host shows it and sends it on as EventCue 139 or 140. Never relayed; not pre-world. PhotoFlashAskPayload.
    PhotoFlashAsk = 347,
    // CLIENT->HOST: a craft this client's player picked at a workbench, its own run refused (coop/props/craft_sync); the
    // host judges it and runs the bench's own craftItem, whose destroys and spawns the prop lanes carry. Never relayed;
    // not pre-world. CraftAskPayload.
    CraftAsk = 319,

    // HOST->ALL: a recipe the host's save learned (saveSlot_C::addRecipe), which each client's own save slot takes, as its
    // crafting book shows it; to a joiner, every learned recipe at its world-ready, on top of the save it was admitted with
    // (coop/props/craft_sync). Never relayed; not pre-world. CraftRecipePayload.
    CraftRecipe = 320,


    // CLIENT->HOST a check of this client's player's metal detector, HOST->ALL its own or a client's it passed on
    // (coop/props/detector_sync): the hit, its normal, the strength and whether anything was found. Not pre-world.
    // DetectorPulsePayload.
    DetectorPulse = 356,
    // HOST->ALL: a cremator's fuel, its fuel valve and whether its nozzle stands in a can (coop/interactables/cremator_fuel),
    // sent when the machine's own updPour, pourOut or burning tick changed one past a step, or a burn ended; to a joiner, every cremator. A
    // can the pour filled travels as its own record (prop_save_data), not here. Never relayed; not pre-world.
    // CrematorFuelPayload.
    CrematorFuel = 349,
    // CLIENT->HOST: the pour blobs this client's tipped bucket spawned in its world, their place and velocity, which the
    // host spawns itself (coop/props/bucket_pour). Never relayed; not pre-world. BucketPourAskPayload.
    BucketPourAsk = 329,

    // CLIENT->HOST: water a client's bucket copy took or lost on its own -- the game's fill while the bucket is carried,
    // the tipped rim's cut -- which the host's rows would otherwise overwrite within a tick (coop/props/bucket_own_water).
    // The host judges it (coop/props/bucket_level_judge) and answers the sender alone with its row flagged kBucketAnswer.
    // Never relayed; not pre-world. BucketLevelAskPayload.
    BucketLevelAsk = 330,

    // Client to host: this client's work on an ATV's wheels or spare (atv_part's op): a wheel unbolted, a held wheel
    // fitted or stowed as the spare, the spare taken, a wheel a hit knocked off the copy this client syncs. The client's
    // own body is cancelled; the host judges the sender (world ready, the ATV known, within reach, the tool or the part in
    // its hand, the ATV's own state; for a wheel knocked off, that it syncs the ATV) and runs the change on its copy,
    // so the part's birth and the presence in AtvState cross as the host's. A refused fit or stow is refunded as a prop
    // beside the sender. Never relayed; not pre-world. Late join: none, a request is an act. AtvPartIntentPayload.
    AtvPartIntent = 274,

    // Host to the clients, and to a joiner at its connect replay: the steps of one kitchen oven's repair that come
    // before its wiring, as a mask of the four screws out and the lid off. The bits are never cleared, so a receiver
    // raises on its own repair screen every bit it lacks. Client to host: the steps the client's screen holds, an ask:
    // the host judges the oven, the sender's reach of its switch box and the game's order (the lid needs four
    // screws), records what it grants and sends the record to every client but the asker. Never relayed.
    // OvenProgressStatePayload.
    OvenProgressState = 275,
    // A 3D printer's print and the object it prints (coop/props/printer_sync), VOTV-MP/Multivoid#49. The host prints
    // what it wants. CLIENT->HOST: this client's player asked its copy of a printer to print a model (PrintAsk); the
    // host judges it. HOST->ALL: a printed object, its key, model, light, bites and where it is, at its print, at a
    // change, when it comes to rest moved and every one to a joiner; or that it is gone (PrintedState). CLIENT->HOST: this
    // client's player toggled a printed object's light or bit it (PrintedIntent). Whether a held printed object rides the
    // held-prop stream by its element id has not been measured.
    // Never relayed. Not pre-world. PrintAskPayload, PrintReplyPayload, PrintedStatePayload, PrintedIntentPayload.
    PrintAsk = 287,
    // HOST->CLIENT: the host's answer to one PrintAsk, to the asker alone: that its job started, or why it did not
    // (PrintReply, PrintReplyPayload); the client shows it as the game's hint.
    PrintReply = 288,
    // HOST->ALL: a printer's job ended: the printer, the job, why, and the object it printed by its element id
    // (PrinterJobEnd, PrinterJobEndPayload). A client's mirror of the job ends once that object is bound there.
    PrinterJobEnd = 289,
    // HOST->ALL: a printer began a job: the model, its hash and bounds, the print colour, and where the printer's mesh
    // sits (PrinterJob, PrinterJobPayload). To a joiner, each running job, with the printer's live state in its resume
    // fields. Never relayed; not pre-world. The job's state then rides MsgType::PrinterProgress.
    PrinterJob = 290,
    PrintedState = 291,
    PrintedIntent = 292,

    // One large reliable transfer, either direction, of any registered type (coop/net/bulk). All three ride the
    // Transfer lane in order, are never relayed, and are pre-world. BulkBegin names the stream (id, type, sizes, CRC,
    // 44 bytes of meta); BulkChunk carries a numbered piece of it; BulkEnd closes it, from the sender (an abort) or
    // from the receiver (its one answer per stream: applied, or why not). The route is the session's net-thread
    // divert: none of the three enters the reliable inbox. BulkBeginPayload, BulkChunkHeader, BulkEndPayload
    // (bulk_wire.h).
    BulkBegin = 293,
    BulkChunk = 294,
    BulkEnd = 295,

    // Client to host: one cheat a player asks for -- spawn items, add or remove points, fire a game event -- which the
    // host runs only for a sender who holds the cheats right (coop/cheats/cheat_rights: the setting
    // net.allow_player_cheats and the node multivoid.dev.local.cheats). The host judges everything (the sender's
    // right, the item, the target, what a player may fire or spawn, a rate) and the world is written by
    // the host alone; a client never acts on its own request. Answered by CheatResult to that client alone. Never
    // relayed. Late join: none (a request carries no state). Pre-world: not sent (the client's menu offers none before
    // its world is announced); one that arrives is dropped by the host without work or answer. CheatRequestPayload.
    CheatRequest = 276,

    // Host to one client: what the host did with its CheatRequest (CheatReason). Never relayed. Late join: none. Trust:
    // from the host alone. CheatResultPayload.
    CheatResult = 277,

    // Client to host: this client's crowbar pry of a plank, a radiator or a security TV, asked instead of run (its own
    // crowbarOpen is cancelled). The host judges the sender (reach, a crowbar last held, the prop's class and whether it
    // is still stuck), runs the pry on its copy and tells everyone with PryState; a refused ask is counted and said on
    // the host and gets no answer, since the asker's copy never moved. Never relayed; not pre-world. Late join: none, a
    // request carries no state. PryAskPayload.
    PryAsk = 278,

    // Host to all clients: a pried prop's state, the whole of it each time -- whether it is pried and which of a hanging
    // prop's four joints the host has broken. A receiver applies the difference to its own copy. Never relayed; from
    // the host alone. Late join: a joiner's prop row carries the same two values (PropSpawnPayload physFlags kPried
    // and pryMask), and PryState follows for what breaks after. PryStatePayload.
    PryState = 279,

    // HOST->ALL: a GPU mining rig's (prop_miner_C) GPUs, slots, coolers, points, heat and whether it is powered
    // (coop/props/miner_sync), when one changes (the points and heat alone at most once a second) and to a joiner at its
    // ready edge; a client's copy writes them and repaints through the rig's own `upd` and `plugged`. Op 1, HOST->the
    // asking client: the host's answer to its ask, with the reason in `pad` (kMinerReason*; an ask dropped for its budget
    // gets none); a refused ask is followed by the host's op 0 for that rig, which overwrites what the client's copy did.
    // Never relayed; not pre-world.
    // MinerPayload.
    MinerState = 247,
    // CLIENT->HOST: this client's player used a GPU, a cooler or scrap metal on a rig (op 2, spent on the client's copy
    // first) or claimed its points (op 3). The host judges the sender's hand, budget, body and reach and runs its own
    // rig's `upgrade` or claim, whose hints go to the asker; a use it refuses gives the item back beside the sender. A
    // rig's record from a client is judged by the record lane's own gate (miner_sync). Never relayed. MinerPayload.
    MinerIntent = 248,

    // HOST->ALL: a dingus is found (coop/props/dingus_sync): its save key, to every world-ready client, the finder
    // included (the finder's own set is written only by this message), and to a joiner inside its snapshot. A receiver adds
    // the key to its found set and marks its live copy under it found; a copy bound later is marked at its bind. Never
    // relayed; not pre-world. Late join: the host sends every key of its set. DingusFoundPayload.
    DingusFound = 280,

    // CLIENT->HOST: a dingus this client found on its own copy (its `touch` ran), by save key. The host judges the
    // sender (world-ready, alive, a budget, in reach of a live dingus copy under that key); an accepted report becomes
    // the host's own DingusFound, a refused one is counted and said on the host and gets no answer. Never relayed; not
    // pre-world. Late join: none, a report carries no state. DingusReportPayload.
    DingusReport = 281,
    // The basement flood (coop/world/flood_sync): a burst pipe's state and a flood volume's level, the host's, to every
    // client when one changes and to a joiner (FloodState); a client's repair of a pipe, to the host, which judges it and
    // mends its copy (FloodIntent). Not pre-world. FloodPayload.
    FloodState = 285,
    FloodIntent = 286,
    // Client to host: this client's player took an ATV or the witch broom from the spawn menu (atv_spawn_ask). The
    // client's own ATV is removed and the host, judging the sender (world ready, the place within 20 m of its
    // body, one ask per 3 s), spawns the ATV there, which the ATV lane's AtvSpawn brings to every peer, the asker's
    // included. Never relayed. Not pre-world. Late join: none, an ask is an act. AtvSpawnAskPayload.
    AtvSpawnAsk = 305,

    // CLIENT->HOST: what this client's sponge or pressure washer took off the dirt of an ATV it does not sync
    // (coop/interactables/atv_wash). The host judges it and lowers its own copy; HOST->CLIENT, to the ATV's syncer alone,
    // when a client syncs it: a client's wash the host passed, or the host's own; to a client whose wash it judged and
    // refused, the dirt its own copy holds. Not pre-world. AtvWashPayload.
    AtvWash = 641,
    // How clean a sink, a toilet or a shower is (coop/interactables/surface_wash). CLIENT->HOST: what this client's own body
    // changed, above 0 a wash, below 0 a toilet's use, which the host judges; HOST->CLIENT: the value the host holds. Never
    // relayed; not pre-world. SurfaceWashPayload.
    SurfaceWash = 642,
    // An Omega's outfit and its pat (coop/creatures/kerfur_dress_sync). HOST->ALL (272): an Omega's whole `drip` outfit, at
    // each change of it and to a joiner for every Omega (none at a registration: no game route dresses an Omega before it
    // registers), and a pat to show (flags bit 0, the outfit riding along). CLIENT->HOST (273): this client's player patted an Omega; a client's put-on and
    // take-off of an outfit item ride PropActRequest. Not pre-world. KerfurDressPayload (272), KerfurDressPatPayload (273).
    KerfurDressState = 272,
    KerfurDressIntent = 273,
    // A world bucket's water, a concrete bucket's concrete and a cement bag's units (coop/props/bucket_sync). HOST->ALL: rows of
    // the host's water buckets (the mop bucket among them), concrete buckets and cement bags that changed, and every one to a
    // joiner at its world-ready. A client's verbs on them ride PropActRequest (families 6..11). Not pre-world. BucketStatePayload.
    BucketState = 283,
    // A sound the game played at a place on one machine alone (coop/world/sound_relay), named by its index into the sound
    // table (coop/world/sound_catalog): a sound of a player's own (its melee hit, its held item, its body, what it works
    // on) or of the host's world (the knock, the bell, the sparks). BOTH WAYS, and not relayed: a client's is an ask to
    // the host (its own player's, where its body is), which judges it (coop/world/sound_judge) and, when it holds, plays it and sends it to every
    // other client; the host's own goes to every client, which plays it as it stands. Not pre-world. Late join: none, a
    // sound is a one-shot. SoundAtPayload.
    SoundAt = 282,

    // Host to one joining client, at its connect replay (coop/building/building_snapshot): the walls, nails, posters and
    // rugs the host holds, each named by its save key, and the pieces its save held that the host has lost
    // since. op 0 piece: one the host holds now, with its element id, the key it carries, the key it was found with
    // (the same unless the host made it unique) and its class; the joiner binds its own copy of it to that id. op 1
    // gone: the joiner's save held a piece under this key that the host no longer holds; the joiner destroys its
    // copy. op 2 end: the last op of the replay for the slot. Every piece the host holds is sent at every replay.
    // Never relayed; refused from a client; not pre-world. Late join: this is it. BuildingSnapshotPayload.
    BuildingSnapshot = 300,

    // Host to every ready client (and to a joiner behind its join gate), as chunked blobs (coop/net/blob_chunks), one
    // op per blob (coop/building/building_state): a wall, poster, rug or nail is born (op 1: its element id, key, class and
    // record, the record carrying the transform), its record changes (op 2, the record again), or it is destroyed
    // (op 3); a join sends op 2 after each piece of BuildingSnapshot, which carries the identity; ops 4 and 5 are dev
    // marks the building state drill sends and a peer accepts only while that drill is on. A birth and a state carry
    // whether the host's wall took damage since it loaded, which decides the crack a client shows, and a nail's the
    // element ids of its two ends and its attachment, with its transform relative to it. Never relayed; refused
    // from a client; not pre-world. Late join: the join's op 2 per piece, before BuildingSnapshot's end. kBuildingState*.
    BuildingState = 301,
    // A portable generator's fuel and on/off (coop/interactables/generator_sync): the host's, to every client when one
    // changes (a pour, a switch, the burn's switch-off) and to a joiner (GeneratorState); a client's pour or start/stop
    // press, to the host, which judges it and runs it on its copy (GeneratorIntent). Not pre-world. GeneratorPayload.
    GeneratorState = 270,
    GeneratorIntent = 271,

    // Client to host: this client's shovel or rake scooped a trash pile or dug a murder kerfur's grave, asked instead
    // of run (its own turnIntoScrap or digOut is cancelled). The host queues the ask per sender and judges it (a live
    // asker holding a shovel or a rake, in reach of a live pile or grave) and runs the pile's turnIntoScrap or the
    // grave's digOut on its own. Never relayed; not pre-world. Late join: none, an ask is an act. ScoopAskPayload.
    ScoopAsk = 303,
    // HOST->ALL: a finished garden hose of the host's, as its own save record, when it is new or changed, or its key once
    // when it went. A client lays it on its copy, tied to its faucet and sprinkler. Not relayed, not pre-world. Late
    // join: every hose again at the ready edge. BlobChunkPayload: [u8 op 1 state | 2 gone | 3 answer][wstr key][record if
    // state or answer]. An answer is a state the host sends to the one client whose route it refused, which that client
    // lays whatever it changed since; a refusal of a key the host holds no hose under is answered with a gone.
    GroundHoseState = 312,
    // CLIENT->HOST: a hose this client's player finished laying or changed (op 1, its record), or took up (op 2). Never
    // relayed; the host lays or takes up its own and its next GroundHoseState answers. BlobChunkPayload, op 1 or 2 as
    // above (an answer op from a client is malformed).
    GroundHoseIntent = 313,
    // HOST->ALL: a base door's two leaves where the host's addDamage left them (coop/interactables/door_dent_sync); to a
    // joiner, every door sent. Never relayed; not pre-world. DoorDentStatePayload.
    DoorDentState = 348,
    // HOST->HOLDER: what the host counts of one item the player owns, by the item's key: its contents set (the held item
    // and the inventory record of that key), or a pour the host did not take given back to the item in the hand. Sent when a
    // spend paid less than the client reported, when a seed bounded a claim, and again at the holder's world-ready edge. Never
    // relayed; not pre-world (it assumes the holder's world). Late join: the world-ready replay of the holder's corrected keys.
    // ItemContentStatePayload.
    ItemContentState = 352,
    // CLIENT->HOST: a shot this client's gun fired (coop/shots): the gun's row, the shot's number, the origin, direction and
    // end the gun read for itself, and the hits its own body counted, one entry per target (at most 5 here; the rest follow
    // as ShotHit). An RPG carries its launch rotation in end. The host judges the shot, then sends ShotCue.
    // Client-authored: taken on the host only. Never relayed; not
    // pre-world. Late join: none, a shot is an act. ShotReportPayload. MTA's bullet packet is reliable at medium priority
    // (CBulletsyncPacket.h:35) and its projectile packet reliable, high and sequenced (CProjectileSyncPacket.h:23); the
    // shot kinds ride the default reliable lane, with no lane row, for both.
    ShotReport = 359,
    // CLIENT->HOST: more hits of a shot already reported, or hits a shot actor counted after its body ended, by the shot's
    // number (at most 6 per message), or the RETIRE of an RPG rocket or sticky bomb without its blast (bit 0, no entries).
    // Same direction, relay and late-join answer as ShotReport. ShotHitPayload.
    ShotHit = 373,
    // HOST->CLIENTS: a judged shot as the host accepted it, so each peer shows it: the shooter's slot, its row and number,
    // and the origin, direction and end. SPENT ends a copy after a blast decision or RPG retirement. An RPG carries its
    // rotation in end; RPG_REPLAY seeds a viewer at the current pose. Host-authored; never relayed or pre-world.
    // A late joiner gets active RPGs; other shots are transient acts. ShotCuePayload.
    ShotCue = 374,
    // HOST->CLIENT: one grime decal's element id bound to its class, its place and its turn, with the value it holds now
    // (coop/interactables/grime_decal_host). Sent to every live slot when the host mints the element, and as the rows of a
    // joiner's drain; the client binds the id to a decal of its own world by class and place, taking the one turned the same
    // way where decals share a place. Host range ids only; never relayed; not pre-world. Late join: the drain is the join's
    // answer, a row per element. DecalBindPayload.
    DecalBind = 379,
    // HOST->CLIENT: the last row of a joiner's drain has been sent, behind every element minted since the joiner's world-ready
    // edge; the client may sweep the decals the host no longer holds (coop/interactables/grime_decal_client). Never relayed;
    // not pre-world. DecalDrainDonePayload.
    DecalDrainDone = 380,
    // HOST->CLIENT: the host's buried-item mounds and the holes dug in them (coop/world/bury): one mound's row (its lane-local id,
    // class, place, name and the buried prop's eid), its end, its pull-out, and the end of a joiner's drain of every mound the host
    // holds; then one hole's birth (its id, class, matType, place, rotation, scale and age), its end, and the end of the drain of
    // every hole. The first byte of the payload is the op (bury_op); BuryMoundRowPayload, BuryHoleBornPayload, BuryIdPayload,
    // BuryDrainDonePayload. Never relayed; not pre-world. Late join: the drain is the join's answer, a row per held mound and its
    // drain-done, then a row per living hole and its drain-done.
    BuryState = 381,
    // CLIENT->HOST: a client's dig, use of a hole, or shovel throw (coop/world/bury). A dig: the hole its own game made for its own
    // shovel or rake, named by its class, its matType and its place, under a request id an answer names; the host judges it (the hand,
    // the reach, the pace, the count, the ground) and, on a grant, makes the hole itself from its own trace of the ground: the host's
    // hole is the effect, and no answer is sent. A use: the hole a client's player used its held item on, by the host's hole id and a
    // request id; the item's record follows as BuryCarry chunks under the same request id, and the host runs the hole's own verb with
    // a copy of it in the puppet's hand. A throw: the dirt a client's shovel holds, thrown by the game's own throwShovelItem, which the
    // client cancels; the ask carries the spawn transform and the velocity the game computed, and the host spawns the dirtball itself.
    // A dirtball that meets a hole meets the host's hole by the host's own physics, so no ask names a ball. The first byte of the
    // payload is the op (bury_ask_op); BuryDigAskPayload, BuryUseAskPayload, BuryThrowAskPayload. Never relayed; not pre-world. Late
    // join: none, an ask is an act; the holes it made reach a joiner as the drain's HoleBorn rows.
    BuryAsk = 382,
    // HOST->CLIENT: the host's answer to one BuryAsk, by its request id: a refusal and its reason (bury_reason), which the client says
    // as fixed text, or that the hole's verb took the held item (consumed), on which the client destroys the item it pledged. The
    // first byte of the payload is the op (bury_answer_op); BuryRefusedPayload, BuryConsumedPayload. Never relayed; not pre-world.
    // Late join: none, an answer names a request of this session.
    BuryAnswer = 383,
    // CLIENT->HOST: the held item's record of one BuryAsk Use, as BlobChunkPayload chunks (coop/world/bury/bury_use_wire): the blob is
    // one prop record in coop/props/prop_record_wire's form, and blobSeq is the Use ask's request id, which joins the tail to its ask on
    // the host. Ordered after its ask on the Default lane. Never relayed; not pre-world. Late join: none, a tail names an ask of this
    // session.
    BuryCarry = 384,
    // HOST->CLIENTS: a hosted effect's look (coop/shots/shot_effect.h): the host made an effect row's effect on the prop
    // `targetEid` (the zero-g gun's floating component), and the prop's component exists only where it is added, so each peer
    // adds its look to its own copy: the row, the shooter's slot, the shot's number and the prop's element id. Host authored: a
    // client's copy is refused at the host's receive edge. Sent to the clients whose puppet is near the shot's origin and to the
    // shooter, whose own add was refused. Never relayed; not pre-world. Late join: none, the look is transient and the prop's
    // state arrives by its own lanes. ShotEffectPayload.
    ShotEffect = 385,
    // HOST->CLIENTS: one custom picture the host shows, as a row of the host's picture table: the list and file name it
    // lives under on the host, the SHA-256 of its normalised PNG and that PNG's size (coop/custom_picture/
    // custom_picture_names). Sent when the host's encode of the entry lands, and to a joiner at its world-ready, never
    // while it loads (not pre-world). A row of an existing list and name replaces it (the host's refresh). A client keeps at
    // most 256 rows. Host authored: a client's copy is refused at the host's receive edge; never relayed. Late join: the
    // rows are the answer. PictureIdPayload.
    PictureId = 442,
    // CLIENT->HOST: a file of custom content the client lacks and asks for, by its kind and its SHA-256; the host answers with
    // its bytes on the File bulk type, to that slot alone, or denies it. A second ask for a file queued for the slot, one past
    // the slot's 32 waiting and one of an unknown kind are dropped; one for a file on its way is served once that is delivered
    // (coop/content_fetch). A client has at most 4 outstanding. Never relayed; not pre-world. FileWantPayload.
    FileWant = 443,
    // HOST->ONE CLIENT: the host will not answer that client's FileWant (it does not give the file out, no longer keeps it, or
    // the sender could not send it), with the file and why (FileDenyWhy). Source's INetChannel::DenyFile (inetchannel.h:48), delivered as
    // FileDenied (inetmsghandler.h:41) beside FileReceived. Host authored: a client's copy is refused at the host's receive
    // edge; never relayed; not pre-world. FileDenyPayload.
    FileDeny = 444,
    // HOST->CLIENTS: one draw on the bay window's dirt render target, numbered in the host's order (WindowDrawPayload): the dirt
    // splotch the host's timer rolls, a dab of any sponge the host's window took (held, thrown or a client's, replayed there), each
    // carrying the draw's own place, size, rotation and brush scalars. A client draws it in seq order inside the window's canvas
    // session, skipping its own predicted dab by {origin slot, client seq}; a gap in the seq asks for the window's picture.
    // Host authored: a client's copy is refused at the host's receive edge; never relayed; not pre-world. WindowDrawPayload.
    WindowDraw = 445,
    // CLIENT->HOST: my window is behind its stream (a gap in the seq, or too many draws waiting): send me its picture (WindowWantPayload). The host
    // answers on the picture lane (object-content kind 3) to that slot alone, at most one in 5 s per slot, a repeat dropped and counted. Never
    // relayed; not pre-world. WindowWantPayload.
    WindowWant = 446,
    // CLIENT->HOST: mark this point for everybody (PingAskPayload). The host takes one per player per 4.5 s, drops a point that is
    // not a world point, and sends Ping to every client, the asker included. The message names no slot: the connection does.
    // Never relayed; not pre-world.
    PingAsk = 447,
    // HOST->CLIENTS: a player's mark: the slot and the point (PingPayload). Every peer shows it for a few seconds; a joiner gets no
    // live one. Host authored: a client's copy is refused at the host's receive edge; never relayed; not pre-world.
    Ping = 448,
    // CLIENT->HOST: the signature of the sender's build claim (BuildSignaturePayload), sent right before its Join on the
    // Join's lane; a build with no signature sends none. The host takes one per connection, ahead of the Join, and checks it
    // against the Join's hash and its own game target and build number. Never relayed; pre-world.
    BuildSignature = 449,
    // HOST->ONE CLIENT: a word to a player about their own mute on this server (MuteNoticePayload): muted, a line
    // of theirs refused, lifted, or a new name held. Stateless, one feed line: who is muted is the roster row's. Host
    // authored: a client's copy is refused at the host's receive edge; never relayed; not pre-world.
    MuteNotice = 450,
    // HOST->CLIENTS: a guest's cheats, told as one line a run (CheatNoticePayload), which every peer words in its own
    // language. Sent while chat.player_cheats is on, to every world-ready client but the one who cheated; a joiner gets no
    // earlier one. Host authored: a client's copy is refused at the host's receive edge; never relayed; not pre-world.
    CheatNotice = 451,
    // HOST->ONE CLIENT: a coloured wisp touched this player's puppet (WispTouchPayload): the client runs the touch of
    // its own copy of that wisp on itself (coop/creatures/wisp_touch). An event, never re-sent: a joiner's puppet is
    // served only once its world is ready. Host authored: a client's copy is refused at the host's receive edge; never
    // relayed; not pre-world.
    WispTouch = 452,
    // HOST->ONE CLIENT, no payload: every file of custom content this host offers has been announced to it, the rows of the
    // join and what was announced to all since. The client's window about that content waits for it (coop/content_policy/
    // host_list). Host authored: a client's copy is refused at the host's receive edge; never relayed; not pre-world.
    ContentListEnd = 453,
    // CLIENT->HOST: whether the scene of the white or black wisp that touched this player is on (WispTouchAnswerPayload);
    // sent for each such touch, and again when a begun scene ends without the leave. The host keeps the wisp for this
    // player until a "no", its end or this player's leave, which takes the wisp when the last word was "yes"; an answer
    // still queued as the link closes is lost, and the wisp stays. Never relayed; not pre-world.
    WispTouchAnswer = 454,
    // HOST->CLIENTS: a printer model this host made into one file: the model folder's hash, which jobs and printed objects
    // carry, and the file's SHA-256 and length (PrinterModelRow, PrinterModelRowPayload). To all when the file is made, to
    // a joiner before its printed objects. The file is asked for by FileWant. Never relayed; not pre-world.
    PrinterModelRow = 455,
    // HOST->CLIENTS: one thing a creature of the host's showed, for its mirror to show (CreatureShowPayload,
    // coop/creatures/creature_show_wire): a sound or an effect at a place, an effect on a component, a sound heard
    // everywhere, a montage, a component's sound, burst or particle stop, or a look. On the Default lane, behind the
    // creature's EntitySpawn, to every world-ready client or to one joiner. Host authored: a client's copy is refused
    // at the host's receive edge; never relayed; not pre-world.
    // Mid-join: a joiner is sent the states read from the creature behind its spawn; past acts are not sent again.
    CreatureShow = 456,
    // HOST->ONE CLIENT: a prop the host made is for this player's hand (HandGivePayload, coop/props/hand_give). On the
    // Default lane behind the prop's spawn. Host authored: a client's copy is refused at the host's receive edge; never
    // relayed; not pre-world. Late join: none, a give answers an act.
    HandGive = 457,
    // HOST->CLIENTS: the chat's channel table whole (coop/comms/chat_table): a client labels and shows lines by it and
    // names one of its rows in a ChatMessage. On the Default lane, ahead of the chat lines that use it. Host authored: a
    // client's copy is refused at the host's receive edge; never relayed; not pre-world. Late join: sent at the joiner's
    // world-ready, ahead of the chat history. ChatChannelsPayload.
    ChatChannels = 458,
    // HOST->one CLIENT: why the chat line that client sent was not taken, or that nobody it could see heard it. Stateless,
    // so it is sent pre-world too: a loading guest may talk. Host authored: a client's copy is refused at the host's
    // receive edge; never relayed. Late join: none, it answers an act. ChatAnswerPayload.
    ChatAnswer = 459,
    // HOST->CLIENTS: the skin file the host wears and gives out, or its row taken back (SkinRowPayload,
    // coop/server_skins). To all when the file is picked, to a joiner at its world-ready. The file is asked for by
    // FileWant. Never relayed; not pre-world.
    SkinRow = 460,
    // A prop that ends by its own act (coop/props/self_end). CLIENT->HOST: its copy's contact, the blast the host is to
    // run, or its answer to the host's question. HOST->CLIENT: the question, whether this player sees an impostor. A
    // client takes the question alone, the host the rest. Never relayed; not pre-world; the Default lane, so its
    // sender's row End or destroy never overtakes it. Late join: none, an ended prop is not in the snapshot and an
    // unbound copy ends nothing. PropSelfEndPayload.
    PropSelfEnd = 461,
    // HOST->ALL: the gamemode's first dreamer (the eventer's dreambase among them), whose dream the next nightmare of any
    // player is (coop/world/sleep_events): its dream's class name and day, or waiting 0 when none waits. Sent when a
    // dreamer's BeginPlay or Destroyed has run, to a joiner at its world-ready replay, and to a refused claimer. Never
    // relayed; not pre-world. DreamerPayload.
    DreamerState = 510,
    // CLIENT->HOST: this client's nightmare took the waiting dream (DreamerPayload, the dream it holds). The host judges
    // it (the sender alive and resting, that dream waiting, its day come) and ends its dreamer; a refusal is answered
    // with DreamerState to the sender. Never relayed; not pre-world.
    DreamerClaim = 511,
    // HOST->CLIENTS: a level building's own prop (a bunkhouse door, built by its parent on every machine and so with no
    // element) broke on the host; a client destroys its copy (coop/props/child_prop_break). Named by class and portable key.
    // Late join: at its world-ready a joiner is sent every one broken in this world. Host authored: a client's copy is
    // refused at the host's receive edge; never relayed; not pre-world. ChildPropBreakPayload.
    ChildPropBreak = 543,
    // CLIENT->HOST: this client's swing landed on such a prop, which a HitIntent cannot name. Queued per sender, judged by
    // coop/player/hit_judge as any swing, and run through the prop's own addDamage. Never relayed; not pre-world.
    // ChildPropHitAskPayload.
    ChildPropHitAsk = 544,
    // CLIENT->HOST: this client's player sat down on a prop's sit box, or stood up from it. The host judges a sit (the seat
    // free, the prop in nobody's hand, the sender near it and alive) and answers a refusal with ChairSeatState to the sender
    // alone. Never relayed; not pre-world. ChairSeatPayload.
    ChairSeatAsk = 562,
    // HOST->CLIENTS: a player sits on a prop's seat, or on none; and to one sitter alone, that it may not, which stands it up
    // (coop/player/chair_seat). A copy not bound yet takes its sitters at its bind. Late join: every seat taken, at the
    // joiner's world-ready, ahead of the prop snapshot. Never relayed; not pre-world. ChairSeatPayload.
    ChairSeatState = 563,
    // CLIENT->HOST: this player changed its name during the session: [u8 slot][u8 len][UTF-8 name]. The host checks it, gives
    // the name out as at the Join (coop/player/nickname_arbiter) at the pace of a skin change, and answers on the RosterRow,
    // which every client reads. A refused one is answered with the sender's own row. Never relayed; pre-world sendable. Late
    // join: none, the joiner's roster carries the name.
    NickChange = 556,
    // CLIENT->HOST: a guest's own tool placed a wall or drove in a nail (coop/building/build_place): the verb, the place, and for
    // a nail which of the nail classes it is, never a wall's make. Queued per sender, judged by the sender's reach and the tool
    // in its hand; the piece then goes out as any of the host's (BuildingState). Never relayed; not pre-world. Late join: none,
    // a request is an act.
    // BuildPlaceAskPayload.
    BuildPlaceAsk = 558,
    // HOST->one client: its BuildPlaceAsk made nothing, and why, for the line it shows. Host authored: a client's copy is refused
    // at the host's receive edge. BuildPlaceRefusedPayload.
    BuildPlaceRefused = 559,
    // HOST->CLIENTS: the basalt pillars that grew since the last one, each by its element id and its growth
    // (coop/world/hexpillar_sync), at most once a second. A client draws its copy at the higher of its own and the host's.
    // Host authored: a client's copy is refused at the host's receive edge; never relayed; not pre-world. Late join: the
    // growth is in the pillar's WorldActorSpawn. Its length is that of its rows. HexPillarGrowPayload.
    HexPillarGrow = 651,
    // CLIENT->HOST: this client drew a wire with the wire tool, and its own copy is taken down (coop/props/wire_sync): the
    // two ends. Queued per sender; the host judges it (alive, both ends here, the second in reach) and makes the wire. Never
    // relayed; not pre-world. Late join: none, an ask is an act. WireAskPayload.
    WireAsk = 570,
    // HOST->CLIENTS: a wire the host's world made, its save key and its two ends; a client makes its copy, once both ends
    // are here. Host authored: a client's copy is refused at the host's receive edge; never relayed; not pre-world. Late
    // join: at its world-ready a joiner is sent every wire drawn in the host's world, behind the cuts. WireBornPayload.
    WireBorn = 571,
    // A wire cut. CLIENT->HOST: the ask, judged as WireAsk is. HOST->CLIENTS: the wire under the key is gone. Never
    // relayed; not pre-world. Late join: every key cut this session, so a wire its save still held goes. WireCutPayload.
    WireCut = 572,
    // HOST->ONE CLIENT: the receiver carries the Erie's drag of this element id, or that hold ended (ErieCarryPayload,
    // coop/creatures/erie_carry). On the Default lane behind the drag's WorldActorSpawn. Host authored: a client's copy is
    // refused at the host's receive edge; never relayed; not pre-world. Late join: none, a joiner carries nothing.
    ErieCarry = 557,
    // HOST->CLIENTS: the base computer's power as a level: whether a chain is in flight and what the computer is on its
    // way to. Sent to every ready client when it changes, and to one client alone as the answer to its
    // LaptopPowerIntent. A client compares its own computer with it and presses its own button. Host authored: a
    // client's copy is refused at the host's receive edge; never relayed; not pre-world. Late join: the level at the
    // joiner's world-ready, behind the wall power. LaptopPowerStatePayload.
    LaptopPowerState = 610,
    // CLIENT->HOST: a client's player pressed the base computer's power button; the client's own press is refused. The
    // host presses its own computer once the sender is within reach and nobody else holds the computer, and answers
    // a request it serves and does not run with its level. Never relayed; not pre-world. Late join: none, a request
    // is an act. LaptopPowerIntentPayload.
    LaptopPowerIntent = 611,
    // A portable PC's lid as its own `open` left it, named by the PC's element id. A client sends its edge to the host;
    // the host applies it and sends every line, its own and a client's, to every client, the author included, so all
    // end at the host's order. A line for a PC this peer has not bound yet is held for the bind. Not transport-relayed
    // (the host sends it on); not pre-world. Late join: every open lid at the joiner's world-ready.
    // PortablePcLidPayload.
    PortablePcLidState = 612,
    // CLIENT->HOST: a client's player reset the base computer's loose parts in the settings; the client's own reset is
    // refused. The host runs its own function and the parts it moves cross on the driven-prop stream. Queued per sender
    // at a bounded rate. Never relayed; not pre-world. Late join: none, a request is an act. PcPartsResetIntentPayload.
    PcPartsResetIntent = 630,
    // HOST->CLIENTS: whether the host's game runs an event, which jams the radios (coop/voice/jam). Sent where the host's
    // count crosses zero, both ways, and to one client at its world-ready, jammed or not. Host authored: a client's copy is
    // refused at the host's receive edge; never relayed; not pre-world. RadioJamPayload.
    RadioJam = 640,
    // CLIENT->HOST: a player's press of a repeater toy's voice button, or a word of the speaker's machine about its
    // recording. Never relayed; not pre-world. Late join: none, a press before the world is ready is not sent.
    // ToyVoiceAskPayload.
    ToyVoiceAsk = 653,
    // HOST->CLIENTS: one toy's voice entry, to all, or to one player with why their press was refused. Host authored: a
    // client's copy is refused; never relayed; on the props' reliable lane; not pre-world. Late join: the table at the
    // joiner's world-ready. ToyVoiceStatePayload.
    ToyVoiceState = 654,
    // CLIENT->HOST: the peer holding the PC's claim did something to the cameras of its laptop, told at the post of the
    // game's own function and paced. The host admits it from the claim's holder, or from the last holder while nobody
    // holds the PC, queues it per sender and answers what it judges with a LaptopCameraState carrying its number. Never
    // relayed; Default lane, as the claim's; not pre-world. Late join: none, a report is an act. LaptopCameraPayload.
    LaptopCameraReport = 655,
    // HOST->CLIENTS: the host's word on the cameras: the lit camera's key, or one camera's aim and name. Sent after a
    // report it judged (to everyone, the number to the sender alone and 0 to the others; to the sender alone when
    // nothing of it was admitted), at the host's own picks and changes, for a camera its index newly holds, and to a
    // joiner at its world-ready. Host authored: a client's copy is refused at the host's receive edge; never relayed;
    // not pre-world. LaptopCameraPayload.
    LaptopCameraState = 656,
    // CLIENT->HOST a client's use of an ATM (coop/items/atm_intent): a held bill put in, a withdrawal of the bills its
    // screen counted, or the word that a bill agreed to was destroyed. The host checks the asker's reach, reads the bill from
    // its record of the asker's hand, prices a withdrawal from its own screen and balance, and runs the ATM's own verb on its
    // copy, a deposit's only after the word. Never relayed. AtmAskPayload.
    AtmAsk = 566,
    // HOST->the asker: a deposit's answer (granted: destroy the bill and say so with AtmAsk Spent; refused: it stays in
    // hand). Never relayed. AtmAnswerPayload.
    AtmAnswer = 567,
    // CLIENT->HOST: an achievement or advancement this client completed (coop/world/award_share), its kind and name. The host
    // pays its own table's award for that name once per save. Queued per sender at a bounded rate. Never relayed; not
    // pre-world. Late join: none, the record of what was paid is the host's. AwardClaimPayload.
    AwardClaim = 568,
    // HOST->CLIENTS: who earned an award's points (coop/world/award_share), which every peer words in its own language with
    // its own table's display name. Sent as a pay joins the save's record while a guest is connected, to every world-ready
    // client, the one who earned it too; a joiner gets no earlier one. Host authored: a client's copy is refused at the
    // host's receive edge; never relayed; not pre-world. AwardPaidPayload.
    AwardPaid = 569,
    // HOST->CLIENTS: a hung string of lights (coop/world/light_string_sync): one that stands, as its key, points and whether
    // it has no light; one that is gone, with the player whose ask ended it; the two ends of a joiner's set; one the set
    // names by its key alone; a take the host refused. Host authored: a client's copy is refused at the host's receive edge;
    // never relayed; not pre-world. Late join: the whole set at the joiner's world-ready. BlobChunkPayload.
    LightString = 660,
    // CLIENT->HOST: a string this client's player hung, or the key of one it takes down. The host judges it and makes or ends
    // its own; the outcome is LightString. Never relayed; not pre-world. Late join: none, an ask is an act. BlobChunkPayload.
    LightStringAsk = 661,
    // CLIENT->HOST: what this player did to pictures of the laptop's photo album (printed, deleted), by number, after
    // the number's picture has crossed on the bulk transfer. The host judges each number and passes the word on. Never
    // relayed; Default lane; not pre-world. Late join: none, the host owes a joiner what changed since its save was cut
    // (coop/photo/album_host.h). AlbumPayload.
    AlbumAsk = 658,
    // HOST->CLIENTS: the album's words: a print or a deletion of anyone's, where the album ends (`From`, to a joiner at
    // its world-ready), that a stale joiner empties its album (`Anew`), and that a picture found no room (`Full`). Host
    // authored: a client's copy is refused at the host's receive edge; never relayed; not pre-world. AlbumPayload.
    AlbumState = 659,
    // HOST->CLIENTS: a thrown blade's stick or unstick (velocityStuck_C), the host's (coop/props/velocity_stick): the prop,
    // its pose once stuck and the prop it struck. A refused ask's answer goes to its asker alone; a joiner is sent every
    // stuck blade at its world-ready, without the cue. Host authored: a client's copy is refused at the host's receive edge;
    // never relayed; not pre-world. Late join: the joiner's replay. VelocityStickPayload.
    VelocityStick = 643,
    // CLIENT->HOST: a blade this client drives stuck on its own copy; the host judges it (the sender alive and driving the
    // prop, the stick near the host's copy, a per-slot budget), sticks its copy and sends VelocityStick to the others, or
    // answers the asker with its own state. Never relayed; not pre-world. VelocityStickPayload.
    VelocityStickAsk = 644,
    // CLIENT->HOST: a client's garbage gun fired (coop/props/garbage_gun_sync): the camera's place and forward. The host
    // judges it (the sender's hand held the gun, the place near its body, a per-slot budget) and makes the clump with the
    // gun's own speed; the clump crosses as its own birth. Never relayed; not pre-world. Late join: none, an ask is an act.
    // GarbageShotPayload.
    GarbageShot = 645,
    // CLIENT->HOST, HOST->CLIENTS: what a held tool does, to be seen (coop/props/hand_tool_show). A client's is the holder's
    // own, judged by the host (the sender's hand holds the tool's class, a per-slot budget; an off is always taken); the
    // host's carries the holder's slot, its own tools' too. Not relayed; not pre-world. Late join: the host sends every lit
    // state at the joiner's world-ready. HandToolShowPayload.
    HandToolShow = 646,
    // HOST->CLIENTS: the world's speed a time clock's timeline set on the host, or its wake put back
    // (coop/world/world_speed_sync). Host authored: a client's copy is refused at the host's receive edge; never relayed;
    // not pre-world. Late join: sent at the joiner's world-ready while the clock's speed stands. WorldSpeedPayload.
    WorldSpeed = 670,

    // CLIENT->HOST: this client used a toilet at 3:33 and its own birth of the toilet's Furfur was refused; the host judges
    // it and bears the Furfur (coop/creatures/furfur_toilet). Never relayed; not pre-world. ToiletScareAskPayload.
    ToiletScareAsk = 564,
    // HOST->every world-ready client: a Furfur (wendussy_C) showed at a place, or vanished, with the player it haunts and,
    // for a vanishing, whether that player saw it (coop/creatures/furfur_haunt); a joiner gets each one that shows. Each
    // copy is shown or faded (coop/creatures/furfur_copy). Host authored: a client's copy is refused at the host's receive
    // edge; never relayed; not pre-world. FurfurStatePayload.
    FurfurState = 565,
};

#pragma pack(push, 1)

// Every datagram starts with this. seq is per sender and monotonic; the receiver drops anything
// older than the last it saw. senderEpoch is the sender's per-process epoch, minted non-zero at
// session start: the receiver latches the first epoch it sees from a slot and rejects a mismatch,
// so a packet from a previous incarnation of a reconnected peer is never honoured. senderSlot is
// the logical origin: the host rewrites it (and the epoch) when it relays a client's datagram to
// other clients; a receiving client routes by it, the host ignores it and trusts the connection.
// stateTimeMs24 is the origin's clock for the state carried; see the field.
struct PacketHeader {
    uint32_t magic;        // kMagic
    uint16_t version;      // kProtocolVersion
    uint8_t  type;         // MsgType
    // On a packet the host relays, the host's number for the origin slot's current occupancy; 0 on
    // anything a peer sends itself. A receiver stores a relayed packet only for the occupancy the
    // slot's roster names (coop/net/origin_context).
    uint8_t  originContext;
    uint32_t seq;          // per-sender sequence number
    uint32_t senderEpoch;  // the sender's per-process epoch (non-zero; 0 = not yet latched at the receiver)
    uint8_t  senderSlot;   // the logical origin slot (the host rewrites it on relay)
    // The origin's monotonic time, in milliseconds, for the STATE this datagram carries, not for
    // the moment it was sent: stamping at send would let a game-thread hitch put an old position
    // under a new stamp. 24 bits, wrapping every 16 777 216 ms; read with ReadStateTimeMs24 and
    // wrap-safe arithmetic, and re-anchor after any gap long enough to make a wrap ambiguous.
    // 0 means not stamped. The header cannot grow: a BlobChunkPayload with this header and the
    // reliable framing is exactly the maximum datagram (228 + 20 + 8 = kMaxPacketBytes). The relay
    // scrubs the field, since only the host reads it.
    uint8_t  stateTimeMs24[3];
};
static_assert(sizeof(PacketHeader) == 20, "PacketHeader must be 20 bytes");

// The origin's state time, or 0 for "not stamped". Little-endian 24-bit; see PacketHeader.
inline void WriteStateTimeMs24(PacketHeader& h, uint32_t ms) {
    const uint32_t v = ms & 0x00FFFFFFu;
    h.stateTimeMs24[0] = static_cast<uint8_t>(v & 0xFFu);
    h.stateTimeMs24[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    h.stateTimeMs24[2] = static_cast<uint8_t>((v >> 16) & 0xFFu);
}
inline uint32_t ReadStateTimeMs24(const PacketHeader& h) {
    return static_cast<uint32_t>(h.stateTimeMs24[0]) |
           (static_cast<uint32_t>(h.stateTimeMs24[1]) << 8) |
           (static_cast<uint32_t>(h.stateTimeMs24[2]) << 16);
}
// Wraparound-safe elapsed between two 24-bit stamps. Only meaningful when the true interval is
// shorter than the 16 777 216 ms period -- the caller owns that precondition by re-anchoring.
inline uint32_t ElapsedMs24(uint32_t earlier, uint32_t later) {
    return (later - earlier) & 0x00FFFFFFu;
}
inline constexpr uint32_t kStateTimeMs24Period = 0x01000000u;

// This process's monotonic time, folded into the 24-bit field. NEVER returns 0, because 0 is the
// "not stamped" sentinel -- a legitimate sample landing exactly on the wrap would otherwise announce
// itself as unstamped and hold its own peer untrusted. The 1 ms substituted once every ~4.7 hours is
// far below every bound that reads this field.
inline uint32_t NowStateTimeMs24() {
    static const std::chrono::steady_clock::time_point kEpoch = std::chrono::steady_clock::now();
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - kEpoch).count();
    const uint32_t v = static_cast<uint32_t>(ms) & 0x00FFFFFFu;
    return v == 0u ? 1u : v;
}

// A player's pose. Floats are UE4 centimetres and degrees.
//   yaw          -- the body's horizontal facing (actor yaw).
//   pitch        -- the view pitch; the actor never tilts, so this drives the puppet's head bone.
//   headYawDelta -- controller yaw minus actor yaw, in (-180, 180]: the head's lead over the body.
//   speed        -- horizontal velocity magnitude (cm/s), the locomotion blend input.
//   stateBits    -- bit 0 in air (the source's movement mode is falling; clears the puppet's foot
//                   IK), bit 1 ragdolled (every ragdoll cause, a death included; the receiver shows
//                   the fall between the edges, coop/player/peer_ragdoll), bit 2 burning (the source's burningTime
//                   runs; the receiver shows the flame and nothing else), bit 3 crouched (ACharacter::bIsCrouched; the
//                   puppet's stride doubles), bit 4 away (the source's pause menu is up or its game window is not
//                   in front, for 3 s; the receiver draws a mark by the name), bits 5..7 reserved.
struct PoseSnapshot {
    float   x, y, z;
    float   yaw;
    float   pitch;
    float   headYawDelta;
    float   speed;
    uint8_t stateBits;
    // Vitals: each peer packs its own, the receiver draws the nameplate and never writes them
    // back to a save. Continuous and lossy. A healthFrac of 0 means dead: the sender encodes it for a
    // health of zero or less and for its game's dead flag, and every judge of a player's life reads it.
    uint8_t healthFrac;  // health / maxHealth, quantized 0..255 (maxHealth is per-peer)
    uint8_t foodFrac;    // food  / kVitalScalarMax, quantized 0..255
    uint8_t sleepFrac;   // sleep / kVitalScalarMax, quantized 0..255
    // The base the player stands on (coop/player/pose_bases): a registered mover, today the cargo lift's platform; any other
    // base is sent as none. baseId is the FNV-1a 32 of the mover's portable interactable key, meaningful with kMover only;
    // bx, by, bz the player's position minus the mover's reference location, world axes, no rotation (MTA's contact offset,
    // CNetAPI.cpp:1160-1168) -- x, y, z stay the absolute position, so a reader that knows no base reads the pose as before.
    // All zero with kNone; _pad is zero. A bad base field drops the claim, never the pose (BaseFieldsValid).
    uint32_t baseId;
    float   bx, by, bz;
    uint8_t baseKind;
    uint8_t _pad[3];
};
static_assert(sizeof(PoseSnapshot) == 52, "PoseSnapshot must be 52 bytes");

// PoseSnapshot.baseKind values.
namespace pose_base_kind { constexpr uint8_t kNone = 0; constexpr uint8_t kMover = 1; }

// PropSpawnPayload.hasMatchPos values.
namespace match_form { constexpr uint8_t kNone = 0; constexpr uint8_t kPile = 1; constexpr uint8_t kClump = 2; }

// PoseSnapshot.stateBits flags. Single-byte field; flags assigned bit-by-bit.
inline constexpr uint8_t kStateBitInAir   = 0x01;
inline constexpr uint8_t kStateBitRagdoll = 0x02;  // the source is ragdolled (faint, manual, knock-out, death)
inline constexpr uint8_t kStateBitBurning = 0x04;  // the source's body is on fire (its burningTime runs), display only
inline constexpr uint8_t kStateBitCrouched = 0x08; // the source is crouched (ACharacter::bIsCrouched): its steps come twice as often
inline constexpr uint8_t kStateBitAway     = 0x10; // the source's screen is away from the game (coop/player/away_state), display only

// The game's vital scalars (food, sleep, the default max health) top out at 100. health is
// normalised by the peer's own max health before quantisation; food and sleep by this.
inline constexpr float kVitalScalarMax = 100.0f;

// Encode a [0,1] fraction as a byte (round-to-nearest, clamped). The exact inverse pair lives
// here so sender + receiver can never drift. Only zero or less (or NaN) encodes as 0: a positive
// fraction below half a step rounds up to 1, so a living player's health (the host's hit judge
// refuses a swinger whose streamed health is 0) never reads as dead.
inline uint8_t QuantizeUnitFraction(float f01) {
    if (!(f01 > 0.f)) return 0;  // zero, below, or NaN
    if (f01 >= 1.f) return 255;
    const uint8_t b = static_cast<uint8_t>(f01 * 255.f + 0.5f);
    return b == 0 ? 1 : b;
}
inline float DequantizeUnitFraction(uint8_t b) {
    return static_cast<float>(b) * (1.f / 255.f);
}

struct PosePacket {
    PacketHeader header;
    PoseSnapshot pose;
};
static_assert(sizeof(PosePacket) == 72, "PosePacket must be 72 bytes");

// A reliable message: the standard header (type Reliable) + ReliableHeader + the payload. `kind` took the first of
// the three pad bytes that followed it when it was one byte; the builder zeroes the header, so a kind below 256 is
// the same bytes in either layout.
struct ReliableHeader {
    uint16_t kind;     // ReliableKind
    uint8_t  _pad[2];
    uint16_t payloadLen;
    uint16_t _pad2;
};
static_assert(sizeof(ReliableHeader) == 8, "ReliableHeader must be 8 bytes");
static_assert(offsetof(ReliableHeader, kind) == 0 && offsetof(ReliableHeader, payloadLen) == 4,
              "ReliableHeader's kind and length stay where the one-byte kind had them");

// A short string carrier: a prop key, a portable identity, a quantized position. len 0 means not
// set; bytes beyond len are zero on the wire so equality compares work.
struct WireKey {
    uint8_t len;       // 0..31 (chars in `data`)
    char    data[31];  // UTF-8 (Aprop_C Keys are ASCII)
};
static_assert(sizeof(WireKey) == 32, "WireKey must be 32 bytes");

// op 0 claim, 1 canonical, 2 seed end (the other fields zero). `cord` is the corded prop's key. sockForm 0 =
// unplugged (`sock` and `child` empty), 1 = a socket by its own key (`sock`), 2 = a child socket by its owner prop's
// key (`sock`) and the owner's child component name (`child`). `seq` is a client's claim number from 1; an answer
// carries the claim's, a broadcast 0.
struct CordLinkPayload {
    uint8_t  op;
    uint8_t  sockForm;
    uint16_t pad;
    uint32_t seq;
    WireKey  cord;
    WireKey  sock;
    WireKey  child;
};
static_assert(sizeof(CordLinkPayload) == 104, "CordLinkPayload must be 104 bytes");

// A Blueprint class leaf name ("Aprop_equipment_flashlight_C"). Bytes beyond len are zero.
struct WireClassName {
    uint8_t len;       // 0..63 chars in `data`
    char    data[63];  // ASCII (VOTV class names are ASCII)
};
static_assert(sizeof(WireClassName) == 64, "WireClassName must be 64 bytes");

// A held prop's world transform, sent unreliably while the sender holds it. The receiver resolves
// the prop by key (by eid for a keyless trash entity), disables its physics and drives the
// transform; a stream that stops is an implicit release. `holdGen` names the hold: the holder mints
// a new one at each grab, its release closes it, and a pose of a closed hold is one that outlived
// its stream (the driven-prop channel's generation, and MTA's sync time context).
struct PropPoseSnapshot {
    WireKey key;        // 32 -- which prop (cross-peer stable string)
    float   x, y, z;    // world cm
    float   pitch;
    float   yaw;
    float   roll;
    // The sender's element id for the prop; a keyless trash clump is resolved by it. 0 = none.
    uint32_t elementId;
    // The trash entity's generation (trash_channel ctx): a pose whose ctx is older than the eid's
    // known generation is dropped, so a carry pose in flight when the entity re-piles cannot re-drive
    // the settled pile. 0 = no enforcement (a keyed prop). In a PropDrivePose batch the same byte is
    // the claim generation, which PropDriveEnd closes.
    uint8_t  ctx;
    uint8_t  _pad;
    uint16_t holdGen;   // the holder's hold generation, wrapping, never 0; 0 in a PropDrivePose batch
};
static_assert(sizeof(PropPoseSnapshot) == 64, "PropPoseSnapshot must be 64 bytes");

// One row of a PropDrivePose batch: the pose above plus the copy's linear velocity (cm/s) when it was read, and the
// syncer's clock when the row was sent: ms since that syncer's row opened (a thrown prop's client syncer counts from
// its throw, a host row from its opening). The host relays a client row's value unchanged and writes its own on a host
// row, so one field has one meaning: the syncer's clock. MTA's syncer packet carries velocity under a time context
// too, but the context is an epoch, not a clock (CUnoccupiedVehicleSync.cpp:263-340, CElement.cpp:1281-1305). The held
// PropPose stream is not a drive row and stays 64 B.
struct PropDriveRow : PropPoseSnapshot {
    float    vel[3];
    uint32_t sendTimeMs;
};
static_assert(sizeof(PropDriveRow) == 80, "PropDriveRow must be 80 bytes");

struct PropPosePacket {
    PacketHeader     header;  // 20
    PropPoseSnapshot pose;    // 64
};
static_assert(sizeof(PropPosePacket) == 84, "PropPosePacket must be 84 bytes");

// One character's pose in the EntityPose batch, keyed by its element id. The host reads the live
// actor each send tick; the client interpolates and drives the mirror's movement component.
struct EntityPoseSnapshot {
    uint32_t elementId;   // 4  -- Npc Element id (host range)
    float    x, y, z;     // 12 -- world cm (actor location = ACharacter capsule centre = pivot)
    float    yaw;         // 4  -- actor yaw deg (NormalizeAxis'd)
    float    speed;       // 4  -- horizontal velocity magnitude cm/s (drives the locomotion blend)
    float    lookAtX, lookAtY, lookAtZ;  // 12 -- the kerfur's head look target in world space, valid iff
                                         // stateBits has kEntityPoseBitHasLookAt. Only kerfur-family
                                         // NPCs carry it; the rest leave it zero with the bit clear.
    float    bodyYaw;     // 4  -- the visible body yaw of a kerfur, or of a mesh that turns apart from the actor
                          //       root (the fossil hound, the living Erie); valid iff kEntityPoseBitHasBodyYaw
    uint8_t  stateBits;   // 1  -- bit0=inAir, bit1=hasLookAt, bit2=hasBodyYaw, bit3=hasKerfurState; 0x10 is free
    uint8_t  kerfState;   // 1  -- the kerfur's command state; valid iff bit 3. Drives the parked mirror's state machine.
    uint8_t  kerfFace;    // 1  -- the kerfur's face material index; valid iff bit 3.
    uint8_t  _pad;        // 1  -- 4-byte alignment
};
static_assert(sizeof(EntityPoseSnapshot) == 44, "EntityPoseSnapshot must be 44 bytes");

// EntityPoseSnapshot.stateBits: bit 0 reuses kStateBitInAir; the rest are entity-specific.
inline constexpr uint8_t kEntityPoseBitHasLookAt = 0x02;  // lookAt{X,Y,Z} carries a valid head-look world target
inline constexpr uint8_t kEntityPoseBitHasBodyYaw = 0x04;  // bodyYaw carries a valid visible-body world yaw
inline constexpr uint8_t kEntityPoseBitHasKerfurState = 0x08;  // kerfState + kerfFace carry valid kerfur command/face
// 0x10 is free.

// The header of a pose batch datagram; N entries follow.
struct EntityPoseBatchHeader {
    uint8_t count;       // 1  -- NPC entries that follow (0..kMaxNpcBatchEntries)
    uint8_t _pad[3];     // 3
};
static_assert(sizeof(EntityPoseBatchHeader) == 4, "EntityPoseBatchHeader must be 4 bytes");

// Max NPCs per EntityPose datagram, MTU-capped: (1400 - PacketHeader(20) - BatchHeader(4)) / 44 = 31.
// More NPCs than this in one tick truncate (logged); the realistic coop NPC count fits.
inline constexpr int kMaxNpcBatchEntries = 31;

// Worst-case EntityPose datagram size (full batch). Sizes both the send-loop
// stack buffer (session.cpp) and Session::SerializeLocalNpcBatch's output
// contract (session_npc.cpp). PacketHeader(20) + EntityPoseBatchHeader(4) +
// 31 * EntityPoseSnapshot(44) = 1388 bytes (< 1400 MTU).
inline constexpr int kNpcPoseDatagramMax =
    static_cast<int>(sizeof(PacketHeader) + sizeof(EntityPoseBatchHeader)) +
    kMaxNpcBatchEntries * static_cast<int>(sizeof(EntityPoseSnapshot));

// One world actor's transform in the WorldActorPose batch, keyed by its element id. Full rotation
// and no speed: a plain actor that banks and rolls. The client interpolates and drives the parked
// mirror.
struct WorldActorPoseSnapshot {
    uint32_t elementId;        // 4  -- WorldActor Element id (host range)
    float    x, y, z;          // 12 -- world cm (actor location = pivot)
    float    pitch, yaw, roll; // 12 -- actor world rotation deg (NormalizeAxis'd, FULL rotation)
    float    auxYaw;           // 4  -- a class-specific visible heading when it lives outside the actor rotation (the
                               //      pyramid's arrow components; its root never yaws). Otherwise equal to yaw.
    float    auxX, auxY, auxZ;  // 12 -- a class-specific target vector: the pyramid's idle look target, so the mirror's
                               //      native easing aims where the host's does. Zero for other classes.
    uint32_t auxTargetEid;     // 4  -- a class-specific target identity: the pyramid's wisp target as its element id, so
                               //      the mirror runs the same native chase branch. 0 = none.
};
static_assert(sizeof(WorldActorPoseSnapshot) == 48, "WorldActorPoseSnapshot must be 48 bytes");

// Max WorldActors per WorldActorPose datagram, MTU-capped: (1400 - PacketHeader(20) -
// EntityPoseBatchHeader(4)) / 48 = 28. The realistic event WA count is a handful (a few UFOs
// at once), so 28 keeps the datagram (20 + 4 + 28*48 = 1368) under the 1400 MTU budget.
// The batch reuses EntityPoseBatchHeader (a generic count+pad), NOT a byte-identical twin (RULE 2).
inline constexpr int kMaxWorldActorBatchEntries = 28;
inline constexpr int kWorldActorPoseDatagramMax =
    static_cast<int>(sizeof(PacketHeader) + sizeof(EntityPoseBatchHeader)) +
    kMaxWorldActorBatchEntries * static_cast<int>(sizeof(WorldActorPoseSnapshot));

// One carried, thrown or swept trash clump's pose in the TrashCarryPose batch, host-originated so
// every client, the one who grabbed or swept it included, sees it move. Keyed by the trash eid; ctx
// is the carry generation, and a pose whose ctx is not the currently adopted one is dropped.
struct TrashClumpPoseSnapshot {
    uint32_t eid;              // 4  -- trash entity id (host-minted)
    float    x, y, z;          // 12 -- world cm
    float    pitch, yaw, roll; // 12 -- deg (NormalizeAxis'd by the sender)
    uint8_t  ctx;              // 1  -- carry-gen gate (same byte as PropPoseSnapshot.ctx)
    uint8_t  _pad[3];          // 3
};
static_assert(sizeof(TrashClumpPoseSnapshot) == 32, "TrashClumpPoseSnapshot must be 32 bytes");

// Max clump poses per TrashCarryPose datagram: 20 + 4 + 8*32 = 280 B, far under MTU. The host's
// pending queue is merged by eid and drained a datagram's worth per send, so more clumps than fit
// go out over the following sends. Reuses EntityPoseBatchHeader (generic count+pad; RULE 2).
inline constexpr int kMaxTrashCarryBatchEntries = 8;
inline constexpr int kTrashCarryPoseDatagramMax =
    static_cast<int>(sizeof(PacketHeader) + sizeof(EntityPoseBatchHeader)) +
    kMaxTrashCarryBatchEntries * static_cast<int>(sizeof(TrashClumpPoseSnapshot));

// Max props per PropDrivePose datagram: 20 + 4 + 16*80 = 1304 B, under the 1400 MTU budget. The
// host's pending batch is a queue merged by eid and drained from the front, so more moving props
// than fit go out over the following sends rather than being dropped. Reuses EntityPoseBatchHeader
// and PropDriveRow (RULE 2).
inline constexpr int kMaxPropDriveBatchEntries = 16;
inline constexpr int kPropDrivePoseDatagramMax =
    static_cast<int>(sizeof(PacketHeader) + sizeof(EntityPoseBatchHeader)) +
    kMaxPropDriveBatchEntries * static_cast<int>(sizeof(PropDriveRow));

// A ragdolling player's pelvis: world location and rotation, linear and angular velocity, read off
// the sender's own ragdoll actor and sent unreliably while ragdolled. The receiver places a fallen peer's
// display from the location (where a plush spawns, where a body is placed) and follows it; the linear
// velocity drives both displays, the angular one only the plush's pelvis. The rotation is not read (its
// removal is a wire change of its own).
struct RagdollPoseSnapshot {
    float x, y, z;                    // pelvis world location (cm)
    float pitch, yaw, roll;           // pelvis world rotation (deg)
    float linVelX, linVelY, linVelZ;  // pelvis linear velocity (cm/s)
    float angVelX, angVelY, angVelZ;  // pelvis angular velocity (deg/s)
};
static_assert(sizeof(RagdollPoseSnapshot) == 48, "RagdollPoseSnapshot must be 48 bytes");

// The receive caps of a ragdoll pose's velocities: a vector over either is scaled down to it and the pose kept
// (coop/net/ragdoll_pose_clamp.h), since both are written into PhysX.
// Linear, cm/s: well past any fall a pelvis survives.
inline constexpr float kMaxRagdollLinVelCms = 5000.f;
// Angular, deg/s: a display bound on the most spin a viewer writes into its PhysX, not the engine's ceiling. The game sets
// UPhysicsSettings::MaxAngularVelocity to 7.2e6 deg/s (read live on the rig), so the engine gives no limit of its own.
// The bound is proved by the ragdoll drill: every honest arm fails when a pose of its falls was scaled down to a cap.
inline constexpr float kMaxRagdollAngVelDeg = 3600.f;

struct RagdollPosePacket {
    PacketHeader        header;  // 20
    RagdollPoseSnapshot pose;    // 48
};
static_assert(sizeof(RagdollPosePacket) == 68, "RagdollPosePacket must be 68 bytes");

// The held hand item's view-relative transform (MsgType::HandPose): relPos in cm along the owner's
// roll-free view basis from the owner's camera, relRot the item's rotator in that frame. Streamed
// while holding; the receiver overwrites its hand mirror's relative fields.
struct HandPoseSnapshot {
    float relPos[3];  // cm in the owner's view basis (fwd/right/up)
    float relRot[3];  // item rotator {pitch,yaw,roll} in the view frame (deg)
};
static_assert(sizeof(HandPoseSnapshot) == 24, "HandPoseSnapshot must be 24 bytes");

struct HandPosePacket {
    PacketHeader     header;  // 20
    HandPoseSnapshot pose;    // 24
};
static_assert(sizeof(HandPosePacket) == 44, "HandPosePacket must be 44 bytes");

// The desk's live cursor (MsgType::DeskCursorPose): ui_coordinates.viewCoordinate in screen space,
// streamed while the desk is claimed and the cursor moves; the mirror interpolates it.
struct DeskCursorPoseSnapshot {
    float viewX, viewY;  // ui_coordinates.viewCoordinate (screen-space)
};
static_assert(sizeof(DeskCursorPoseSnapshot) == 8, "DeskCursorPoseSnapshot must be 8 bytes");

struct DeskCursorPosePacket {
    PacketHeader           header;  // 20
    DeskCursorPoseSnapshot pose;    // 8
};
static_assert(sizeof(DeskCursorPosePacket) == 28, "DeskCursorPosePacket must be 28 bytes");

// One 20 ms Opus frame (MsgType::VoiceFrame). The datagram carries 8 + opusLen bytes. seq is the
// per-sender voice sequence the jitter buffer orders by. A stop marker (flag bit 1, opusLen 0)
// ends a burst: the receiver flushes and resets its decoder. Whisper (bit 0) halves the
// attenuation radius. Radio (bit 2) is heard by every player in the speaker's level, all alike, with no distance or pan, over static. The
// host clears it, sent or relayed, while the server rule voice.radio_reach_all is off, so the frame is a normal voice, and
// drops a frame that carries it while its game runs an event (coop/net/radio_relay); a stop marker carries no radio bit and
// always passes. Toy (bit 3) is a repeater toy's voice, on a sequence of its own per speaker and on the toy's
// channel; it never carries the radio bit, and the host takes one only from a player whose toy plays. The speaker is the
// header's senderSlot.
inline constexpr int kVoiceMaxOpusBytes = 200;  // encoder hard cap (48 kbps VOIP ~ 120 B typical)
inline constexpr uint8_t kVoiceFlagWhisper = 0x01;
inline constexpr uint8_t kVoiceFlagStop    = 0x02;
inline constexpr uint8_t kVoiceFlagRadio   = 0x04;
inline constexpr uint8_t kVoiceFlagToy     = 0x08;
struct VoiceFramePayload {
    uint8_t  flags;     // kVoiceFlag*
    uint8_t  _pad;
    uint16_t opusLen;   // 0 for the stop marker
    uint32_t seq;       // per-sender voice seq (NOT the header seq)
    uint8_t  opus[kVoiceMaxOpusBytes];
};
inline constexpr int kVoiceFrameHeadBytes = 8;  // payload bytes before opus[]
struct VoiceFramePacket {
    PacketHeader      header;  // 20
    VoiceFramePayload body;    // 8 + opusLen on the wire
};
static_assert(sizeof(VoiceFramePayload) == kVoiceFrameHeadBytes + kVoiceMaxOpusBytes,
              "VoiceFramePayload layout drifted");
static_assert(sizeof(VoiceFramePacket) == 228,  // 20+8+200; kMaxPacketBytes (256) declared below
              "VoiceFramePacket must fit one datagram");

// Voice presence for the icon surfaces (ReliableKind::VoiceState).
struct VoiceStatePayload {
    uint8_t micMuted;       // 1 = the peer muted its mic
    uint8_t voiceDisabled;  // 1 = the peer turned the voice module off entirely
    uint8_t _pad[2];
};
static_assert(sizeof(VoiceStatePayload) == 4, "VoiceStatePayload must be 4 bytes");

// The radios' jam (ReliableKind::RadioJam).
struct RadioJamPayload {
    uint8_t jammed;         // 1 = the host's game runs an event, 0 = it does not
    uint8_t _pad[3];
};
static_assert(sizeof(RadioJamPayload) == 4, "RadioJamPayload must be 4 bytes");

// The repeater toy's voice (ReliableKind::ToyVoiceAsk, ToyVoiceState): the ops, modes and reasons are those of
// coop/voice/toy_voice_table.h.
struct ToyVoiceAskPayload {
    uint32_t eid;       // the toy's element
    uint32_t serial;    // the entry's serial the sender saw; 0 = no entry
    uint8_t  op;        // toy::Op
    uint8_t  _pad;
    uint16_t length;    // with Done: the recording's, tenths of a second
};
static_assert(sizeof(ToyVoiceAskPayload) == 12, "ToyVoiceAskPayload must be 12 bytes");
struct ToyVoiceStatePayload {
    uint32_t eid;
    uint32_t serial;    // 0 = no entry
    uint8_t  mode;      // toy::Mode; Empty ends the entry
    uint8_t  speaker;   // toy::kNobody when none
    uint8_t  streamer;
    uint8_t  reason;    // toy::Reason, in the answer to one press
    uint16_t length;    // the recording's, tenths of a second
    uint8_t  presser;   // whose press made this state or is answered by it (a peer slot); toy::kNobody when none
    uint8_t  _pad;
};
static_assert(sizeof(ToyVoiceStatePayload) == 16, "ToyVoiceStatePayload must be 16 bytes");

// A wall-attach component's stick or unstick (PropStickState): the prop by key (eid as fallback)
// and which field the Blueprint set (bit 0 frozen, bit 1 static), or 0 for an unstick. A stick
// carries the commit-time transform the receiver pre-poses to before replaying the component's own
// forceStick; an unstick carries the prop's transform and velocity once the unsticking peer's body
// freed it, which a pry's kick is part of, and the receiver lets its copy go from there.
struct PropStickStatePayload {
    WireKey  key;
    uint32_t elementId;
    uint8_t  flags;      // bit0 = frozen, bit1 = static; 0 = unstuck
    uint8_t  _pad;       // zeroed
    uint16_t holdGen;    // the sticking peer's hold, which the stick closes; 0 on an unstick
    float locX, locY, locZ;
    float rotPitch, rotYaw, rotRoll;
    float linVelX, linVelY, linVelZ;  // cm/s, an unstick's; zero on a stick
    float angVelX, angVelY, angVelZ;  // deg/s, an unstick's; zero on a stick
};
static_assert(sizeof(PropStickStatePayload) == 88, "PropStickStatePayload must be 88 bytes");

// A client's pry of a prop (PryAsk): the prop by key, and the prying crowbar's right vector as the client read it, which
// a plank's pry turns into its angular kick (x150, the game's own formula). The host renormalises it: a client's kick
// is a direction, never a magnitude.
struct PryAskPayload {
    WireKey key;                   // 32 -- the pried prop's key
    float   kickX, kickY, kickZ;   // 12 -- the crowbar's right vector, finite
};
static_assert(sizeof(PryAskPayload) == 44, "PryAskPayload must be 44 bytes");
static_assert(sizeof(PryAskPayload) <= 256 - 20 - 8, "PryAskPayload must fit in one reliable datagram");

// A child-actor prop the host broke (ChildPropBreak): its class, and its portable key (coop/element/portable_identity).
struct ChildPropBreakPayload {
    WireKey cls;   // 32
    WireKey key;   // 32
};
static_assert(sizeof(ChildPropBreakPayload) == 64, "ChildPropBreakPayload must be 64 bytes");

// A client's swing at one (ChildPropHitAsk): the damage it claims, which the host caps at the held item's most, and the
// struck point, which the host judges.
struct ChildPropHitAskPayload {
    WireKey cls;         // 32
    WireKey key;         // 32
    float   damage;      // 4
    float   hitLoc[3];   // 12
};
static_assert(sizeof(ChildPropHitAskPayload) == 80, "ChildPropHitAskPayload must be 80 bytes");

// A guest's wall or nail (BuildPlaceAsk), as its tool placed it. `nail` is the class's place in building_state's kNailClasses, 0
// for a wall; `shape` the wall builder's own shape, 0 for a nail; a nail's scale is 1.
enum class BuildPlaceVerb : uint8_t { Wall = 1, HandNail = 2, Pin = 3, GunNail = 4, HammerNail = 5 };
struct BuildPlaceAskPayload {
    uint8_t verb;       // 1 -- BuildPlaceVerb
    uint8_t nail;       // 1
    uint8_t shape;      // 1
    uint8_t _pad;       // 1 -- zero; the host refuses an ask that sets it
    float   loc[3];     // 12
    float   rot[3];     // 12 -- pitch, yaw, roll
    float   scale[3];   // 12
};
static_assert(sizeof(BuildPlaceAskPayload) == 40, "BuildPlaceAskPayload must be 40 bytes");

enum class BuildPlaceReason : uint8_t { Tool = 0, Reach = 1, Rule = 2, Held = 3, Full = 4, Failed = 5, Dead = 6, Missed = 7,
                                        Count };
// `verb` and `nail` are the refused ask's own bytes, so the guest that keeps nothing per ask knows what its tool gave up.
struct BuildPlaceRefusedPayload {
    uint8_t reason;     // 1 -- BuildPlaceReason
    uint8_t verb;       // 1 -- BuildPlaceVerb
    uint8_t nail;       // 1
};
static_assert(sizeof(BuildPlaceRefusedPayload) == 3, "BuildPlaceRefusedPayload must be 3 bytes");
// One end of a wire (coop/props/wire_sync): a prop or a building piece by element id, or another wire by its save key with
// which of its two ends was hit; and the place in that actor's own frame, centimetres.
inline constexpr uint8_t kWireEndProp = 1;
inline constexpr uint8_t kWireEndBuilding = 2;
inline constexpr uint8_t kWireEndWire = 3;
inline constexpr size_t kWireKeyChars = 32;
struct WireEnd {
    uint8_t  kind;                 // 1 -- kWireEnd*
    uint8_t  comp;                 // 1 -- a wire's hit end: 1 its first, 2 its second, 0 neither; 0 for the others
    uint8_t  _pad[2];              // 2 -- zero
    uint32_t eid;                  // 4 -- the element id; 0 for a wire
    float    rel[3];               // 12
    char     key[kWireKeyChars];   // 32 -- a wire's save key, ended within the array; empty for the others
};
static_assert(sizeof(WireEnd) == 52, "WireEnd must be 52 bytes");

struct WireAskPayload {
    WireEnd a, b;  // 104 -- where the drawing began and ended
};
static_assert(sizeof(WireAskPayload) == 104, "WireAskPayload must be 104 bytes");

struct WireBornPayload {
    char    key[kWireKeyChars];  // 32
    WireEnd a, b;                // 104
};
static_assert(sizeof(WireBornPayload) == 136, "WireBornPayload must be 136 bytes");
static_assert(sizeof(WireBornPayload) <= 256 - 20 - 8, "WireBornPayload must fit in one reliable datagram");

struct WireCutPayload {
    char key[kWireKeyChars];  // 32
};
static_assert(sizeof(WireCutPayload) == 32, "WireCutPayload must be 32 bytes");

// A client's dig with a shovel or a rake (ScoopAsk), `what` naming what it dug. A trash pile: its element id
// (element::kInvalidId, 0xFFFFFFFF, for a pile with none) and its place; an id the host cannot resolve to a live pile
// is refused, and only an ask with no id is found by place. A murder kerfur's grave: elementId is the host's fixture
// number (AmbientFixtureState), and the place is not used to find it.
namespace scoop_what {
inline constexpr uint8_t kPile = 0;
inline constexpr uint8_t kGrave = 1;
}  // namespace scoop_what
struct ScoopAskPayload {
    uint32_t elementId;
    float    x, y, z;
    uint8_t  what;     // scoop_what
    uint8_t  _pad[3];  // zero
};
static_assert(sizeof(ScoopAskPayload) == 20, "ScoopAskPayload must be 20 bytes");
static_assert(sizeof(ScoopAskPayload) <= 256 - 20 - 8, "ScoopAskPayload must fit in one reliable datagram");

// What the host counts of one item a player owns (ItemContentState), sent to that player alone. `op` 0 sets the contents of the
// item named by `key` to `value` (the held item and the record of that key in the inventory); 1 gives back `value` to the item
// in the hand, which names no key, for a pour the host did not take (a refused or expired pour). A receiver drops an op past 1,
// a value that is not finite or negative, a set with no key, a restore with one, and a pad that is not zero.
struct ItemContentStatePayload {
    WireKey key;       // 32 -- the item's key; empty for op 1
    float   value;     // 4
    uint8_t op;        // 1
    uint8_t pad[3];    // 3 -- zero
};
static_assert(sizeof(ItemContentStatePayload) == 40, "ItemContentStatePayload must be 40 bytes");
static_assert(sizeof(ItemContentStatePayload) <= 256 - 20 - 8, "ItemContentStatePayload must fit in one reliable datagram");
inline constexpr uint8_t kItemContentOpSet = 0;
inline constexpr uint8_t kItemContentOpRestore = 1;

// A pried prop's state (PryState). `flags` bit 0 is pried; `brokenMask` bit N-1 is set once PhysicsConstraintN of a
// radiator or a security TV is broken (a plank has none). A nonzero mask implies pried.
namespace pry_flags {
inline constexpr uint8_t kPried = 0x01;
}  // namespace pry_flags
struct PryStatePayload {
    WireKey key;           // 32
    uint8_t flags;         // 1  -- pry_flags
    uint8_t brokenMask;    // 1  -- bits 0..3
    uint8_t _pad[2];       // 2  -- zero
};
static_assert(sizeof(PryStatePayload) == 36, "PryStatePayload must be 36 bytes");
static_assert(sizeof(PryStatePayload) <= 256 - 20 - 8, "PryStatePayload must fit in one reliable datagram");

// A thrown blade's stick or unstick (VelocityStick, VelocityStickAsk): the prop, its pose once stuck, and what it struck (a
// prop's key; empty for the world). `stuck` is one of the three below; a receiver drops any other value.
inline constexpr uint8_t kVelocityFreed = 0;        // freed: the copy runs its own awakeUnfreeze
inline constexpr uint8_t kVelocityStuck = 1;        // stuck now: frozen, hung, its cue played
inline constexpr uint8_t kVelocityStuckQuiet = 2;   // stuck before (a joiner's replay, a refused ask's answer): no cue
struct VelocityStickPayload {
    WireKey  key;               // 32 -- the stuck prop's key
    uint32_t eid;               // 4  -- its element id
    uint8_t  stuck;             // 1  -- kVelocityFreed, kVelocityStuck or kVelocityStuckQuiet
    uint8_t  pad[3];            // 3  -- 0
    float    x, y, z;           // 12 -- the prop's world location
    float    pitch, yaw, roll;  // 12 -- its rotation
    WireKey  struckKey;         // 32 -- the struck prop's key; empty for the world
};
static_assert(sizeof(VelocityStickPayload) == 96, "VelocityStickPayload must be 96 bytes");
static_assert(sizeof(VelocityStickPayload) <= 256 - 20 - 8, "VelocityStickPayload must fit in one reliable datagram");

// A client's garbage gun shot (GarbageShot): the camera's place and its forward, a unit vector. No speed: the host's own.
struct GarbageShotPayload {
    float x, y, z;     // 12 -- where the camera stood
    float fx, fy, fz;  // 12 -- where it looked
};
static_assert(sizeof(GarbageShotPayload) == 24, "GarbageShotPayload must be 24 bytes");
static_assert(sizeof(GarbageShotPayload) <= 256 - 20 - 8, "GarbageShotPayload must fit in one reliable datagram");

// A held tool's state or cue (HandToolShow).
inline constexpr uint8_t kHandToolFlame = 0;   // prop_flamethrower_C: a state, burning
inline constexpr uint8_t kHandToolCrank = 1;   // prop_equipment_flashlight_c_C: a cue, one crank
inline constexpr uint8_t kHandToolArir = 2;    // prop_arirGun_C: a state, opened; a cue, one shot
inline constexpr uint8_t kHandToolCount = 3;
inline constexpr uint8_t kHandToolOff = 0;
inline constexpr uint8_t kHandToolOn = 1;
inline constexpr uint8_t kHandToolCue = 2;
struct HandToolShowPayload {
    uint8_t slot;  // the holder; a client's is read off its link, not from here
    uint8_t tool;  // kHandToolFlame, kHandToolCrank or kHandToolArir
    uint8_t what;  // kHandToolOff, kHandToolOn or kHandToolCue
    uint8_t pad;
    uint32_t eid;  // HOST: an arir gun that lies loose and fired on a hard hit, by element id; else 0
};
static_assert(sizeof(HandToolShowPayload) == 8, "HandToolShowPayload must be 8 bytes");

// A kerfur conversion request (KerfurConvertRequest): the element id of the form whose verb the
// client's gate refused (a character when toProp is 1, a prop when 0). The host resolves it,
// validates the actor and runs the Blueprint verb; a conversion rides KerfurConvert, and a refusal
// sends nothing, since the client converted nothing.
struct KerfurConvertPayload {
    uint32_t elementId;  // the dying form's host-range mirror eid; the host resolves the actor and the kerfur id
    uint8_t  toProp;     // 1 = NPC -> prop (turn_off); 0 = prop -> NPC (turn on)
    uint8_t  _pad[3];    // zeroed
};
static_assert(sizeof(KerfurConvertPayload) == 8, "KerfurConvertPayload must be 8 bytes");

// A kerfur form transition (KerfurConvert), host to all: the stable kerfur id, the old form's eid
// the client destroys, the new form's eid, class and pose.
struct KerfurConvertBroadcastPayload {
    uint32_t      kerfurId;      // 4  -- the stable host-allocated KerfurId (spans both forms; for logs/correlation)
    uint32_t      oldEid;        // 4  -- the OLD-form wire eid the client destroys (its current mirror)
    uint32_t      newEid;        // 4  -- the new-form's host-range wire eid (the Npc/Prop mirror id to install)
    uint8_t       toForm;        // 1  -- 0 = NPC (prop->NPC turn on), 1 = prop (NPC->prop turn_off)
    uint8_t       _pad[3];       // 3
    float         locX, locY, locZ;            // 12 -- new-form actor world location
    float         rotPitch, rotYaw, rotRoll;   // 12 -- new-form actor rotation
    WireClassName newClassName;  // 64 -- the new-form class (e.g. "prop_kerfurOmega_C")
};
static_assert(sizeof(KerfurConvertBroadcastPayload) == 104, "KerfurConvertBroadcastPayload must be 104 bytes");
static_assert(sizeof(KerfurConvertBroadcastPayload) <= 256 - 20 - 8,
              "KerfurConvertBroadcastPayload must fit in one reliable datagram");

// A kerfur menu command (KerfurCommand), client to host: the head of a chunked blob (coop::kerfur_command_wire). The
// host takes the requester from the sender slot; a self-declared slot would be spoofable. `requestId` is the client's
// own count of its commands, from 1, which the host echoes in its answer (KerfurCommandAnswer) so the client knows
// which command it answers; it is also the blob's sequence. `flags` bit 0 says a record follows the head, `[u16 n][n
// bytes]` in coop/props/prop_record_wire's form: the held disc of a get_reports, and of no other command. Bit 1 says a
// prop's element id follows, a u32: the item of a take_object, and of no other command.
struct KerfurCommandPayload {
    uint32_t elementId;  // host Npc eid of the target kerfur
    uint32_t requestId;  // the sender's request number, from 1; 0 names no request
    uint8_t  command;    // coop::kerfur_command::Command
    uint8_t  flags;      // bit 0: a record follows; bit 1: an item's element id follows
    uint8_t  _pad[2];    // zeroed
};
static_assert(sizeof(KerfurCommandPayload) == 12, "KerfurCommandPayload must be 12 bytes");

// KerfurCommandAnswer's results and the reasons of a refusal (coop/creatures/kerfur_command_answer).
namespace kerfur_command_answer {
inline constexpr uint8_t kResultRefused = 0;  // the host judged the command and refused it: `reason` says why
inline constexpr uint8_t kResultWaits = 1;    // the host has no body for the sender yet, or its seams are settling
inline constexpr uint8_t kResultConsumedHeld = 2;  // get_reports took the disc the command carried: the client destroys its own

// Why the host refused a command it understood. The client words each itself; malformed or flooding requests are
// dropped and counted by the host and never answered, so they have no reason here.
enum class KerfurRefusal : uint8_t {
    Busy = 0,         // the kerfur is on a job (states 3 to 5), or the host cannot serve it for the sender
    Stale = 1,        // the element is gone or not live
    KillMode = 2,     // the kerfur is murderous
    QueueFull = 3,    // the sender's queue is full: said once a streak
    NotKerfur = 4,    // the element is not an Omega
    Unavailable = 5,  // the host cannot run it: its seams are refused or the verb did not run; or an untracked Omega
    TooFar = 6,       // the sender's body is out of reach of the kerfur
};
inline constexpr uint8_t kRefusalMax = static_cast<uint8_t>(KerfurRefusal::TooFar);
}  // namespace kerfur_command_answer

// The host's answer to one KerfurCommand (KerfurCommandAnswer): `requestId` echoes the command's, `result` is
// kerfur_command_answer::kResult*, `reason` a KerfurRefusal for a refusal and 0 otherwise.
struct KerfurCommandAnswerPayload {
    uint32_t requestId;
    uint8_t  result;
    uint8_t  reason;
    uint8_t  _pad[2];  // zeroed
};
static_assert(sizeof(KerfurCommandAnswerPayload) == 8, "KerfurCommandAnswerPayload must be 8 bytes");

// A Kerfus's live state (KerfusState), host to all: the plain kerfur by its host-range prop eid, the
// two flags a client shows and its energy (unclamped above 100 while it charges, as the game keeps it).
struct KerfusStatePayload {
    uint32_t elementId;  // the Kerfus's host-range prop eid
    uint8_t  flags;      // kerfus_state_flags
    uint8_t  _pad[3];    // zeroed
    float    energy;     // the host's energy
};
static_assert(sizeof(KerfusStatePayload) == 12, "KerfusStatePayload must be 12 bytes");

namespace kerfus_state_flags {
inline constexpr uint8_t kActive   = 0x01;  // `active`: on, following, draining
inline constexpr uint8_t kCharging = 0x02;  // `charging`: on a live cord
}  // namespace kerfus_state_flags

// A Kerfus verb (KerfusIntent), client to host: the action a client's gate refused on the Kerfus's
// actionOptionIndex or actionName, by the host-range prop eid its mirror is bound at.
struct KerfusIntentPayload {
    uint32_t elementId;  // the Kerfus's host-range prop eid
    uint8_t  action;     // enum_interactionActions: 8 on/off, 4 fix the servers, 6 pat
    uint8_t  _pad[3];    // zeroed
};
static_assert(sizeof(KerfusIntentPayload) == 8, "KerfusIntentPayload must be 8 bytes");

// DeskVerb's ops, buttons and verdicts (coop/interactables/desk_verb_intent).
namespace desk_verb {
inline constexpr uint8_t kOpPress = 0;    // client to host: a press
inline constexpr uint8_t kOpVerdict = 1;  // host to the presser: what became of it
inline constexpr uint8_t kOpStat = 4;     // host to the presser: add `level` to its own profile's stat named `text`
                                          // (ops 2 and 3 were the press's gloss and sound: now RequesterFeedback)
inline constexpr uint8_t kSave = 0, kDelete = 1, kDeckDrive = 2, kDeckSend = 3, kUpload = 4;
inline constexpr uint8_t kCompStart = 5, kCompStop = 6, kButtons = 7;  // the refiner's start and stop
inline constexpr uint8_t kRan = 0;          // the host ran the press
inline constexpr uint8_t kFar = 1;          // the presser's puppet is out of the desk's reach
inline constexpr uint8_t kMissed = 2;       // what the button acts on differs on the host's desk
inline constexpr uint8_t kUnavailable = 3;  // the host's desk, its buttons or its seams do not resolve
inline constexpr size_t  kTextCap = 120;
}  // namespace desk_verb

// A press on the main desk's save family and its answers (DeskVerb). A row hash is signal_wire::ContentHash
// of the row, 0 for an empty row or none; the op-0 fields describe what the button acts on as the presser
// saw it, and each answer echoes the press's seq.
struct DeskVerbPayload {
    uint8_t  op;             // desk_verb::kOp*
    uint8_t  button;         // desk_verb::kSave..kCompStop
    uint8_t  verdict;        // op 1: desk_verb::kRan..kUnavailable
    uint8_t  textLen;        // op 4: chars in text
    uint32_t seq;            // op 0: the presser's press count; echoed by ops 1 and 4
    uint32_t driveEid;       // op 0, deck drive, upload and refiner start: the slot's drive, 0 for none
    int32_t  level;          // op 4: the stat's delta
    uint64_t driveRow;       // op 0, deck drive and upload: the drive's row hash
    uint64_t selectedRow;    // op 0, deck drive and send: the deck's selected row hash
    uint64_t compRow;        // op 0, upload: the refiner's row hash; start and stop: its decode's (the row less its
                             //   level, id and isCopy, which a completion rewrites)
    float    signal[4];      // op 0, save and delete: the caught signal's x, y, z and frequency
    uint8_t  signalArmed;    // op 0, save and delete: a signal is caught (its object name is not None)
    uint8_t  _pad[3];        // zeroed
    char     text[desk_verb::kTextCap];  // op 4: the stat's name; ASCII
};
static_assert(sizeof(DeskVerbPayload) == 180, "DeskVerbPayload must be 180 bytes");
static_assert(sizeof(DeskVerbPayload) <= 228, "DeskVerbPayload must fit the inline reliable buffer");

// RequesterFeedback's ops (coop/requester_feedback).
namespace requester_feedback {
inline constexpr uint8_t kOpHint = 0;     // lib_C::addHint(text, hintType)
inline constexpr uint8_t kOpGloss = 1;    // lib_C::addGloss(text, glossLevel)
inline constexpr uint8_t kOpSound2D = 2;  // PlaySound2D of the sound whose full name is text
inline constexpr size_t  kTextCap = 200;
inline constexpr size_t  kHintTextMax = 160;  // a hint's UTF-8 bytes, cut at a code-point boundary
inline constexpr uint8_t kHintTypeMax = 2;    // the largest enum_notifyType the game's own callers pass
}  // namespace requester_feedback

// What a verb the host ran for a client showed on the host, for that client's machine to show (RequesterFeedback).
// `seq` echoes the request that caused it (0 when the verb has none); `text` is UTF-8 of textLen bytes: the hint's
// text, the gloss's name or the sound's full name (`Class /Pkg.Leaf`).
struct RequesterFeedbackPayload {
    uint32_t seq;
    uint8_t  op;         // requester_feedback::kOp*
    uint8_t  hintType;   // op 0: addHint's type (enum_notifyType)
    uint8_t  glossLevel; // op 1: addGloss's level
    uint8_t  textLen;
    float    volume;     // op 2
    float    pitch;      // op 2
    float    startTime;  // op 2
    uint8_t  uiSound;    // op 2: bIsUISound
    uint8_t  _pad[3];    // zeroed
    char     text[requester_feedback::kTextCap];
};
static_assert(sizeof(RequesterFeedbackPayload) == 224, "RequesterFeedbackPayload must be 224 bytes");
static_assert(sizeof(RequesterFeedbackPayload) <= 256 - 20 - 8, "RequesterFeedbackPayload must fit one reliable datagram");

// A release (PropRelease): the prop by key, and for a keyless trash entity the eid and its
// generation; its world transform and its inherited linear and angular velocity at the release edge.
// Sent once. It closes the hold `holdGen` names and carries the holder's physics flags at the edge,
// so a copy lets go from where the holder's did even when the hold's last poses were lost, a copy the
// grab never reached through a pose still gets the grab's unfreeze, and one the hold ended frozen
// stays so.
struct PropReleasePayload {
    WireKey key;
    float   linVelX;   // cm/s -- GetPhysicsLinearVelocity at release
    float   linVelY;
    float   linVelZ;
    float   angVelX;   // deg/s -- GetPhysicsAngularVelocityInDegrees at release
    float   angVelY;
    float   angVelZ;
    // The trash entity's eid, so a keyless clump's throw routes by identity; 0 = a keyed prop.
    uint32_t elementId;
    // The trash entity's generation; a release older than the eid's known generation is dropped.
    uint8_t  ctx;
    uint8_t  physFlags;  // propspawn_flags of the prop on the holder at the release edge
    uint16_t holdGen;    // the hold this release closes
    float    locX, locY, locZ;           // world cm at the edge
    float    rotPitch, rotYaw, rotRoll;  // degrees at the edge
    uint8_t  hasPose;    // 0: the prop was gone at the edge (pocketed), and the transform is unset
    uint8_t  _pad;
    // The throw's sequence: the game's own throw ran on the holder's copy (throwShit, which sets the launch
    // velocity) and minted this number, never 0; 0 = the release was not a throw. A receiver plays the thrown
    // event and the swing only for a nonzero one, and the host's grant of a thrown prop echoes it.
    uint16_t throwSeq;
};
static_assert(sizeof(PropReleasePayload) == 92, "PropReleasePayload must be 92 bytes");
// Every reliable payload carries this guard: a payload past one datagram's budget would be
// refused at send time, so catch it at compile time.
static_assert(sizeof(PropReleasePayload) <= 256 - 20 - 8,
              "PropReleasePayload must fit in one reliable datagram (kMaxReliablePayload)");

// The end of a host-driven prop's stream (PropDriveEnd): the eid, the claim generation the stream
// carried in PropPoseSnapshot.ctx, the host's physics flags at that instant (propspawn_flags, the
// receiver restores the same parity the join's converge does), the final pose, and the body's
// linear and angular velocity -- zero when it ended at rest, the coasting velocity when a hand
// took it. Once per claim. A client that syncs the prop sends it to the host too, with its own copy's
// values.
struct PropDriveEndPayload {
    uint32_t eid;                        // 4
    uint8_t  gen;                        // 1 -- the claim generation
    uint8_t  physFlags;                  // 1 -- propspawn_flags read off the host's copy
    uint8_t  _pad[2];                    // 2
    float    x, y, z;                    // 12 -- world cm
    float    pitch, yaw, roll;           // 12 -- deg
    float    linVelX, linVelY, linVelZ;  // 12 -- cm/s
    float    angVelX, angVelY, angVelZ;  // 12 -- deg/s
};
static_assert(sizeof(PropDriveEndPayload) == 56, "PropDriveEndPayload must be 56 bytes");
static_assert(sizeof(PropDriveEndPayload) <= 256 - 20 - 8,
              "PropDriveEndPayload must fit in one reliable datagram");

// Why a client asks to sync a prop (PropSyncClaim): one value per feeder, logged on the host. Wire-visible: the
// values are stable.
enum class PropSyncReason : uint8_t {
    DevDrill = 1,
    SwingerParent = 2,   // unused until the swinger-parent feeder
    BodyPush = 3,        // the client's own player walked into the prop and set it moving (coop/props/body_push)
    Ride = 4,            // the client's own player sits on the prop and drives it (coop/props/ride_claim)
    Tool = 5,            // the client's own physgun holds the prop (coop/props/ride_claim)
};

// A client's request to be a prop's syncer (PropSyncClaim): the prop by its key when it has one and by its host eid,
// and the claim's seq, which the answer echoes. One per claim episode; the seq is the client's own u16 counter.
struct PropSyncClaimPayload {
    WireKey  key;         // 32 -- the prop's Key; len 0 = keyless, the eid names it
    uint32_t eid;         // 4  -- the prop's host element id; 0 is malformed
    uint16_t seq;         // 2
    uint8_t  reason;      // 1  -- a PropSyncReason
    uint8_t  _pad;        // 1  -- zero
};
static_assert(sizeof(PropSyncClaimPayload) == 40, "PropSyncClaimPayload must be 40 bytes");
static_assert(sizeof(PropSyncClaimPayload) <= 256 - 20 - 8,
              "PropSyncClaimPayload must fit in one reliable datagram");

// What the host's PropSyncAnswer says. Wire-visible: the values are stable; 0 is never sent.
enum class PropSyncResult : uint8_t {
    Granted = 1,   // the claim opened a row; gen is the row's generation
    Revoked = 2,   // the host ended the sender's row; gen is the ended generation
    Refused = 3,   // the claim was refused; `refusal` says why
};

// Why the host refused a PropSyncClaim. Wire-visible: the values are stable; 0 = none (not a refusal).
enum class PropSyncRefusal : uint8_t {
    None = 0,
    NotReady = 1,       // the sender is not world-ready
    Unknown = 2,        // the eid is no live prop the channel can carry
    InHand = 3,         // a hand holds the prop
    HostAuthored = 4,   // a host verb or push has a row on it
    OtherSyncer = 5,    // another client's row (or the sender's own) is open on it
    OutOfReach = 6,     // the sender's puppet is beyond the intent reach
    Paced = 7,          // the sender's claim bucket is empty
    Pinned = 8,         // a nail pins the prop to the world (coop/building/building_nail Pinned)
};
inline constexpr unsigned kPropSyncRefusalCount = 9;

// Which opening a PropSyncAnswer answers. Wire-visible: the values are stable. Claim (0) is the answer to a PropSyncClaim
// the client sent; Throw (1) is the host's unasked grant of a thrown prop's syncer right (and the Revoked that ends it),
// whose `seq` is the throw sequence. The client matches a Throw grant only to a throw it has pending and a Claim grant
// only to a claim it has pending, so the two uint16 counters never meet.
enum class PropSyncKind : uint8_t {
    Claim = 0,
    Throw = 1,
};

// The host's verdict on one PropSyncClaim, or the end of a row it granted (PropSyncAnswer), to the claim's sender
// alone; or its grant of a thrown prop's syncer right (kind Throw). `seq` echoes the claim that opened the row, or is
// the throw's sequence for a Throw; `gen` is the granted or the ended generation (0 on a refusal).
struct PropSyncAnswerPayload {
    uint32_t eid;         // 4 -- the claim's eid
    uint16_t seq;         // 2
    uint8_t  gen;         // 1 -- the granted or the ended generation
    uint8_t  result;      // 1 -- a PropSyncResult
    uint8_t  refusal;     // 1 -- a PropSyncRefusal; None unless result is Refused
    uint8_t  kind;        // 1 -- a PropSyncKind
    uint8_t  _pad[2];     // 2 -- zero
};
static_assert(sizeof(PropSyncAnswerPayload) == 12, "PropSyncAnswerPayload must be 12 bytes");
static_assert(sizeof(PropSyncAnswerPayload) <= 256 - 20 - 8,
              "PropSyncAnswerPayload must fit in one reliable datagram");

// What became of the host's save (WorldSaved). Wire-visible: the values are stable; 0 is never sent.
enum class WorldSaveOutcome : uint8_t {
    Saved = 1,          // the world was gathered and written
    EventRunning = 2,   // an event was running: the game refused the save, or wrote the slot without the world
    Unknown = 3,        // the slot was written, but whether an event was running could not be read
};

// The host saved the world or tried to (WorldSaved): the host's count of its save attempts this session, for the
// logs, and what became of this one.
struct WorldSavedPayload {
    uint32_t saveNumber;   // 4 -- 1 for the session's first attempt
    uint8_t  outcome;      // 1 -- a WorldSaveOutcome
    uint8_t  _pad[3];      // 3 -- zero
};
static_assert(sizeof(WorldSavedPayload) == 8, "WorldSavedPayload must be 8 bytes");
static_assert(sizeof(WorldSavedPayload) <= 256 - 20 - 8,
              "WorldSavedPayload must fit in one reliable datagram");
// The host's refusal of a hold (PropHoldRefused): the prop by key, the refused hold by its holder's slot and the
// generation that holder minted at the grab, and the slot whose hold keeps the prop.
struct PropHoldRefusedPayload {
    WireKey  key;         // 32 -- the prop's Key, as the refused hold streamed it
    uint16_t holdGen;     // 2  -- the refused hold; never 0
    uint8_t  slot;        // 1  -- the refused holder, 1..kMaxPeers-1
    uint8_t  holder;      // 1  -- the slot whose hold keeps the prop, 0..kMaxPeers-1, or kHoldRefusedPinned
};
// PropHoldRefused's holder when no hold keeps the prop: a nail pins it to the world.
inline constexpr uint8_t kHoldRefusedPinned = 0xFF;
static_assert(sizeof(PropHoldRefusedPayload) == 36, "PropHoldRefusedPayload must be 36 bytes");
static_assert(sizeof(PropHoldRefusedPayload) <= 256 - 20 - 8,
              "PropHoldRefusedPayload must fit in one reliable datagram");
// A world food's condition (FoodState): the food by key, and the three fields its tick and its bites move.
struct FoodStatePayload {
    WireKey key;             // 32 -- the food's Key
    float   temperature;     // 4  -- kelvin
    float   ripeness;        // 4
    int32_t uses;            // 4
    float   poisonDelay;     // 4  -- prop_food_C's poison_delay, 0 when the food carries none: the host's value, and
    float   poisonStrength;  // 4  -- its poison_strength; a client's FoodRelease sends both as 0 and the host ignores them
};
static_assert(sizeof(FoodStatePayload) == 52, "FoodStatePayload must be 52 bytes");
static_assert(sizeof(FoodStatePayload) <= 256 - 20 - 8, "FoodStatePayload must fit in one reliable datagram");

// A placed radio or TV (MediaDeviceState).
struct MediaDeviceStatePayload {
    WireKey  key;      // 32 -- the device's Key
    uint64_t track;    // 8  -- ue_wrap::media_device::TrackId, 0 for none
    int64_t  ticks;    // 8  -- the player's time, 100 ns
    uint8_t  playing;  // 1
    uint8_t  mode;     // 1  -- playmode, 0 to 3
    uint8_t  refused;  // 1  -- 1 on the host's answer to the receiver's refused edit, else 0; a client never sets it
    uint8_t  _pad;     // 1  -- zero
    int32_t  channel;     // 4  -- a TV's, -1 for none
    float    volume;      // 4  -- a TV's
    float    brightness;  // 4  -- a TV's
    float    squeezeX;    // 4  -- a TV's
    float    squeezeY;    // 4  -- a TV's
    WireKey  camera;      // 32 -- a TV's: the camera lane's key of the camera on its screen, empty for none
};
static_assert(sizeof(MediaDeviceStatePayload) == 104, "MediaDeviceStatePayload must be 104 bytes");

// A client's bite of a world food (FoodBite).
struct FoodBitePayload {
    WireKey key;  // 32 -- the food's Key
};
static_assert(sizeof(FoodBitePayload) == 32, "FoodBitePayload must be 32 bytes");

// The food in the sender's hand (FoodHand).
struct FoodHandPayload {
    float   temperature;  // 4  -- kelvin
    float   ripeness;     // 4
    int32_t uses;         // 4
};
static_assert(sizeof(FoodHandPayload) == 12, "FoodHandPayload must be 12 bytes");
namespace plant_edit {
inline constexpr uint8_t kGrow = 1, kFertilizer = 2, kWater = 4, kFruitGrow = 8, kDryness = 16, kAmount = 32, kRow = 64;
// Not a value: this player harvested a ripe crop, whose yield the game drops into the world, and the host runs the harvest.
inline constexpr uint8_t kHarvest = 128;
}  // namespace plant_edit

// A plant (PlantState, PlantEdit).
struct PlantStatePayload {
    WireKey       key;               // 32 -- its save key
    WireClassName cls;               // 64
    WireKey       row;               // 32 -- its list_farmPlants row
    WireKey       attachParent;      // 32 -- the pot it stands in, or empty
    float         x, y, z;           // 12
    float         pitch, yaw, roll;  // 12
    float         grow;              // 4
    float         fertilizer;        // 4
    float         water;             // 4
    float         fruitGrow;         // 4
    float         dryness;           // 4 -- below zero: dead
    int32_t       amount;            // 4 -- a ripe bush's berries
    uint8_t       alive;             // 1 -- 0: it ended, and only `key` counts
    uint8_t       hideDirt;          // 1
    uint8_t       editMask;          // 1 -- PlantEdit: which values this player changed (plant_edit)
    uint8_t       _pad;              // 1 -- zero
};
static_assert(sizeof(PlantStatePayload) == 212, "PlantStatePayload must be 212 bytes");
static_assert(sizeof(PlantStatePayload) <= 256 - 20 - 8,
              "PlantStatePayload must fit one reliable datagram");

// A walking tree's size and landing (AmbientTreeState).
struct AmbientTreeStatePayload {
    uint32_t treeEid;  // 4 -- the tree's NPC element
    float    scale;    // 4 -- its mesh's
    uint8_t  landed;   // 1
    uint8_t  _pad[3];  // 3 -- zero
};
static_assert(sizeof(AmbientTreeStatePayload) == 12, "AmbientTreeStatePayload must be 12 bytes");

namespace ambient_fixture {
inline constexpr uint8_t kHole = 0;
inline constexpr uint8_t kBranch = 1;
// Not a fixture: the host has sent a joiner every one it holds, so a loaded branch nothing named is one the host lacks.
inline constexpr uint8_t kCensusEnd = 2;
// An Ariral warp arrow the picnic leaves (arirShipVanishing_C), a saved actor that stands where it was put.
inline constexpr uint8_t kShip = 3;
// The grave a murder kerfur climbs out of (murderKerfuroDig_C), a saved actor that stands where it was dug.
inline constexpr uint8_t kGrave = 4;
// The step its kerfur comes out at; a higher one is sent as this.
inline constexpr uint8_t kGraveLastStep = 7;
}  // namespace ambient_fixture

// A dirt hole, a beehive branch, a picnic warp arrow or a murder kerfur's grave (AmbientFixtureState), or the end of a
// joiner's census (family kCensusEnd, the rest zero).
struct AmbientFixtureStatePayload {
    uint32_t id;                // 4 -- the host's number for it
    float    x, y, z;           // 12
    float    pitch, yaw, roll;  // 12
    uint8_t  family;            // 1 -- ambient_fixture
    uint8_t  alive;             // 1 -- 0: the branch, the warp arrow or the grave ended (a hole's end never crosses)
    uint8_t  _pad[2];           // 2 -- zero
    WireKey  birthKey;          // 32 -- a branch: the key its nest had when the host first read it; a hole: len 0
    uint8_t  state;             // 1 -- a branch: 1 while the host's holds its nest; a grave: its step; else 0
    uint8_t  _pad2[3];          // 3 -- zero
};
static_assert(sizeof(AmbientFixtureStatePayload) == 68, "AmbientFixtureStatePayload must be 68 bytes");
static_assert(sizeof(AmbientFixtureStatePayload) <= 256 - 20 - 8,
              "AmbientFixtureStatePayload must fit in one reliable datagram");

// What a spawner's roll bears, as the wire numbers it: a sus hole, and the cone spawner's five (a prop_C under the row
// pinec_1, the food pinecone, the stick and the two crystals). A guest names no class.
enum class RollProduct : uint8_t {
    Hole = 0, Cone = 1, FoodCone = 2, Stick = 3, Crystal = 4, CrystalExplode = 5, Count
};

// A thing the client's own spawner rolled and did not bear (SpawnerRollIntent): which product, and where. The host
// places a hole by its own trace at that point, so no rotation crosses.
struct SpawnerRollIntentPayload {
    float   x, y, z;   // 12 -- finite, within kMaxCoord
    uint8_t product;   // 1 -- RollProduct
    uint8_t pad[3];    // 3 -- zero
};
static_assert(sizeof(SpawnerRollIntentPayload) == 16, "SpawnerRollIntentPayload must be 16 bytes");
static_assert(sizeof(SpawnerRollIntentPayload) <= 256 - 20 - 8,
              "SpawnerRollIntentPayload must fit in one reliable datagram");

// A robot cleaner's switch (RoombaState, RoombaIntent): the cleaner's prop element id and its `active`.
struct RoombaPayload {
    uint32_t eid;     // the cleaner's prop element id
    uint8_t  active;  // 1 on, 0 off: the state after the press (a state) or the one asked for (an intent)
    uint8_t  pad[3];  // zero
};
static_assert(sizeof(RoombaPayload) == 8, "RoombaPayload must be 8 bytes");

// A craft a client's player picked (CraftAsk): the workbench by host element id, and the crafting menu's pick, a
// list_craftrecipes row name and a 0 or 1, in ASCII, zero-terminated.
struct CraftAskPayload {
    uint32_t eid;
    char result[60];
};
static_assert(sizeof(CraftAskPayload) == 64, "CraftAskPayload must be 64 bytes");

// A recipe the host's save learned (CraftRecipe): a list_craftrecipes row name in ASCII, zero-terminated.
struct CraftRecipePayload {
    char name[64];
};
static_assert(sizeof(CraftRecipePayload) == 64, "CraftRecipePayload must be 64 bytes");

// A photo a client's player took (PhotoFlashAsk): the camera's place, and whether its flash fired.
struct PhotoFlashAskPayload {
    float loc[3];
    uint8_t flash;   // 1 the flash fired
    uint8_t pad[3];  // zero
};
static_assert(sizeof(PhotoFlashAskPayload) == 16, "PhotoFlashAskPayload must be 16 bytes");

// A state family's prop (PropActState): its element id, the family's state kind (1 a treasure chest, 2 a bee box, 3 a switch, 4 a
// butter churn's crank, 5 its level, 6 a vending machine, 7 a wasp nest, 8 a dodecahedron, 9 a rune, 10 fire, 11 an arir crate's alarm, 12 a stock prop (six bytes, coop/props/prop_act_kit), 13 a kitchen machine (ten), 14 a gadget (six), 15 a safe's lock and code (six), 16 a curio (six), 17 a critter (six), 18 a custom picture's name (0 to 60 bytes), 19 a prop's health (a float and the sync-time context byte, five bytes), 22 a kerfur's colour (twelve bytes), 23 a battery charger (twenty bytes)) and the
// family's own bytes of
// state, `len` of them (a chest's one byte of flags; a hive's flags byte and its honey; a switch's on byte and its level byte; a
// churn's crank one byte, its level the milk as a float and a butter byte; a vending machine's balance as an int32, a count byte and
// that many int16 stocks; a nest's active byte; a dodecahedron's isActive byte; a rune's active byte; a crate's alarm byte; a stock
// prop's class byte, flags byte and int32 value; a kitchen machine's the same six and then a float, a running microwave's seconds
// left: ten; a gadget's the same six, a tripod's angles or a clock's alarm packed in the int32; a safe's the same six, its flags bit 0 `locked` and bits 1..4 the password's digit count, the int32 the
// digits; a curio's and a critter's the same six, the prop's place in the family's class list, its flags and an int32 value; a kerfur's hue, saturation and value as floats; a battery charger's four slot energies as floats, -1 an empty slot, and its plugged count as an int32).
// The wire carries the 8 bytes before `bytes` and `len` bytes after them (the ShotReport shape). `join` is 1 for a joiner's
// snapshot, which plays no transition. `pad` is zero, and a receiver refuses a message that sets it; the family's own `valid`
// demands its exact length. The host sends every kind; a CLIENT sends one kind only, 19 (a prop it authors, damaged: its health),
// which the host judges and relays to the other clients (MediaDeviceState's way, one kind both ways). Kind 19's five bytes are the
// health float and a context byte (MTA's sync time context, CObjectSync.cpp:214): the host's count of the raises it made of the prop,
// which a client's report carries as the one it last took, so a report that was in flight when the host raised is dropped.
inline constexpr uint8_t kPropActStateMaxBytes = 200;
struct PropActStatePayload {
    uint32_t eid;
    uint8_t  kind;
    uint8_t  join;
    uint8_t  len;
    uint8_t  pad;
    uint8_t  bytes[kPropActStateMaxBytes];
};
static_assert(offsetof(PropActStatePayload, bytes) == 8, "PropActStatePayload's fixed part must be 8 bytes");
static_assert(sizeof(PropActStatePayload) == 208, "PropActStatePayload must be 208 bytes at its most");
static_assert(sizeof(PropActStatePayload) <= 256 - 20 - 8,
              "PropActStatePayload must fit in one reliable datagram (kMaxReliablePayload)");

// A metal detector's check (DetectorPulse): with an item found, the trace's hit, its normal (each axis times 127, -127 to
// 127) and the strength (0 to 255); with none, flags 0 and every other field 0. From a client `slot` is 0 and the host
// writes the sender's own; from the host it is the slot of the player whose detector it is.
inline constexpr uint8_t kDetectorFound = 1;   // the game's check found an item: the hit, normal and strength are its own
struct DetectorPulsePayload {
    float x, y, z;
    int8_t nx, ny, nz;
    uint8_t powr;
    uint8_t flags;
    uint8_t slot;
    uint8_t _pad[2];
};
static_assert(sizeof(DetectorPulsePayload) == 20, "DetectorPulsePayload must be 20 bytes");

// A cremator's fuel, valve and nozzle (CrematorFuel), named by the cremator lane's key.
struct CrematorFuelPayload {
    WireKey key;
    float   gas;      // gasAmount
    uint8_t pouring;  // 1 the valve is open
    uint8_t nozzleInCan;  // 1 isNozzleInGasCan
    uint8_t pad[2];   // zero
};
static_assert(sizeof(CrematorFuelPayload) == 40, "CrematorFuelPayload must be 40 bytes");
static_assert(sizeof(CrematorFuelPayload) <= 256 - 20 - 8, "CrematorFuelPayload must fit in one reliable datagram");

// One pour blob of a client's tipped bucket (BucketPourAsk): where it was born and its velocity, cm and cm/s.
struct BucketPourBlob {
    float px, py, pz;
    float vx, vy, vz;
};
inline constexpr uint8_t kBucketPourMaxBlobs = 8;
struct BucketPourAskPayload {
    uint32_t       eid;     // the bucket's element id
    uint8_t        count;   // 1..kBucketPourMaxBlobs
    uint8_t        pad[3];  // zero
    BucketPourBlob blobs[kBucketPourMaxBlobs];
};
static_assert(sizeof(BucketPourAskPayload) == 200, "BucketPourAskPayload must be 200 bytes");

// The water a client's bucket copy holds after its own tick changed it (BucketLevelAsk): the bucket by element id and its
// `height`, up or down.
struct BucketLevelAskPayload {
    uint32_t eid;    // the bucket's element id
    float    level;  // the client's copy's `height`, cm
};
static_assert(sizeof(BucketLevelAskPayload) == 8, "BucketLevelAskPayload must be 8 bytes");

// FloodState / FloodIntent. A burst pipe (burstWaterPipe_C) or a flood volume (waterVolume_basementFlooder_C), both placed in
// the level, is named by its object name. op 0 a pipe's state (`damaged`), op 1 a volume's level (getLevel's units), op 2
// a client's repair of a pipe.
inline constexpr uint8_t kFloodOpPipe = 0, kFloodOpLevel = 1, kFloodOpFix = 2;
struct FloodPayload {
    WireKey name;      // 32 -- the actor's object name
    float   level;     // 4 -- a volume's level
    uint8_t damaged;   // 1 -- a pipe burst
    uint8_t op;        // 1 -- kFloodOp*
    uint8_t _pad[2];   // 2 -- zero
};
static_assert(sizeof(FloodPayload) == 40, "FloodPayload must be 40 bytes");

// AtvSpawnAsk: where the client's spawn menu put its ATV, its yaw, and which: 0 an ATV (ATV_C), 1 the witch broom
// (car1_witch_C, an ATV's subclass).
struct AtvSpawnAskPayload {
    float x, y, z;     // 12
    float yaw;         // 4
    uint8_t kind;      // 1
    uint8_t _pad[3];   // 3 -- zero; the host refuses an ask whose padding is not
};
static_assert(sizeof(AtvSpawnAskPayload) == 20, "AtvSpawnAskPayload must be 20 bytes");

// SurfaceWash: a sink's, a toilet's or a shower's cleanliness, 0 dirty to 1 clean.
struct SurfaceWashPayload {
    WireKey key;    // 32 -- the fixture's Key
    float   value;  // 4  -- a client's: the change, -0.16..1 and not 0; the host's: the value, 0..1
};
static_assert(sizeof(SurfaceWashPayload) == 36, "SurfaceWashPayload must be 36 bytes");
// KerfurDressState (272): an Omega's outfit, by its NPC element id. `names` holds `count` rows of list_kerfurDrip, each
// 1..kKerfurDressMaxRowChars printable ASCII characters followed by one NUL, back to back from names[0]; every byte past
// the last NUL is zero. `flags` bit 0 says a pat plays on the Omega; the other bits and `pad` are zero. A pat carries the
// Omega's current rows too, so a receiver never strips what the Omega wears. The word is 224 bytes, inside one reliable
// datagram; the host refuses to send an outfit that does not pack (a longer row, more rows) and never cuts it short.
inline constexpr uint8_t kKerfurDressMaxRows = 8;
inline constexpr uint8_t kKerfurDressMaxRowChars = 26;
inline constexpr uint8_t kKerfurDressFlagPat = 1;
inline constexpr size_t  kKerfurDressNamesBytes = 216;   // eight rows of 26 characters and a NUL
struct KerfurDressPayload {
    uint32_t elementId;   // 4 -- the Omega's NPC element id (the host's)
    uint8_t  count;       // 1 -- 0..kKerfurDressMaxRows
    uint8_t  flags;       // 1 -- bit 0 a pat to play
    uint8_t  pad[2];      // 2 -- zero
    char     names[kKerfurDressNamesBytes];   // 216 -- the rows, NUL-terminated, back to back
};
static_assert(sizeof(KerfurDressPayload) == 224, "KerfurDressPayload must be 224 bytes");
static_assert(sizeof(KerfurDressPayload) <= 256 - 20 - 8,
              "KerfurDressPayload must fit in one reliable datagram (kMaxReliablePayload)");
static_assert(kKerfurDressMaxRows * (kKerfurDressMaxRowChars + 1) <= kKerfurDressNamesBytes,
              "eight full rows must fit the names field");

// KerfurDressIntent (273): this client's player patted the Omega.
struct KerfurDressPatPayload {
    uint32_t elementId;   // 4 -- the Omega's NPC element id
};
static_assert(sizeof(KerfurDressPatPayload) == 4, "KerfurDressPatPayload must be 4 bytes");

// SoundAt. The sound as its 1-based index into the table every peer builds the same way (coop/world/sound_catalog; 0 is
// none), the place, the volume and the pitch as the original call passed them, and the digest of the sender's table: a
// receiver whose own differs drops the sound. The attenuation and the callers that may play the sound are the table
// entry's, never the sender's.
struct SoundAtPayload {
    uint16_t sound;       // 2
    uint16_t pad;         // 2, zero
    float    loc[3];      // 12
    float    volume;      // 4
    float    pitch;       // 4
    uint32_t catalogue;   // 4
};
static_assert(sizeof(SoundAtPayload) == 28, "SoundAtPayload must be 28 bytes");
// GeneratorState / GeneratorIntent. A portable generator (prop_generatorP_C) is named by its save key. op 0 a state (fuel
// and active), op 1 a client's pour (`fuel` the gain its copy took), op 2 its press (`active` the state it wanted).
inline constexpr uint8_t kGeneratorOpState = 0, kGeneratorOpPour = 1, kGeneratorOpPress = 2;
struct GeneratorPayload {
    WireKey key;       // 32 -- the generator's save key
    float   fuel;      // 4 -- a state's fuel (0..100); a pour's gain; unread in a press
    uint8_t active;    // 1 -- running; the state a press wanted
    uint8_t op;        // 1 -- kGeneratorOp*
    uint8_t _pad[2];   // 2 -- zero
};
static_assert(sizeof(GeneratorPayload) == 40, "GeneratorPayload must be 40 bytes");

// The 3D printer's lane (coop/props/printer_sync). A model is its folder's name, UTF-8, 1 to 95 bytes, not terminated;
// a printed object is the host's element id of it, with its save key (an FName as text, up to 63 bytes) for a joiner's
// save-loaded copy.
inline constexpr int kPrintNameMax = 95;
inline constexpr int kPrintKeyMax = 63;
// PrintAsk. A client's press of the printer (its selectMesh and print, cancelled on its copy): the host's element id of the printer
// and the model. The host judges it by the node multivoid.printer.use (declared default granted), the printer, the name, the
// sender's reach of 8 m and the printer's state, and answers it with one PrintReply.
struct PrintAskPayload {
    uint32_t printerEid;           // 4
    uint8_t  nameLen;              // 1
    char     name[kPrintNameMax];  // 95
};
static_assert(sizeof(PrintAskPayload) == 100, "PrintAskPayload must be 100 bytes");
// PrintReply. The printer the ask named, and why the host did or did not start the job. Every ask is answered once.
inline constexpr uint8_t kPrintReplyPrinting = 0;        // the job started
inline constexpr uint8_t kPrintReplyNodeRefused = 1;     // the host withholds multivoid.printer.use from the asker
inline constexpr uint8_t kPrintReplyHostLacksModel = 2;  // the host holds no folder of that name
inline constexpr uint8_t kPrintReplyBusy = 3;            // the asker's job still runs (host); an earlier ask unanswered (client)
inline constexpr uint8_t kPrintReplyOutOfReach = 4;
inline constexpr uint8_t kPrintReplyPrinterActive = 5;   // the printer is printing
inline constexpr uint8_t kPrintReplyNoModel = 6;         // an empty or unusable model name
inline constexpr uint8_t kPrintReplyNoPrinter = 7;       // the host knows no printer of that element id
struct PrintReplyPayload {
    uint32_t printerEid;  // 4
    uint8_t  reason;      // 1
    uint8_t  pad[3];      // 3, zero
};
static_assert(sizeof(PrintReplyPayload) == 8, "PrintReplyPayload must be 8 bytes");
// PrinterModelRow. A guest takes it from the host alone, of exactly this size, with a hash that is not 0 and a length of
// 1 byte to the model file's bound (coop/printer_model/model_rows).
struct PrinterModelRowPayload {
    uint64_t hash;    // 8
    uint8_t  id[32];  // 32 -- the file's SHA-256
    uint32_t bytes;   // 4
};
static_assert(sizeof(PrinterModelRowPayload) == 44, "PrinterModelRowPayload must be 44 bytes");
// SkinRow. The skin file the host wears and gives out: the file's SHA-256, its length and its title. A guest takes it from
// the host alone, of exactly this size, with no flag but kSkinRowGone, a title of 1 to 48 bytes of UTF-8 with zeros behind
// it and a length of 1 byte to the skin file's bound; with kSkinRowGone the row of that id is taken back, and the length
// and the title are zero (coop/server_skins/skin_row).
inline constexpr uint8_t kSkinRowGone = 1u << 0;
inline constexpr size_t  kSkinTitleBytes = 48;
struct SkinRowPayload {
    uint8_t  id[32];                  // 32
    uint32_t bytes;                   // 4
    uint8_t  flags;                   // 1
    uint8_t  titleLen;                // 1
    char     title[kSkinTitleBytes];  // 48
};
static_assert(sizeof(SkinRowPayload) == 86, "SkinRowPayload must be 86 bytes");
// PrintedState. op kPrintedBorn: a printed object as the host holds it, where it rests; op kPrintedGone: destroyed on
// the host (eid alone). The hash is the host's model folder's, so a client tells its own copy from it.
inline constexpr uint8_t kPrintedBorn = 0;
inline constexpr uint8_t kPrintedGone = 1;
struct PrintedStatePayload {
    uint32_t eid;                    // 4
    uint8_t  op;                     // 1
    uint8_t  light;                  // 1 -- lightActive
    uint8_t  keyLen;                 // 1
    uint8_t  nameLen;                // 1
    int32_t  bites;                  // 4
    int16_t  half[3];                // 6 -- the model's half extent in its own space, whole cm
    int16_t  centre[3];              // 6 -- and its bounding centre; 0 when the host read none
    uint64_t hash;                   // 8
    float    loc[3];                 // 12
    float    rot[3];                 // 12 -- pitch, yaw, roll
    char     key[kPrintKeyMax + 1];  // 64
    char     name[kPrintNameMax];    // 95
    uint8_t  pad2;                   // 1
};
static_assert(sizeof(PrintedStatePayload) == 216, "PrintedStatePayload must be 216 bytes");
// PrinterJob. A printer began printing: the model (a folder name, its hash, so a player holding that folder builds it and
// any other a box of the bounds), the model's half extent and bounding centre in the printer mesh's space, in whole
// centimetres, where the printer's mesh sits, the printer's `offset` and the print colour of its sections (RGBA, 0..255).
// The resume fields are zero at a live start; sent to a joiner (flag kPrinterJobResumed) they are the printer's state at
// that moment. (The printer's tick state is the five floats s..moverY: a mirror parks the printer's brain, so the
// waypoint count and the mesh's rotation of the printer have no reader and are not sent.)
inline constexpr uint8_t kPrinterJobResumed = 1;
struct PrinterJobPayload {
    uint32_t printerEid;           // 4
    uint16_t job;                  // 2 -- per printer, never 0
    uint8_t  nameLen;              // 1
    uint8_t  flags;                // 1 -- bit 0: kPrinterJobResumed
    uint64_t hash;                 // 8
    int16_t  half[3];              // 6
    int16_t  centre[3];            // 6
    float    meshLoc[3];           // 12 -- the printer's `mesh`, relative location
    float    offset[3];            // 12 -- the printer's `offset`, the material's shift of the model
    uint8_t  colour[4];            // 4
    float    s;                    // 4 -- the reveal height, 0..300
    float    hz;                   // 4 -- `h`'s height
    float    headX;                // 4 -- `head`'s relative location, in `h`
    float    headY;                // 4
    float    moverY;               // 4 -- the mover's y
    char     name[kPrintNameMax];  // 95
    uint8_t  pad2[5];              // 5, zero
};
static_assert(sizeof(PrinterJobPayload) == 176, "PrinterJobPayload must be 176 bytes");
// PrinterJobEnd. The job ended: its object printed (kPrinterJobDone, productEid names it) or the printer went with no
// object (kPrinterJobGone, productEid 0).
inline constexpr uint8_t kPrinterJobDone = 0;
inline constexpr uint8_t kPrinterJobGone = 1;
struct PrinterJobEndPayload {
    uint32_t printerEid;  // 4
    uint32_t productEid;  // 4
    uint16_t job;         // 2
    uint8_t  reason;      // 1
    uint8_t  pad;         // 1, zero
};
static_assert(sizeof(PrinterJobEndPayload) == 12, "PrinterJobEndPayload must be 12 bytes");
// The progress stream (MsgType::PrinterProgress): one row per datagram, one datagram per running printer per sample, newest
// row per printer wins. A mirror takes a row of its job only and one of a later sample than the last it took.
struct PrinterProgressRow {
    uint32_t printerEid;  // 4
    uint16_t job;         // 2
    uint16_t seq;         // 2 -- this job's sample number, wrapping
    float    s;           // 4 -- the reveal height, 0..300
    float    hz;          // 4 -- `h`'s height
    float    headX;       // 4 -- `head`'s relative location, in `h`
    float    headY;       // 4
    float    moverY;      // 4 -- the mover's y
};
static_assert(sizeof(PrinterProgressRow) == 28, "PrinterProgressRow must be 28 bytes");
struct PrinterProgressPacket {
    PacketHeader       header;  // 20
    PrinterProgressRow row;     // 28
};
static_assert(sizeof(PrinterProgressPacket) == 48, "PrinterProgressPacket must be 48 bytes");
// PrintedIntent. op kPrintedLight: this client's player pressed its light, and `value` is the state its own body left (0 or
// 1), which the host sets and sends to every peer; kPrintedBite: this client's player took a bite (value 0).
inline constexpr uint8_t kPrintedLight = 0;
inline constexpr uint8_t kPrintedBite = 1;
struct PrintedIntentPayload {
    uint32_t eid;  // 4
    uint8_t  op;   // 1
    uint8_t  value; // 1
    uint16_t pad;  // 2
};
static_assert(sizeof(PrintedIntentPayload) == 8, "PrintedIntentPayload must be 8 bytes");

// A client's press of the toolgun's prop-properties tool (PropPropsIntent): the element it hit, the camera point it
// looked from and the point its shot struck in world centimetres, and the tool's own four values as the spawn menu set
// them. The host judges the first three; none is trusted.
struct PropPropsIntentPayload {
    uint32_t eid;          // 4  -- the hit actor's Element id on the sender
    float    origin[3];    // 12 -- the sender's camera location at the press
    float    hit[3];       // 12 -- the impact point of the shot
    uint8_t  isStatic;     // 1  -- the tool's isStatic
    uint8_t  isFrozen;     // 1  -- the tool's isFrozen
    uint8_t  isActive;     // 1  -- the tool's isActive
    uint8_t  isSleeping;   // 1  -- the tool's isSleeping
};
static_assert(sizeof(PropPropsIntentPayload) == 32, "PropPropsIntentPayload must be 32 bytes");
static_assert(sizeof(PropPropsIntentPayload) <= 256 - 20 - 8, "PropPropsIntentPayload must fit in one reliable datagram");

// Why the host sent a PropPropsState. Applied is the broadcast of a prop's flags after the tool set them; the rest are
// refusals to the sender alone. NotReady and Gone are not shown to the player; the others are.
enum class PropPropsReason : uint8_t {
    Applied     = 0,  // the host applied the press and read the flags back
    NotReady    = 1,  // the sender, its body or the host's classes were not ready; nothing was judged
    Gone        = 2,  // the element is no longer live
    Unsupported = 3,  // the element is not a prop the tool changes in multiplayer
    NoRight     = 4,  // the host withholds the tool from this player
    NoToolgun   = 5,  // the sender's hand holds no toolgun
    Held        = 6,  // someone is holding or dragging the prop
    OutOfSight  = 7,  // the sender's shot does not stand: too far from its body, off the prop, or blocked
    Busy        = 8,  // the host could not judge the sight or run the setter just now
    Count       = 9,
};

// A prop's flags on the host (PropPropsState): the element, its static, frozen and sleep, the active value the host's
// setter ran with (a prop keeps no such field, so it is the applied value), and why it was sent.
struct PropPropsStatePayload {
    uint32_t eid;          // 4 -- the prop's Element id on the host
    uint8_t  isStatic;     // 1
    uint8_t  isFrozen;     // 1
    uint8_t  isSleeping;   // 1
    uint8_t  isActive;     // 1 -- the active the host's setter ran with; 0 on a refusal
    uint8_t  reason;       // 1 -- PropPropsReason
};
static_assert(sizeof(PropPropsStatePayload) == 9, "PropPropsStatePayload must be 9 bytes");

// Whether a client's player has a walking mannequin's copy on screen (WalkerSeen).
struct WalkerSeenPayload {
    WireKey key;       // 32 -- the walker's prop key
    uint8_t seen;      // 1  -- 0 or 1
    uint8_t _pad[3];   // 3  -- zero
};
static_assert(sizeof(WalkerSeenPayload) == 36, "WalkerSeenPayload must be 36 bytes");
static_assert(sizeof(WalkerSeenPayload) <= 256 - 20 - 8, "WalkerSeenPayload must fit in one reliable datagram");

// What a prop that ends by its own act says between a guest and the host (PropSelfEnd).
enum class PropSelfEndWord : uint8_t { Contact = 1, Look = 2, Seen = 3, Unseen = 4 };
struct PropSelfEndPayload {
    uint32_t eid;       // 4  -- the prop's Element id on the host
    uint8_t  word;      // 1  -- PropSelfEndWord
    uint8_t  _pad[3];   // 3  -- zero
    float    place[3];  // 12 -- Contact: where the sender's copy touched, finite, within kMaxCoord; zero for the rest
};
static_assert(sizeof(PropSelfEndPayload) == 20, "PropSelfEndPayload must be 20 bytes");
static_assert(sizeof(PropSelfEndPayload) <= 256 - 20 - 8, "PropSelfEndPayload must fit in one reliable datagram");

// A walking mannequin of the host's (WalkerState): the walker's own `looking` (it holds still while it is true, the pose its
// copy takes) and the slot it hunts (0 the host, 0xFF none). The walker's anger does not cross: a copy's own fire is the fire
// lane's, and an angry walker's `looking` is false by the Blueprint's own formula and crosses as such.
struct WalkerStatePayload {
    WireKey key;       // 32 -- the walker's prop key
    uint8_t looking;   // 1  -- 0 or 1
    uint8_t target;    // 1  -- a slot below kMaxPeers, or 0xFF
    uint8_t _pad[2];   // 2  -- zero
};
static_assert(sizeof(WalkerStatePayload) == 36, "WalkerStatePayload must be 36 bytes");
static_assert(sizeof(WalkerStatePayload) <= 256 - 20 - 8, "WalkerStatePayload must fit in one reliable datagram");

// The base computer's short circuit (DeskShortState), or a client's (DeskShortRequest).
struct DeskShortPayload {
    uint8_t on;        // 1 -- 0 or 1: the host's desk shorts (a request is always 1)
    uint8_t _pad[3];   // 3 -- zero
};
static_assert(sizeof(DeskShortPayload) == 4, "DeskShortPayload must be 4 bytes");

// An open container's state (GarbageBinState), a chunked blob (blob_chunks) on the Default lane, little-endian:
// [u8 version][u8 key length][key][u8 flags][u16 count][count x entry], an entry [u8 length][key][u8 placed]
// [3 x f32 location][3 x i16 rotation, 65536 a turn]. The container's key and each listed prop's key are ASCII, 1 to 31
// chars; the list is every keyed prop its itemsInside holds, in its order, each with its place in the container's own
// frame as the host read it when it packed (placed 1), or zeros (placed 0: not attached to the container there). A
// receiver reads every length from the body and refuses what does not add up to it exactly, a version it does not know,
// a flag outside the two, a listed key equal to the container's own, a key listed twice, placed outside 0 and 1, and a
// location not finite or past kGarbageBinPlaceBoundCm on an axis. A refused message changes nothing.
inline constexpr uint8_t kGarbageBinVersion = 2;
inline constexpr uint8_t kGarbageBinCanHold = 0x01, kGarbageBinCanCollect = 0x02;
// The widest container's overlap box (the garbage container's) reaches 165 cm to a side of its origin and 204 cm up, and
// a prop's own origin lies its size past what the box overlaps: 10 m is far beyond any such place.
inline constexpr float kGarbageBinPlaceBoundCm = 1000.f;

// A client's break of a prop it authors that has a break body of its own (a container, a barrel), or its saw's cut of a prop
// (ContainerBreakRequest, op 1), and the host's refusal of it (op 2) or its word that the cut is made (op 3).
inline constexpr uint8_t kContainerBreakAsk      = 1;   // CLIENT->HOST: break this container, or make this cut
inline constexpr uint8_t kContainerBreakRefused  = 2;   // HOST->the requester: not broken or not cut, with a reason
inline constexpr uint8_t kContainerBreakDone     = 3;   // HOST->the requester: the cut is made (sawn 1, reason 0)
// The reason of an op 2. Zero on an op 1 and an op 3.
inline constexpr uint8_t kContainerBreakNotFound = 1;      // the host holds no live prop of that key, or someone else holds it
inline constexpr uint8_t kContainerBreakNotAuthor   = 2;   // the sender neither syncs nor holds it
inline constexpr uint8_t kContainerBreakNoSaw       = 3;   // a cut, with no hacksaw in the sender's applied hand
inline constexpr uint8_t kContainerBreakOutOfReach  = 4;   // the container is not within the sender's reach
inline constexpr uint8_t kContainerBreakTooFast     = 5;   // the sender is past its budget, or its queue of requests is full
inline constexpr uint8_t kContainerBreakNotReady    = 6;   // the sender's world was not ready
inline constexpr uint8_t kContainerBreakNotTaken    = 7;   // the host's call did not run, or the game does not saw it
inline constexpr uint8_t kContainerBreakNotBroken   = 8;   // it did not break: the host's copy stands after the call
struct ContainerBreakPayload {
    WireKey key;       // 32 -- the container's Key, or for a cut the sawn prop's
    uint32_t elementId;   // 4 -- a cut's prop by its element id, 0 when the client holds none; 0 for a hit or a fire
    uint8_t op;        // 1 -- kContainerBreakAsk, kContainerBreakRefused or kContainerBreakDone
    uint8_t fire;      // 1 -- a fireDamage (1) or an impactDamage (0); the request's, echoed by a refusal
    uint8_t sawn;      // 1 -- 1: the hacksaw's cut, which the host makes; always 1 on an op 3
    uint8_t reason;    // 1 -- kContainerBreak* on an op 2; 0 on an op 1 and an op 3
};
static_assert(sizeof(ContainerBreakPayload) == 40, "ContainerBreakPayload must be 40 bytes");

// One message of the drill filler (DevLoadFiller): its place in the run and the run's length; the rest is fill.
struct DevLoadFillerPayload {
    uint32_t seq;         // 4 -- 0..total-1
    uint32_t total;       // 4 -- the messages the host queued
    uint8_t  fill[220];   // 220 -- any bytes
};
static_assert(sizeof(DevLoadFillerPayload) == 228, "DevLoadFillerPayload must be 228 bytes");
static_assert(sizeof(DevLoadFillerPayload) <= 256 - 20 - 8,
              "DevLoadFillerPayload must fit in one reliable datagram");

// One row of the DevParityReport blob: a trash element the joiner has bound, its form (0 pile, 1 clump) and its pose.
struct DevParityEntry {
    uint32_t eid;                // 4
    uint8_t  form;               // 1 -- 0 pile, 1 clump
    float    x, y, z;            // 12 -- the actor's place
    float    pitch, yaw, roll;   // 12 -- the actor's rotation, degrees
};
static_assert(sizeof(DevParityEntry) == 29, "DevParityEntry must be 29 bytes");

// A drill's marker (DevDrillMarker): which drill it is for and one number the drill chose. The receiver keeps the last token
// per tag and counts the markers of each tag. A pad that is not zero is dropped.
struct DevDrillMarkerPayload {
    uint16_t tag;    // 2 -- coop::dev::drill_marker::Tag
    uint16_t pad;    // 2 -- zero
    uint32_t token;  // 4 -- the drill's own number
};
static_assert(sizeof(DevDrillMarkerPayload) == 8, "DevDrillMarkerPayload must be 8 bytes");

// One row of the DevContainerParity blob: a world container, how many records it holds and the hash of them.
struct DevContainerParityEntry {
    uint32_t eid;           // 4
    uint32_t records;       // 4
    uint64_t contentHash;   // 8 -- container_slice_wire::ContentHash of the contents
};
static_assert(sizeof(DevContainerParityEntry) == 16, "DevContainerParityEntry must be 16 bytes");

// A prop birth (PropSpawn): the class, the persistent key, the list_props row name that init()
// resolves the mesh, mass and collision from, the transform and scale, the physics flags, an
// initial velocity, the sender's element id, the save-time position for a join snapshot and the
// per-class save scalar. Inventory contents never cross; only the world identity does.
//
// physFlags: propspawn_flags.
// The look of a chip pile: the transform of the mesh a player sees, relative to the pile's root.
// The game's init() gives that mesh a random rotation and scale on every construction, a save load
// included, and saves neither, so every process that constructs a pile draws its own; the host's
// draw is the one every peer shows. Angles are 360/65536 degree steps, scales 1/4096 steps (0..16).
// sclX == 0 means "no look": the sender is not a pile, or could not read its mesh.
struct WirePileLook {
    int16_t  relPitch, relYaw, relRoll;   // 6
    uint16_t sclX, sclY, sclZ;            // 6
};
static_assert(sizeof(WirePileLook) == 12, "WirePileLook must be 12 bytes");

struct PropSpawnPayload {
    WireClassName className;       // 64 -- "Aprop_equipment_flashlight_C" etc.
    WireKey       key;             // 32 -- the persistent cross-peer Key
    // The list_props row name: an Aprop_C's mesh, mass and collision are resolved by init() from the
    // row named here (the class default is the cube row), so a mirror must carry it or it renders as
    // a white cube. len 0 for classes without a row (the trash families).
    WireKey       propName;        // 32 -- Aprop_C list_props row FName
    float         locX, locY, locZ;            // 12 -- world cm
    float         rotPitch, rotYaw, rotRoll;   // 12 -- FRotator (matches PropPose shape)
    float         scaleX, scaleY, scaleZ;      // 12 -- the sender's actor scale (part of the saved transform)
    uint8_t       physFlags;        // 1
    uint8_t       chipType;         // 1  -- the trash variant (enum_chipPileType); 0 for other props
    uint8_t       hasMatchPos;      // 1  -- match_form: matchX/Y/Z carry this trash entity's save-time position,
                                    //       and the value is the FORM the joiner loaded there
    uint8_t       pryMask;          // 1  -- a pried radiator's or security TV's broken joints (bit N-1 for
                                    //       PhysicsConstraintN); valid with propspawn_flags::kPried, else 0
    float         initLinVelX, initLinVelY, initLinVelZ;  // 12 -- initial velocity (cm/s), usually zero
    float         initAngVelX, initAngVelY, initAngVelZ;  // 12
    // The prop's element id in the sender's range (host range from the host, peer range from a
    // client's keyless trash entity). 0 = the sender had no element.
    uint32_t      elementId;        // 4
    // For a pile in a join snapshot: the pile's position at scratch-save time, which both peers loaded
    // from the same transferred save. The client's twin-destroy matches its save-loaded native against
    // this rather than the current pose, so a pile the host moved during the join window is
    // reconciled instead of duplicated. Valid iff hasMatchPos. The entity may have changed form since
    // the save (a pile grabbed in the window is a clump now; a clump that landed is a pile), so the
    // field says which form the joiner's own copy has: only a copy of the row's own form is bound,
    // and one of the other form is the stale twin of an entity that is expressed beside it.
    float         matchX, matchY, matchZ;   // 12 -- save-time position (world cm); valid iff hasMatchPos
    WirePileLook  look;                     // 12 -- a chip pile's visible mesh; absent (sclX 0) for anything else
};
static_assert(sizeof(PropSpawnPayload) == 220, "PropSpawnPayload must be 220 bytes");
static_assert(sizeof(PropSpawnPayload) <= 256 - 20 - 8,
              "PropSpawnPayload must fit in one reliable datagram");

namespace propspawn_flags {
inline constexpr uint8_t kSimulatePhysics = 0x01;
inline constexpr uint8_t kIsHeavy         = 0x02;
inline constexpr uint8_t kFrozen          = 0x04;
// The remaining Aprop_C bools the game's own loader restores before re-running init(), which
// derives physics and collision from them; the receiver raw-writes them before FinishSpawningActor.
inline constexpr uint8_t kStatic          = 0x08;  // Aprop_C.Static
inline constexpr uint8_t kSleep           = 0x10;  // Aprop_C.sleep
inline constexpr uint8_t kRemoveWOrespawn = 0x20;  // Aprop_C.removeWOrespawn
// The four bits above are the BIRTH recipe, raw-written before FinishSpawningActor so the prop's
// own init() derives physics and collision from them, a moment no later message can reach. A
// sender that spawns something new may state them as a default. kLiveState says they were read off
// the sender's live Aprop_C instead (PhysFlagsOf), and only then does a receiver make an existing
// copy's frozen and sleep match them (the join-window correction also makes static match).
inline constexpr uint8_t kLiveState       = 0x40;
// The host has this prop pried (coop/props/prop_pry_sync): the row's pryMask says which joints it has broken. A joiner
// records it and breaks them, as PryState would have told it. Read from the host's own rows only.
inline constexpr uint8_t kPried           = 0x80;
}  // namespace propspawn_flags

// PropDestroyPayload::flags.
namespace propdestroy_flags {
// HOST->the client whose destroy named a key and no element: the answer to it. The element is the one it ended, 0 for none.
inline constexpr uint8_t kAnswersKeyOnly = 0x01;
}  // namespace propdestroy_flags

// A prop death (PropDestroy): the key, and the sender's element id for the mirror binding. The
// sender's destroy observer captures the key before the engine destroys the actor.
struct PropDestroyPayload {
    WireKey  key;
    // The prop's element id in the sender's range; 0 = none. The receiver drains the mirror binding.
    uint32_t elementId;       // 4
    uint8_t  flags;           // 1 -- propdestroy_flags
    uint8_t  _pad[3];         // 3 -- alignment
};
static_assert(sizeof(PropDestroyPayload) == 40, "PropDestroyPayload must be 40 bytes");

// PropNametag. The prop is named by its key, the one name every copy of a prop shares. The tag is UTF-16 code
// units. The game takes a tag from the first line of a notebook page into an FName and bounds no length there (its
// page limit is 32 lines), so the bound is the FName's: the engine's name size of 1024 less its terminator (not
// measured here). The message is a chunked blob (BlobChunkPayload, coop/net/blob_chunks) on the Default lane, whose
// body is, little-endian: [op u8][reason u8][author u8][key length u8, 0..31][key][tag length u16][tag, UTF-16].
// A receiver reads every length from the body and refuses what does not add up to it exactly.
inline constexpr uint8_t kPropNametagRequest  = 1;   // CLIENT->HOST: my player's nametag on this prop
inline constexpr uint8_t kPropNametagPublish  = 2;   // HOST->ALL: this prop carries this tag
inline constexpr uint8_t kPropNametagRefused  = 3;   // HOST->the requester: its request was refused
inline constexpr int     kPropNametagMaxChars = 1023;
// Why a request was refused (op 3's `reason`).
inline constexpr uint8_t kPropNametagBadTag     = 1;   // the tag is empty, over kPropNametagMaxChars, holds a control unit or invalid UTF-16, or the body is malformed
inline constexpr uint8_t kPropNametagNoProp     = 2;   // the host holds no prop of that key
inline constexpr uint8_t kPropNametagNoItem     = 3;   // no nametag in the sender's hand, as the hand lane has it
inline constexpr uint8_t kPropNametagTooFast    = 4;   // the sender is past its budget
inline constexpr uint8_t kPropNametagOutOfReach = 5;   // the prop is not within the sender's reach
inline constexpr uint8_t kPropNametagNotTaken   = 6;   // the host's prop did not take the tag
inline constexpr uint8_t kPropNametagBusy       = 7;   // an earlier request of the sender still waits for its hand state

// PropDropIntentPayload::birthFlags.
namespace drop_birth {
inline constexpr uint8_t kNoRecord = 0x01;   // a new drawable paper: no save record follows, the host's own is the one
}  // namespace drop_birth

// A placement intent (PropDropIntent), client to host: the identity the host needs to spawn the
// authoritative prop by key (class, key, row name), the placement transform and scale, and the
// parity flags, and the velocity of the placed actor's root when the intent was authored (a place carries about
// zero; a thrown prop its launch, with `throwSeq` nonzero). No element id (the host allocates its own).
struct PropDropIntentPayload {
    WireClassName className;                    // 64 -- "prop_rock_C" etc. (R::ClassNameOf of the placed actor)
    WireKey       key;                          // 32 -- the persistent cross-peer save Key (loadData-restored)
    WireKey       propName;                     // 32 -- Aprop_C list_props row FName (white-cube parity)
    float         locX, locY, locZ;             // 12 -- placement world cm
    float         rotPitch, rotYaw, rotRoll;    // 12 -- placement FRotator
    float         scaleX, scaleY, scaleZ;       // 12 -- placed actor's GetActorScale3D
    float         linVel[3];                    // 12 -- the root's linear velocity (cm/s) at the drain
    float         angVel[3];                    // 12 -- the root's angular velocity (deg/s) at the drain
    uint8_t       physFlags;                    // 1  -- propspawn_flags (kStatic/kFrozen/kSleep/kRemoveWOrespawn parity)
    uint8_t       birthFlags;                   // 1  -- drop_birth bits; 0 for a place
    uint16_t      throwSeq;                     // 2  -- the throw's sequence (PropReleasePayload::throwSeq); 0 = a place
};
static_assert(sizeof(PropDropIntentPayload) == 192, "PropDropIntentPayload must be 192 bytes");
static_assert(sizeof(PropDropIntentPayload) <= 256 - 20 - 8, "PropDropIntentPayload must fit one datagram");

static_assert(sizeof(PropDestroyPayload) <= 256 - 20 - 8,
              "PropDestroyPayload must fit in one reliable datagram");

// The shared payload of every keyed on/off kind: the instance's key and the state after the edge.
// One generic channel in coop/interactables drives them.
struct KeyedTogglePayload {
    WireKey  key;        // 32 -- the instance's Key FName (string)
    uint8_t  action;     // 1  -- 0 = closed/off, 1 = open/on (the state AFTER the edge)
    uint8_t  _pad[7];    // 7  -- 8-byte alignment / reserved
};
static_assert(sizeof(KeyedTogglePayload) == 40, "KeyedTogglePayload must be 40 bytes");
static_assert(sizeof(KeyedTogglePayload) <= 256 - 20 - 8,
              "KeyedTogglePayload must fit in one reliable datagram");

// A GPU mining rig (MinerState, MinerIntent).
inline constexpr uint8_t kMinerOpState = 0, kMinerOpAnswer = 1, kMinerOpAdd = 2, kMinerOpClaim = 3;
inline constexpr uint8_t kMinerItemSlot = 0, kMinerItemGpu = 1, kMinerItemFan = 2;  // scrap_metal, miner_gpu, miner_fan
inline constexpr uint8_t kMinerItemClaim = 3;  // op 1 only: the answer is to a claim
// Op 1's reason, in `pad`: why the host did or did not run an ask. 0 is granted; 3 is no rig (no row, a stale or dead
// element, not a prop_miner_C); 6 is the game's own refusal (`upgrade` said no, or the claim paid nothing: the rig is
// unpowered or holds no points). 7 is the host's own count of a budget drop, which is never sent: a 7 on the wire is
// malformed.
inline constexpr uint8_t kMinerReasonGranted = 0, kMinerReasonNoHold = 1, kMinerReasonNotReady = 2, kMinerReasonNoRig = 3,
                         kMinerReasonNoBody = 4, kMinerReasonOutOfReach = 5, kMinerReasonGameRefused = 6,
                         kMinerReasonBudget = 7;
inline constexpr uint8_t kMinerReasons = 8;
struct MinerPayload {
    uint32_t eid;       // the rig's prop element id
    uint8_t  op;        // kMinerOp*
    uint8_t  item;      // ops 1, 2: kMinerItem* (op 1 answers a claim with kMinerItemClaim)
    uint8_t  granted;   // op 1: 1 the host's rig took it (equal to pad == 0); zero otherwise
    uint8_t  pad;       // op 0: the rig is powered (0 or 1). Op 1: the reason, kMinerReason*. Zero in an intent
    int32_t  gpus;      // op 0: upg_gpu
    int32_t  slots;     // op 0: upg_slots
    int32_t  fans;      // op 0: upg_fans
    int32_t  points;    // op 0: accumulatedPoints
    float    overheat;  // op 0
};
static_assert(sizeof(MinerPayload) == 28, "MinerPayload must be 28 bytes");

// Where an open swinger lid rests (SwingerRestPose): the container lane's key for the lid, as
// KeyedTogglePayload carries it, and the lid actor's world location (cm) and rotation (deg).
struct SwingerRestPosePayload {
    WireKey key;                          // 32 -- the container lane's portable key ("mv_" + 16 hex)
    float   locX, locY, locZ;             // 12
    float   rotPitch, rotYaw, rotRoll;    // 12
};
static_assert(sizeof(SwingerRestPosePayload) == 56, "SwingerRestPosePayload must be 56 bytes");
static_assert(sizeof(SwingerRestPosePayload) <= 256 - 20 - 8,
              "SwingerRestPosePayload must fit in one reliable datagram");

// A door verb intent (DoorVerbIntent): the door by the door lane's key, which entry verb, and the
// one argument of it a door's body reads. The press carries its action back as the client's own
// verb had it; a hit's damage is the only addDamage argument any door body reads (door_C and
// door_pryable_C), so the hit record, the impact and skipSetting are not carried.
namespace door_verb { constexpr uint8_t kPress = 0; constexpr uint8_t kHit = 1; constexpr uint8_t kPry = 2; }
struct DoorVerbIntentPayload {
    WireKey  key;        // 32 -- the door lane's key for the door
    uint8_t  verb;       // 1  -- door_verb::kPress (actionOptionIndex), kHit (addDamage), kPry (crowbarOpen)
    uint8_t  action;     // 1  -- kPress: the press's action; zero otherwise
    uint8_t  _pad[2];    // 2  -- zero
    float    damage;     // 4  -- kHit: the hit's damage; zero otherwise
};
static_assert(sizeof(DoorVerbIntentPayload) == 40, "DoorVerbIntentPayload must be 40 bytes");
static_assert(sizeof(DoorVerbIntentPayload) <= 256 - 20 - 8,
              "DoorVerbIntentPayload must fit one datagram");

namespace sleepingbag_intent {
constexpr uint8_t kUnwrap = 1;
constexpr uint8_t kFold = 2;
}  // namespace sleepingbag_intent

// The folded or deployed source prop by host eid, the verb, and the action byte of the press: 4 for a packed
// bag's unroll, 7 for a deployed bag's fold or a bunk mattress's take-off. No transform or spawned class comes from
// the client.
struct SleepingbagIntentPayload {
    uint32_t elementId;
    uint8_t  verb;
    uint8_t  action;
    uint8_t  reserved[2];
};
static_assert(sizeof(SleepingbagIntentPayload) == 8, "SleepingbagIntentPayload must be 8 bytes");
static_assert(sizeof(SleepingbagIntentPayload) <= 256 - 20 - 8,
              "SleepingbagIntentPayload must fit one datagram");

// A camera toggle intent (CameraToggleIntent): the camera by the lane's key, which of its two bits, and the value
// the sender's press wants it to have (the sender's own copy negated). The use of the camera is the active bit; the
// laptop's camera-light button is the light bit.
namespace camera_toggle { constexpr uint8_t kActive = 0; constexpr uint8_t kLight = 1; }
struct CameraToggleIntentPayload {
    WireKey  key;        // 32 -- the camera lane's key for the camera
    uint8_t  bit;        // 1  -- camera_toggle::kActive or kLight
    uint8_t  desired;    // 1  -- 0 = off, 1 = on
};
static_assert(sizeof(CameraToggleIntentPayload) == 34, "CameraToggleIntentPayload must be 34 bytes");
static_assert(sizeof(CameraToggleIntentPayload) <= 256 - 20 - 8,
              "CameraToggleIntentPayload must fit one datagram");

// The laptop widget's tab (LaptopTabReport, LaptopTabState): the switcher's active index. One layout for both kinds.
struct LaptopTabPayload {
    uint8_t index;  // 1 -- the switcher's ActiveWidgetIndex
    uint8_t pad;    // 1 -- zero
};
static_assert(sizeof(LaptopTabPayload) == 2, "LaptopTabPayload must be 2 bytes");
static_assert(sizeof(LaptopTabPayload) <= 256 - 20 - 8, "LaptopTabPayload must fit one datagram");

// The laptop's cameras (LaptopCameraReport, LaptopCameraState). `what` says which of the two values the message
// carries: one camera's word (its lane key, where it aims and its name), or the lit key, the camera picked last on the
// laptop (an empty key: none). One layout and one size for both.
namespace laptop_camera_wire {
inline constexpr uint8_t kWhatCamera = 0;
inline constexpr uint8_t kWhatLit = 1;
inline constexpr uint8_t kChangedAim = 1;   // `changed`: what a report's sender changed
inline constexpr uint8_t kChangedName = 2;
inline constexpr uint8_t kFlagAbsent = 1;   // `flags`: no state follows: no camera of the key here, or a dev red
inline constexpr uint8_t kFlagJoin = 2;     // `flags`: sent to a joiner at its world-ready
inline constexpr int kNameUnits = 16;       // UTF-16 units, what the game keeps of a typed name
}  // namespace laptop_camera_wire
struct LaptopCameraPayload {
    uint32_t number;   // 4  -- a report's number; the answer carries it to its sender, 0 to the others
    uint8_t  what;     // 1  -- laptop_camera_wire::kWhat*
    uint8_t  changed;  // 1  -- a report: kChanged* bits
    uint8_t  flags;    // 1  -- a state: kFlag* bits
    uint8_t  nameLen;  // 1  -- 0..kNameUnits
    WireKey  key;      // 32 -- the camera lane's key for the camera
    float    rotX;     // 4
    float    rotY;     // 4
    float    zoom;     // 4
    char16_t name[laptop_camera_wire::kNameUnits];  // 32
};
static_assert(sizeof(LaptopCameraPayload) == 84, "LaptopCameraPayload must be 84 bytes");
static_assert(sizeof(LaptopCameraPayload) <= 256 - 20 - 8, "LaptopCameraPayload must fit one datagram");

// The photo album's words (AlbumAsk, AlbumState). `n` holds `count` picture numbers; `From` holds one, the album's
// length, `Full` the number that found no room, `Anew` none. A client asks with Printed and Deleted alone.
enum class AlbumOp : uint8_t { From = 1, Anew = 2, Full = 3, Printed = 4, Deleted = 5 };
struct AlbumPayload {
    AlbumOp  op;
    uint8_t  count;  // 0..32
    uint16_t pad;    // zero
    uint32_t n[32];
};
static_assert(sizeof(AlbumPayload) == 132, "AlbumPayload must be 132 bytes");
static_assert(sizeof(AlbumPayload) <= 256 - 20 - 8, "AlbumPayload must fit one datagram");

// A keypad intent (KeypadIntent): the keypad by its Key and what the client's player did to it. A
// submit carries no verdict, since the host judges the code on its own copy; a keycard's verdict is
// the client's reading of the card against the door, taken only while the client holds a keycard.
namespace keypad_intent {
constexpr uint8_t kDigit = 0;    // arg: the digit, 0..9
constexpr uint8_t kSubmit = 1;   // the accept key, or a press off the keys
constexpr uint8_t kCancel = 2;   // the cancel key
constexpr uint8_t kKeycard = 3;  // arg: the keycard's verdict
constexpr uint8_t kReset = 4;    // a pass changer's use
constexpr uint8_t kMax = kReset;
}  // namespace keypad_intent
struct KeypadIntentPayload {
    WireKey  key;        // 32 -- the keypad's Key
    uint8_t  verb;       // 1  -- keypad_intent::k*
    uint8_t  arg;        // 1  -- kDigit: the digit; kKeycard: the verdict; zero otherwise
    uint8_t  _pad[2];    // 2  -- zero
};
static_assert(sizeof(KeypadIntentPayload) == 36, "KeypadIntentPayload must be 36 bytes");
static_assert(sizeof(KeypadIntentPayload) <= 256 - 20 - 8,
              "KeypadIntentPayload must fit one datagram");

// A device claim, a release, and the host's end of a claim (DeviceClaim): the claim key, the slot it concerns, the
// operation, the host's grant generation of the key and, for a refusal, why. The ops:
//   0 release  client to host: this peer lets the key go; host to all: the key is free (`slot` held it)
//   1 claim    client to host: this peer takes the key; host to all: `slot` holds it (on a grant); host to the
//              asker alone on a lost race: `slot` is the holder, and the asker, still inside, leaves
//   2 end      host to the holder: end the claim `gen` (the holder answers with a release, or the host ends it)
//   3 ended    host to all: the claim `gen` of `slot` was ended by the host; its holder loses it
//   4 refused  host to the asker alone, never a row of a table: the claim was refused for `reason`
// `rev` is the board revision the host's class provider (claim_classes::Rule::revisionOf) names for the key: it rides an
// op 0 or op 3 free of a key whose class has a provider and is zero otherwise; the host ignores a client's `rev`.
// An op 0 whose `slot` is kAnnounceNoHolder is the host's announce of a revision (no row ends, `slot` holds nothing).
// A client may send ops 0 and 1 only. `gen` rises per key on every grant of the host, wrapping 255 to 1 (0 = none);
// a holder obeys an op 2 or 3 only for the generation of its own claim.
namespace claim_op {
inline constexpr uint8_t kRelease = 0;
inline constexpr uint8_t kClaim = 1;
inline constexpr uint8_t kEndRequest = 2;
inline constexpr uint8_t kEnded = 3;
inline constexpr uint8_t kRefused = 4;
}  // namespace claim_op
// DeviceClaimPayload.reason of an op 4.
namespace claim_refusal {
inline constexpr uint8_t kNone = 0;
inline constexpr uint8_t kClassCap = 1;      // the key's class lets a peer hold this many
inline constexpr uint8_t kRowCap = 2;        // the peer holds as many keys as a slot may
inline constexpr uint8_t kCooldown = 3;      // the host asked this peer to end its claim of the key a moment ago
inline constexpr uint8_t kUnknownClass = 4;  // no class registered for the key
inline constexpr uint8_t kRate = 5;          // the peer claims faster than its budget
}  // namespace claim_refusal
struct DeviceClaimPayload {
    WireKey  key;        // 32 -- the device claim key
    uint8_t  slot;       // 1  -- the slot the op concerns (the holder; the holder of a lost race)
    uint8_t  op;         // 1  -- claim_op::k*
    uint8_t  gen;        // 1  -- the host's grant generation of the key (ops 1, 2, 3); zero otherwise
    uint8_t  reason;     // 1  -- claim_refusal::k* (op 4 only); zero otherwise
    uint32_t rev;        // 4  -- the class provider's revision of the key (ops 0 and 3, host to all); zero otherwise
};
// The `slot` of the host's announce of a revision (op 0): no peer holds anything; 0xFF stays "no slot".
inline constexpr uint8_t kAnnounceNoHolder = 0xFE;
static_assert(sizeof(DeviceClaimPayload) == 40, "DeviceClaimPayload must be 40 bytes");
static_assert(sizeof(DeviceClaimPayload) <= 256 - 20 - 8,
              "DeviceClaimPayload must fit in one reliable datagram");

// One sky signal on the wire: the game's row with the object name as a string (name indices are
// not cross-process stable). alpha is the expiry countdown; direction is gameplay-load-bearing,
// since the catch gate compares it to the panel's toggle.
struct WireSkySignal {
    float   x, y, z;          // 12 -- coordinates (FVector; also the cross-peer identity)
    int32_t type;             // 4
    float   strength;         // 4
    float   frequency;        // 4  -- identity tiebreaker (wire-copied exact)
    float   frequencySpread;  // 4
    float   polarity;         // 4
    float   polaritySpread;   // 4
    float   alpha;            // 4 -- widget Alpha: the 1->0 expiry countdown
    float   lifeTime;         // 4 -- widget LifeTime: the countdown divisor
    float   maxLifetime;      // 4 -- widget MaxLifetime (rolled 120-240)
    uint8_t direction;        // 1 -- widget Direction (catch-gate parity)
    uint8_t nameLen;          // 1
    char    objectName[14];   // 14 -- rolled names are short ("sat1"-class); truncation logged
};
static_assert(sizeof(WireSkySignal) == 64, "WireSkySignal must be 64 bytes");

// The sky signal set (SkySignalState) in parts of up to three rows; gen guards against mixing parts
// of two snapshots (a mismatch drops and waits for the next).
struct SkySignalStatePayload {
    uint8_t gen;       // snapshot generation (wraps; equality-checked only)
    uint8_t part;      // 0-based part index
    uint8_t parts;     // total parts in this snapshot (>=1)
    uint8_t count;     // rows in THIS part (<=3)
    uint8_t totalCount;// rows in the whole snapshot (receiver sanity/log)
    uint8_t _pad[3];
    WireSkySignal rows[3];
};
static_assert(sizeof(SkySignalStatePayload) == 200, "SkySignalStatePayload must be 200 bytes");
static_assert(sizeof(SkySignalStatePayload) <= 256 - 20 - 8,
              "SkySignalStatePayload must fit in one reliable datagram");

// The signal-catch replay (SkySignalCatch): the caught row from the host's desk struct and kind: 0 a
// catch, 2 a connect seed (applied like 0, never announced); the download's reset rides DishArm.
struct SkySignalCatchPayload {
    WireSkySignal row;          // 64 -- the caught signal's full row content
    uint8_t kind;               // 1  -- 0 = catch, 2 = a connect seed or a catch whose pinger left
    uint8_t _pad[3];            // 3
};
static_assert(sizeof(SkySignalCatchPayload) == 68, "SkySignalCatchPayload must be 68 bytes");

// The base computer's power level (LaptopPowerState).
struct LaptopPowerStatePayload {
    uint8_t chain;    // 1 -- 0 = none, 1 = in flight
    uint8_t target;   // 1 -- what the computer is on its way to: 0 off, 1 on, 2 unknown (both delays pending)
    uint8_t pad[2];   // 2 -- zero
};
static_assert(sizeof(LaptopPowerStatePayload) == 4, "LaptopPowerStatePayload must be 4 bytes");
static_assert(sizeof(LaptopPowerStatePayload) <= 256 - 20 - 8, "LaptopPowerStatePayload must fit one datagram");

// A client's press of the base computer's power button (LaptopPowerIntent).
struct LaptopPowerIntentPayload {
    uint8_t desired;  // 1 -- the value the client wants isOpened to take: 0 or 1
    uint8_t pad;      // 1 -- zero
};
static_assert(sizeof(LaptopPowerIntentPayload) == 2, "LaptopPowerIntentPayload must be 2 bytes");
static_assert(sizeof(LaptopPowerIntentPayload) <= 256 - 20 - 8, "LaptopPowerIntentPayload must fit one datagram");

// A client's reset of the base computer's loose parts (PcPartsResetIntent).
struct PcPartsResetIntentPayload {
    uint8_t zero;  // 1 -- zero
};
static_assert(sizeof(PcPartsResetIntentPayload) == 1, "PcPartsResetIntentPayload must be 1 byte");
static_assert(sizeof(PcPartsResetIntentPayload) <= 256 - 20 - 8, "PcPartsResetIntentPayload must fit one datagram");

// A portable PC's lid (PortablePcLidState).
struct PortablePcLidPayload {
    uint8_t  isOpened;    // 1 -- the lid is open
    uint8_t  _pad[3];     // 3 -- zeroed
    uint32_t eid;         // 4 -- the portable PC's element id
};
static_assert(sizeof(PortablePcLidPayload) == 8, "PortablePcLidPayload must be 8 bytes");
static_assert(sizeof(PortablePcLidPayload) <= 256 - 20 - 8, "PortablePcLidPayload must fit one datagram");

// The desk's scalar snapshot (DeskState), host to a joiner with adopt set; receivers write raw and
// run the desk's own refresh chain.
struct DeskStatePayload {
    float   dlPoFilterOffset;   // 4
    float   dlFrFilterOffset;   // 4
    float   dlPoFilterSpeed;    // 4
    float   dlFrFilterSpeed;    // 4
    float   dlDownloading;      // 4 -- float in the BP (0 = idle)
    float   dlResDetecPercent;  // 4 -- the live detection-needle percent
    float   coordCooldown;      // 4
    int32_t playVolume;         // 4 -- int32 in the BP (header-verified)
    int32_t dlPolarityDir;      // 4
    int32_t compMaxLevel;       // 4 -- claim-owner edit; the decode stream is CompState
    int32_t playSelectIndex;    // 4
    uint8_t dlActiveFrFilter;   // 1
    uint8_t dlActivePoFilter;   // 1
    uint8_t coordIsPing;        // 1 -- diagnostic only; receivers never adopt it (it is the ping machine's run flag)
    uint8_t adopt;              // 1
    float   remapMin;           // 4
    float   remapMax;           // 4
    uint8_t visualizerMode;     // 1
    uint8_t _pad[3];            // 3
};
static_assert(sizeof(DeskStatePayload) == 60, "DeskStatePayload must be 60 bytes");
static_assert(sizeof(DeskStatePayload) <= 256 - 20 - 8,
              "DeskStatePayload must fit in one reliable datagram");

// One coordinates-terminal event line (DeskLogLine), ASCII, without its CRLF.
struct DeskLogLinePayload {
    uint8_t len;        // 1 -- used bytes in line[]
    uint8_t _pad[3];    // 3
    char    line[120];  // 120 -- one event line WITHOUT the trailing CRLF
};
static_assert(sizeof(DeskLogLinePayload) == 124, "DeskLogLinePayload must be 124 bytes");

// SleepState: op-multiplexed, one fixed size. Every peer sleeps
// natively on its own machine; the wire carries who rests, and the host's sleeping flag.
//   ClientRest (client -> host)   state and bed: the sender's own rest state, sent on a change; alive 1 while its
//                                 player has not been dead since this rest began.
//   HostAsleep (host -> clients)  state 0/1: the host's own isSleep, on a change and at the join.
//   PeerRest   (host -> clients)  slot, state and bed: one peer's rest state (slot 0 = the host),
//                                 on a change, at the join for every peer not awake, and with
//                                 Awake when a peer leaves.
enum class SleepOp : uint8_t { ClientRest = 0, HostAsleep = 1, PeerRest = 2 };
// A peer's sleep state: awake, resting (in a bed, or fainted), dreaming (in a nightmare).
enum class SleepPeerState : uint8_t { Awake = 0, Resting = 1, Dreaming = 2 };
struct SleepStatePayload {
    uint8_t op;     // 1 -- SleepOp
    uint8_t state;  // 1 -- SleepPeerState; HostAsleep uses 0/1 only
    uint8_t slot;   // 1 -- PeerRest: the peer it describes (0 = the host); 0 for the other ops
    uint8_t alive;  // 1 -- ClientRest: 1 while the sender's player has not been dead since this rest began; else 0
    WireKey bed;    // 32 -- ClientRest / PeerRest: the bed's class name (empty: bedless or awake); empty for HostAsleep
};
static_assert(sizeof(SleepStatePayload) == 36, "SleepStatePayload must be 36 bytes");

// An event fire (EventFire), host to all: dispatch 0 runEvent, 1 runSpecialEvent, and the row name.
// Receivers replay only policy-allowlisted rows. No special-event field: the only special is a
// host-local random prank.
struct EventFirePayload {
    uint8_t dispatch;  // 1 -- event_fire_sync::FireKind (0 runEvent / 1 runSpecialEvent)
    char name[31];     // 31 -- the row/case FName, ASCII, NUL-bound (longest live row = 18 chars)
};
static_assert(sizeof(EventFirePayload) == 32, "EventFirePayload must be 32 bytes");

// One in-flight event (EventSnapshot), host to a joiner: the event's class, the mapped list_events
// row ('' when unmapped: logged and skipped) and its elapsed seconds.
struct EventSnapshotPayload {
    char className[48];   // 48 -- ASCII, NUL-bound (longest census class ~30 chars)
    char rowName[48];     // 48 -- ASCII, NUL-bound; '' = class->row map has no entry yet
    uint16_t elapsedSec;  // 2  -- clamped at 65535 (18 h; event phases run seconds-to-minutes)
};
static_assert(sizeof(EventSnapshotPayload) == 98, "EventSnapshotPayload must be 98 bytes");
static_assert(sizeof(EventSnapshotPayload) <= 256 - 20 - 8,
              "EventSnapshotPayload must fit in one reliable datagram");

// The radar alarm state (AlarmState); applied through the trigger's idempotent runTrigger.
struct AlarmStatePayload {
    uint8_t active;   // 1 -- 0/1, the desired trigger_alarm_C.active state
    uint8_t pad[3];   // 3 -- zeroed
};
static_assert(sizeof(AlarmStatePayload) == 4, "AlarmStatePayload must be 4 bytes");

// The signal-server simulation (ServerState), host to all: the farm's totals, and box by box the broken and damaged
// flags and the repair minigame type a break rolled, which the gamemode's repair widget enters with. A box is named by
// its id (coop/interactables/server_farm, a hash of its save key). A farm goes out in as many pages as it needs; a
// page stands alone and means nothing beyond its own entries, and one with no entries carries the totals. A page whose
// count is past what it holds, or that names an id twice, is refused whole.
inline constexpr int kServerStatePageBoxes = 34;
inline constexpr uint8_t kServerBroken  = 0x01;  // flags: the box's IsBroken
inline constexpr uint8_t kServerDamaged = 0x02;  // flags: its damaged (a break from damage pays no repair points)
struct ServerStateEntry {
    uint32_t id;        // 4 -- the box
    uint8_t  flags;     // 1 -- kServerBroken, kServerDamaged
    uint8_t  minigame;  // 1 -- the repair type (0..255; the game rolls a small index)
};
static_assert(sizeof(ServerStateEntry) == 6, "ServerStateEntry must be 6 bytes");
struct ServerStatePayload {
    int32_t  brokenServers;                          // 4   -- mainGamemode.brokenServers (aggregate mirror)
    float    effCalc;                                // 4   -- serverEfficiency_calc
    float    effDownl;                               // 4   -- serverEfficiency_downl
    float    timeBest;                               // 4   -- saveSlot.servertimeBest: the repair record (0 = none)
    uint8_t  count;                                  // 1   -- the entries in use, 0..kServerStatePageBoxes
    uint8_t  _pad[3];                                // 3   -- zeroed
    ServerStateEntry boxes[kServerStatePageBoxes];   // 204
};
static_assert(sizeof(ServerStatePayload) == 224, "ServerStatePayload must be 224 bytes");
static_assert(sizeof(ServerStatePayload) <= 256 - 20 - 8,
              "ServerStatePayload must fit in one reliable datagram (kMaxReliablePayload)");

// A player's finished repair (ServerRepair), client to host: the box by its id, and what the minigame's own reward
// reads -- its lol mode and the solve time -- so the host pays it in the same step as the fix. A sender without the
// reward fields leaves the bytes zero and kRepairSettles clear: fix only.
inline constexpr uint8_t kRepairSettles = 0x01;  // flags: the reward fields are filled
inline constexpr uint8_t kRepairLol     = 0x02;  // flags: the widget ran in lol mode (the larger rewards)
struct ServerRepairPayload {
    uint32_t id;      // 4 -- the box (coop/interactables/server_farm)
    uint8_t  flags;   // 1 -- kRepair* bits
    uint8_t  _pad;    // 1 -- zeroed
    uint16_t timeDs;  // 2 -- the solve time in tenths of a second, saturated; 0 = none
};
static_assert(sizeof(ServerRepairPayload) == 8, "ServerRepairPayload must be 8 bytes");
static_assert(sizeof(ServerRepairPayload) <= 256 - 20 - 8,
              "ServerRepairPayload must fit in one reliable datagram (kMaxReliablePayload)");

// A client's opened point sack (PointSackRedeem): the sack by key, the eid as the keyless fallback. Nothing
// else is trusted: the host reads the amount from its own copy.
struct PointSackRedeemPayload {
    WireKey  key;        // 32 -- the sack's save Key; len=0 -> keyless, resolve by eid
    uint32_t elementId;  // 4  -- the sack's Element id, 0 = none
    uint32_t _pad;       // 4  -- zeroed
};
static_assert(sizeof(PointSackRedeemPayload) == 40, "PointSackRedeemPayload must be 40 bytes");

// An achievement or advancement a client completed (AwardClaim): the kind and the entry's name, printable ASCII. The award is
// the host's own table's.
struct AwardClaimPayload {
    uint8_t kind;      // 1  -- 1 achievement, 2 advancement
    uint8_t len;       // 1  -- the name's length, 1..60
    uint8_t pad[2];    // 2  -- zeroed
    char    name[60];  // 60 -- the entry's name, not NUL-terminated
};
static_assert(sizeof(AwardClaimPayload) == 64, "AwardClaimPayload must be 64 bytes");

// One paid award's line (AwardPaid): who earned it, which entry and what it paid. The name is the game table's row name.
struct AwardPaidPayload {
    uint8_t slot;      // 1  -- who earned it, 0..kMaxPeers-1
    uint8_t kind;      // 1  -- 1 achievement, 2 advancement
    uint8_t pad[2];    // 2  -- zeroed
    int32_t points;    // 4  -- what it paid, above 0
    char    name[60];  // 60 -- the row's name, printable ASCII, NUL-padded
};
static_assert(sizeof(AwardPaidPayload) == 68, "AwardPaidPayload must be 68 bytes");
static_assert(sizeof(AwardPaidPayload) <= 256 - 20 - 8, "AwardPaidPayload must fit one reliable datagram");

// A client's press of a coffee device (CoffeeActionIntent): the device by its prop key, the same on every peer.
// The host pins the action to the brew itself, so no action byte travels.
struct CoffeeActionIntentPayload {
    WireKey key;  // 32 -- the vending machine's or the coffee maker's prop key
};
static_assert(sizeof(CoffeeActionIntentPayload) == 32, "CoffeeActionIntentPayload must be 32 bytes");
static_assert(sizeof(CoffeeActionIntentPayload) <= 256 - 20 - 8, "CoffeeActionIntentPayload must fit one datagram");

// A client's press of the tool gun's remover (RemoverRequest): the element it hit, the camera point it looked
// from and the point its shot struck, in world centimetres. The host judges all three; none is trusted.
struct RemoverRequestPayload {
    uint32_t elementId;  // 4  -- the hit actor's Element id on the sender
    float    origin[3];  // 12 -- the sender's camera location at the press
    float    hit[3];     // 12 -- the impact point of the shot
};
static_assert(sizeof(RemoverRequestPayload) == 28, "RemoverRequestPayload must be 28 bytes");

// Why the host did what it did with a RemoverRequest (RemoverResult). Removed, NotReady and Gone are not shown to the
// player; NoRight, Unsupported, Held, OutOfSight and Failed are.
enum class RemoverReason : uint8_t {
    Removed     = 0,  // the host removed the prop
    NotReady    = 1,  // the sender, its body or the host's classes were not ready; nothing was judged
    Gone        = 2,  // the element is no longer live (a second press, or another player's)
    Unsupported = 3,  // the element is not a prop the remover removes in multiplayer
    NoRight     = 4,  // the host withholds the remover from this player
    Held        = 5,  // someone is holding or dragging the prop
    OutOfSight  = 6,  // the sender's shot does not stand: too far from its body, off the prop, or blocked
    Failed      = 7,  // the host could not judge the sight, or its destroy left the prop live; shown as "not removable"
    Count       = 8,
};

// The host's answer to a RemoverRequest, to the sender alone.
struct RemoverResultPayload {
    uint32_t elementId;  // 4 -- the request's element id
    uint8_t  reason;     // 1 -- RemoverReason
    uint8_t  _pad[3];    // 3 -- zeroed
};
static_assert(sizeof(RemoverResultPayload) == 8, "RemoverResultPayload must be 8 bytes");

// What a player's cheat request asks for (CheatRequest). Append-only.
enum class CheatOp : uint8_t {
    SpawnItem = 1,  // `count` of the row `name`: in front of the sender (`target` 0xFF), at the player in slot `target`, or
                    // at the point `at` (`target` 0xFE)
    Points    = 2,  // `amount` credits added (or removed, when negative) on the host's balance
    Event     = 3,  // the game event named `name`
};

// Why the host did what it did with a CheatRequest (CheatResult). Ok and the notices the player sees are told to the
// player; the rest are the host's own count.
enum class CheatReason : uint8_t {
    Ok          = 0,  // the host did it
    Off         = 1,  // the sender does not hold the cheats right
    NotReady    = 2,  // the host cannot do it yet: no balance to read, no place for the asker or the target yet
    Rate        = 3,  // too many requests in a moment
    BadRequest  = 4,  // a shape the host refuses: an unknown op, a count or amount out of bounds, a name that is not text
    UnknownItem = 5,  // the host's game lists no such prop, or its class does not load
    UnknownEvent = 6, // the host's game has no such event
    Refused     = 7,  // an event or item the host does not offer a player: an event that is not Safe or is a story
                      // event, a prop that explodes, a row that ends the game, a character no lane shows
    NoTarget    = 8,  // the named target is not a player in the session
    Failed      = 9,  // the host ran it and the game refused or nothing came of it
    TooMany     = 10, // the creatures guests asked for are at their limit
    Count       = 11,
};

inline constexpr size_t kCheatNameMax = 64;
inline constexpr int    kCheatMaxCount = 10;           // items one request may spawn
inline constexpr int    kCheatMaxPoints = 100000;      // credits one request may add or remove (absolute)
inline constexpr uint8_t kCheatInFront = 0xFF;         // `target`: in front of the sender
inline constexpr uint8_t kCheatAtPoint = 0xFE;         // `target`: at `at`, facing `yaw`

// A client's cheat request (CheatRequest). `id` is the client's own and pairs the answer; `name` is ASCII, NUL-padded:
// a prop name from the host's own list, or an event name from its table.
struct CheatRequestPayload {
    uint32_t id;                  // 4  -- the client's request number, echoed in the answer
    int32_t  amount;              // 4  -- Points: the credits, signed
    uint8_t  op;                  // 1  -- CheatOp
    uint8_t  count;               // 1  -- SpawnItem: how many (1..kCheatMaxCount)
    uint8_t  target;              // 1  -- SpawnItem: kCheatInFront, kCheatAtPoint, or the slot of the player to spawn at
    uint8_t  _pad;                // 1  -- zeroed
    char     name[kCheatNameMax]; // 64 -- NUL-padded ASCII
    float    at[3];               // 12 -- kCheatAtPoint: the world point, cm; else zero
    float    yaw;                 // 4  -- kCheatAtPoint: the yaw, degrees; else zero
};
static_assert(sizeof(CheatRequestPayload) == 92, "CheatRequestPayload must be 92 bytes");
static_assert(sizeof(CheatRequestPayload) <= 256 - 20 - 8, "CheatRequestPayload must fit one reliable datagram");

// The host's answer to a CheatRequest, to the sender alone.
struct CheatResultPayload {
    uint32_t id;      // 4 -- the request's id
    uint8_t  op;      // 1 -- the request's CheatOp
    uint8_t  reason;  // 1 -- CheatReason
    uint16_t done;    // 2 -- SpawnItem: how many were spawned; otherwise 0
};
static_assert(sizeof(CheatResultPayload) == 8, "CheatResultPayload must be 8 bytes");

// The facts of one line of a guest's cheats (CheatNotice): one request that ran, or a run of them summed.
struct CheatNoticePayload {
    int32_t  points;              // 4  -- Points: what was moved, signed, not 0; else 0
    uint16_t count;               // 2  -- SpawnItem: how many were spawned; Event: how many times it ran; else 0
    uint8_t  slot;                // 1  -- the player who cheated, 1..kMaxPeers-1
    uint8_t  op;                  // 1  -- CheatOp
    char     name[kCheatNameMax]; // 64 -- SpawnItem, Event: NUL-padded ASCII; Points: all zero
};
static_assert(sizeof(CheatNoticePayload) == 72, "CheatNoticePayload must be 72 bytes");
static_assert(sizeof(CheatNoticePayload) <= 256 - 20 - 8, "CheatNoticePayload must fit one reliable datagram");

// DingusFound and DingusReport. A dingus is named by its save key, which it keeps through the inventory. A key on the wire is
// 1..31 printable ASCII characters (0x21..0x7E); a receiver refuses any other.
struct DingusFoundPayload {
    WireKey key;     // 32 -- the found dingus's save key
};
static_assert(sizeof(DingusFoundPayload) == 32, "DingusFoundPayload must be 32 bytes");

struct DingusReportPayload {
    WireKey key;     // 32 -- the save key of the dingus this client's touch found
};
static_assert(sizeof(DingusReportPayload) == 32, "DingusReportPayload must be 32 bytes");
// BucketState. A bucket or bag by host element id. A water bucket (kBucketPlain: prop_bucket_C and the mop bucket under it):
// `level` its height, `count` its soap, `progress` its alcoholP, kBucketAlcohol and kBucketAlcReady its alcohol and alcReady.
// A concrete bucket (prop_concreteBucket_C): `count` its units, `progress` its dryTimer, kBucketDry its dry. A cement bag
// (prop_cementBag_C): `count` its units. `seq` numbers the element's rows, rising by one per row the host sends for it.
inline constexpr uint8_t kBucketPlain = 0, kBucketConcrete = 1, kBucketBag = 2;
inline constexpr uint8_t kBucketAlcohol = 1, kBucketAlcReady = 2, kBucketDry = 4;
inline constexpr uint8_t kBucketAnswer = 8;   // the host's row to one asker: the answer to its BucketLevelAsk
struct BucketRow {
    uint32_t eid;       // 4
    uint8_t  type;      // 1 -- kBucketPlain, kBucketConcrete, kBucketBag
    uint8_t  flags;     // 1 -- kBucketAlcohol | kBucketAlcReady | kBucketDry | kBucketAnswer
    int16_t  count;     // 2
    float    level;     // 4
    float    progress;  // 4
    uint32_t seq;       // 4 -- the element's row number
};
static_assert(sizeof(BucketRow) == 20, "BucketRow must be 20 bytes");
inline constexpr int kBucketRowsMax = 10;
struct BucketStatePayload {
    uint8_t   count;                  // 1 -- 1..kBucketRowsMax
    uint8_t   _pad[3];                // 3 -- zero
    BucketRow rows[kBucketRowsMax];   // 200
};
static_assert(sizeof(BucketStatePayload) == 204, "BucketStatePayload must be 204 bytes");
static_assert(sizeof(BucketStatePayload) <= 256 - 20 - 8,
              "BucketStatePayload must fit in one reliable datagram (kMaxReliablePayload)");

// A client's ask to pocket, hold or use a world prop, to put on or take off an Omega's outfit item, or to use a held item on a
// bucket or a cement bag (PropActRequest),
// the host's answer (PropActReply) and the client's closing word (PropActCommit). `id` is the client's own, nonzero, and
// pairs the three; `eid` is the prop's element id on the sender.
// The family byte names the verb, and the host judges each verb by its own conditions (the game's pocket test, its
// hold test, its use test; an Omega family's by the game's equip rules and the hand lane); any other byte fits nothing.
// The Omega families (an Omega's put-on of the held outfit item, and its take-off of a worn one) name an Omega by its NPC
// element id and a list_kerfurDrip row in `verb`, the family-neutral argument every family beyond the three prop verbs
// carries in its own way (coop/props/prop_act_families).
// The bucket families name a world bucket or cement bag by its prop element id and carry the verb's word in `verb` (the first
// bytes, little-endian, the rest zero): BucketSoap (a held soap into a water bucket) the soap's amount, an int32 0..10;
// BucketJar (a held clean jar filled from a brewed bucket) nothing; BucketDip (a held sponge dipped in a water bucket) one byte,
// 1 when the client's copy has soap in it; BucketMix (a held cement bag onto a water bucket) the units the mix takes, an int32
// 1..20; BucketTrowel (a held trowel into a concrete bucket) nothing; BagTransfer (a held cement bag against a world bag) one
// byte, 0 a unit from the held bag to the world bag, 1 a unit from the world bag to the held bag.
inline constexpr uint8_t kPropActVerbBytes = 28;
// The Chest family (a treasure chest's open and its gold, which the host runs on its own copy) and the Hive family (bees put into
// a bee box, honey taken from one: the asker's copy replays the verb, the host spends the held item at the commit) name the prop
// by its element id and carry the op in the first byte of `verb`: Chest 1 open, 2 gold; Hive 3 bees, 4 honey. The Switch family (a
// light's, the hot plate's, the beacon's or the smoke detector's switch, which the host runs on its own copy) carries the WANTED
// state in `verb`: byte 0 on (0 or 1), byte 1 the hot plate's heat level (0..4), the rest zero; the spotlight's head names its
// tripod's element id. The ChurnCrank family (a butter churn's crank, which the host runs on its own copy) carries op 1 in the first
// byte of `verb`; the ChurnPour family (a held milk carton poured on a churn, the churn's butter taken: the asker's copy replays the
// verb, the host spends the carton at the commit) carries op 1 pour, 2 take. The Vending family (a vending machine's coin, buy and
// change, which the host runs on its own copy) carries the op in the first byte of `verb`: 1 a coin (bytes 1..4 a number of the
// asker's own, which its answer carries back; the host reads the coin from the hand lane), 2 a buy (the item's name, NUL-padded,
// in bytes 1..27), 3 change. The Rune family (a rune's grab, which the host runs on its own copy) carries an all-zero `verb`. The
// WaspNest, Dodec and Fire families have no verb: they are state only (the host's own game wakes them or sets them alight), so a request naming any is
// refused as an unknown family. Fire is an aspect of any burning prop (its state kind 10, one byte). The Crate family (the arir crate's
// alarm, which the host runs on its own copy) carries an all-zero `verb` and its state kind 11, one byte: `alarm`. Dead is the answer to
// an asker the host holds as dead, for every verb.
enum class PropActFamily : uint8_t { Pocket = 1, Use = 2, Hold = 3, OmegaPutOn = 4, OmegaTakeOff = 5, BucketSoap = 6, BucketJar = 7,
                                     BucketDip = 8, BucketMix = 9, BucketTrowel = 10, BagTransfer = 11, Chest = 12, Hive = 13,
                                     Switch = 14, ChurnCrank = 15, ChurnPour = 16, Vending = 17, WaspNest = 18, Dodec = 19, Rune = 20, Fire = 21,
                                     Crate = 22,
                                     // The families built on coop/props/prop_act_kit carry their op in verb[0] and its argument
                                     // after it, the rest zero; a state they keep is six bytes (the prop's class in the family,
                                     // a flags byte, an int32); the kitchen's adds a float after them, ten bytes.
                                     // Stock (a pizza's lid, a librarian candle's light, coop/props/prop_act_stock) takes no
                                     // argument; its state kind is 12.
                                     Stock = 23,
                                     // Kitchen (a microwave's, a mini oven's or a grill's control, asked as the state it wants,
                                     // coop/props/prop_act_kitchen); its state kind is 13.
                                     Kitchen = 24,
                                     // Consume (a client's own use that spends a count, replayed on its copy and committed,
                                     // coop/props/prop_act_consume) takes no argument and keeps no state kind.
                                     Consume = 25,
                                     // UsedOn (a held item used on a world prop that turns it into another,
                                     // coop/props/prop_act_usedon) carries its kind in verb[0], 1..8; TorchTake (a client's take
                                     // of a holder's torch, coop/props/prop_act_torch) nothing. Neither keeps a state kind.
                                     UsedOn = 26, TorchTake = 28,
                                     // HostAction (a client's action 4 on a bandage bag, scuba mask, toilet roll or brick stack,
                                     // coop/props/prop_act_hostact) carries its kind in verb[0], 1..4, and no state kind.
                                     HostAction = 27,
                                     // Gadget (a tripod's turn, a table clock's alarm, coop/props/prop_act_gadget) carries the
                                     // state it wants after its op; its state kind is 14.
                                     Gadget = 29,
                                     // Touch (a press on a prop of no state family, coop/props/prop_act_touch) takes no argument
                                     // and keeps no state kind.
                                     Touch = 30,
                                     // Self (a verb on the asker's own player: its keys, its eat's leftover,
                                     // coop/props/prop_act_self) names that player and keeps no state kind.
                                     Self = 31,
                                     // SafeLock (a safe's lock and its code, coop/props/prop_act_touch beside Touch, whose safe
                                     // opening it judges) is state only: no verb names it, its state kind is 15.
                                     SafeLock = 32,
                                     // Curio (coop/props/prop_act_curio) asks a sky piece's capture and a water toy's start, which the host
                                     // runs on its own copy; they take no argument. It tells an obelisk's waking, its looseness to a joiner, and
                                     // the other curios' state, as state kind 16.
                                     Curio = 33,
                                     // Critter (a duck's quack, an argm's take, a mining hit, coop/props/prop_act_critter) takes
                                     // no argument but the hit's struck point, three floats in verb[1..12];
                                     // its state kind is 17.
                                     Critter = 34,
                                     // PictureName (a client's pick of a picture on a frame, held poster, held rug or flag,
                                     // coop/custom_picture/custom_picture_names) carries op 1 (show a host picture) and the
                                     // first 8 bytes of its id in verb[1..8], or op 2 (clear); its state kind is 18, the piece's
                                     // `filename`: 0 to 60 printable ASCII bytes.
                                     PictureName = 35,
                                     // PropHealth (an aspect of any prop: the health of its physicsImpact component,
                                     // coop/props/prop_act_health) has no verb: state kind 19, a float and a context byte.
                                     // The host tells it, and a client that authors the prop reports it.
                                     PropHealth = 36,
                                     // PropTape (a client's left click with a held office tape on the prop it looks at,
                                     // coop/props/prop_act_tape) names the target prop by `eid` and carries op 1 in verb[0]; no
                                     // state kind. The host repairs the prop and counts the tape's uses; its answer carries the
                                     // outcome and the uses left (PropActReplyPayload::detail and ::count).
                                     PropTape = 37,
                                     // TrashPile (a take from a dispenser pile, coop/props/prop_act_trash) carries op 1 (by hand)
                                     // or 2 (by vacuum) in verb[0]; its state kind is 21, the pile's two counts.
                                     TrashPile = 39,
                                     // Opening (a loose order box opened or a wrapped burger unwrapped, which the host runs on
                                     // its own prop, coop/props/prop_act_opening) carries its kind in verb[0], 1 order box, 2
                                     // burger; no state kind. Its answer's detail is 1 for the burger that completed the host's
                                     // "burger" advancement, which stays.
                                     Opening = 40,
                                     // Erie (a client's feed, cut or pick-up of the living Erie, coop/props/prop_act_erie) names
                                     // the Erie by `eid`, its op in verb[0]; a feed also a press number (4 bytes) and the
                                     // hash of the held item's class and name (8). No state kind.
                                     Erie = 41,
                                     // Roll (a guest lays a rug or poster roll, coop/building/roll_act) names the roll by
                                     // `eid`: op 1 in verb[0] lays it on the floor under it; op 2 lays it at a place, six
                                     // floats after the op (location, then pitch, yaw, roll). A held candle is
                                     // laid by op 2 with its model (0 to 5) in the byte after them. No state kind.
                                     Roll = 42,
                                     // Piece (a guest takes up a laid rug, poster or candle, coop/building/roll_act) names the
                                     // building piece by `eid` and carries op 1 in verb[0]. No state kind.
                                     Piece = 43,
                                     // KerfurColour (a guest's pick on a coloured kerfur box or Kerfus,
                                     // coop/props/prop_act_kerfur_colour)
                                     // carries the colour's red, green and blue in `verb`, three floats; its state kind is 22,
                                     // its hsv.
                                     KerfurColour = 44,
                                     // Wall (a guest's act on a standing wall, coop/building/wall_act) names the building
                                     // piece by `eid` and carries its op in verb[0], 1 a wallfixer's stroke, 2 an unfinished
                                     // wall taken down. No state kind.
                                     Wall = 45,
                                     // Charger (a battery charger's put and take, coop/props/prop_act_charger) carries op 1
                                     // (put) or 2 (take) in verb[0], the slot in verb[1] and, for a put, the battery's
                                     // energy as a float in verb[2..5]; its state kind is 23, the four slots and the plugged
                                     // count.
                                     Charger = 46,
                                     // Wheel (coop/props/prop_act_wheel): a wash of a loose ATV wheel, op 1, what it took off
                                     // its dirt (float, above 0, at most 1); state, the dirt (float).
                                     Wheel = 61,
                                     // Soap (a client's use of a soap bar on a held dry sponge, coop/props/prop_act_soap)
                                     // carries op 1 in verb[0]; its state kind is 62, the uses left on the bar.
                                     Soap = 62,
                                     // Snowball (a guest's action 4 on a rolling snowball, coop/props/prop_act_snowball) carries op
                                     // 1 in verb[0]. SnowballSize, its scale, is state only: its state kind is 24, a float, told by
                                     // the host or reported by the guest that rolls it.
                                     Snowball = 47, SnowballSize = 48,
                                     // Snowman (coop/props/prop_act_snowman) names the snowman's world actor by `eid`: op 1 grows it
                                     // with the snowball whose element id follows (4 bytes), op 2 puts on the held item (its row, 1
                                     // byte), op 3 breaks it. SnowmanLook is state only: its state kind is 25, two bytes, the stage
                                     // and the decorations' bits.
                                     Snowman = 49, SnowmanLook = 50,
                                     // DingusMusic (a guest's switch of a dingus's music, coop/props/prop_act_dingus) carries its copy's
                                     // volume, a float of 0 to 1, in verb[0..3]; its state kind is 26: on or off, and the volume.
                                     // DingusPet carries the pitch of the sound its own copy made, 1 to 2.1; its state kind, an event, is
                                     // 27: the presser's slot and the pitch.
                                     DingusMusic = 51, DingusPet = 52,
                                     // HalloweenPumpkin (a guest's take of a Halloween pumpkin, which the host runs on its own,
                                     // coop/props/prop_act_halloween) names the pumpkin's world actor by `eid`; no argument and
                                     // no state kind.
                                     HalloweenPumpkin = 58,
                                     // EasterBunny (a guest's talk with the ominous bunny and the egg it gives it,
                                     // coop/props/prop_act_easter) names the bunny by `eid` and carries its act in verb[0], a
                                     // given egg's number in verb[4..7]; no state kind. That egg's answer carries detail 1
                                     // when the bunny took it.
                                     EasterBunny = 59,
                                     // EggPile (a guest feeds Wolfgang's egg pile, coop/props/prop_act_egg_pile) names the pile's
                                     // world actor by `eid` and carries op 1 in verb[0] and the feed's number in verb[4..7]; no
                                     // state kind. Its answer carries detail 1 when the pile ate the food.
                                     EggPile = 63 };
enum class PropActReason : uint8_t { Granted = 0, Gone = 1, WrongFamily = 2, Held = 3, Reach = 4, QueueFull = 5, Dead = 6 };
inline constexpr uint8_t kPropActReasons = 7;   // Granted..Dead: the per-reason counter width

struct PropActRequestPayload {
    uint16_t id;      // 2 -- the sender's request id
    uint8_t  family;  // 1 -- PropActFamily
    uint8_t  pad;     // 1 -- zeroed; the host refuses a request that sets it
    uint32_t eid;     // 4 -- the prop's Element id
    char     verb[kPropActVerbBytes];   // 28 -- the family's argument, NUL-padded (an Omega's list_kerfurDrip row); zero for the prop verbs
};
static_assert(sizeof(PropActRequestPayload) == 36, "PropActRequestPayload must be 36 bytes");

struct PropActReplyPayload {
    uint16_t id;       // 2 -- the request's id
    uint8_t  granted;  // 1 -- 1 with reason 0, or 0 with reason 1..6
    uint8_t  reason;   // 1 -- PropActReason
    // The two bytes a HostRun family may put in its own answer (Family::replyBytes): the tape's outcome (0 repaired, 1 the object is
    // fine, 2 no prop, 3 out of uses) and the uses it has left; 1 when the Erie or the egg pile
    // ate a feed's item or the bunny took an egg.
    // Zero for every other answer.
    uint8_t  detail;   // 1 -- the family's own word
    uint8_t  count;    // 1 -- the family's own count
};
static_assert(sizeof(PropActReplyPayload) == 6, "PropActReplyPayload must be 6 bytes");

// `committed` 1 means the verb ran and the prop is gone on the client, 0 that it aborted, and 2 (a snack only) that the
// eater ran and the client's copy lives. `flags` is a snack's report of what the replay changed on its copy: bit 0 a use
// was spent, bit 1 a bottle was opened; a snack's commit of 1 carries exactly bit 0, of 2 any of the two, and every
// other prop's commit carries none (a snack's commit outside this, or a 2 on another prop, is malformed and kept as one).
// An Omega put-on's commit of 1 says the replay left the row worn on the client's copy and its hand without that hold,
// and carries no flags; the Omega is never destroyed. An Omega take-off has no commit: the host applies it at the grant.
// A 0 also takes back an ask its client gave up, answered or not; its `flags` are then 0, or kPropActWithdrawnForNewer
// where a newer ask of the same target follows, and the host then sends no state back.
inline constexpr uint8_t kPropActWithdrawnForNewer = 1;
struct PropActCommitPayload {
    uint16_t id;         // 2 -- the granted request's id
    uint8_t  committed;  // 1 -- 0 aborted, 1 the prop is gone on the client, 2 a snack's copy lives
    uint8_t  flags;      // 1 -- a snack's changes (bit 0 spent, bit 1 opened); zeroed for any other prop
    uint32_t eid;        // 4 -- the prop's Element id
};
static_assert(sizeof(PropActCommitPayload) == 8, "PropActCommitPayload must be 8 bytes");

// A client's ask to take a record out of a world container, or to put one in (ContainerActRequest), the host's
// answer (ContainerActReply) and the client's closing word (ContainerActCommit). The request and the commit are
// chunked blobs (coop::props::container_act_wire), since a put carries a record; only the answer is a fixed payload.
// `id` is the client's own, nonzero, and pairs the three. The family names the verb, and the host judges each by its
// own conditions; a family it does not serve is answered WrongFamily. Equip asks to put on the backpack `eid`: the
// request is the head alone, a grant opens no hold and takes no commit, and the pack reaches the asker on the profile
// stream (coop/props/pack_handover).
enum class ContainerActFamily : uint8_t { Take = 1, PutRecord = 2, Equip = 3 };
enum class ContainerActReason : uint8_t { Granted = 0, Gone = 1, Reach = 2, NoSpace = 3, Locked = 4, Refused = 5,
                                          QueueFull = 6, WrongFamily = 7, Lapsed = 8, CannotCarry = 9, NotNow = 10,
                                          Dead = 11 };
// Lapsed: the sender let a reservation of the host's run out its deadline, so its next put is refused for a spell.
// CannotCarry: the backpack's contents cannot go into the sender's profile whole. NotNow: that profile cannot take a
// hand-over at this moment. Dead: the asker's player is down.
inline constexpr uint8_t kContainerActReasons = 12;  // Granted..Dead: the per-reason counter width

struct ContainerActReplyPayload {
    uint16_t id;       // 2 -- the request's id
    uint8_t  granted;  // 1 -- 1 with reason 0, or 0 with reason 1..11
    uint8_t  reason;   // 1 -- ContainerActReason
};
static_assert(sizeof(ContainerActReplyPayload) == 4, "ContainerActReplyPayload must be 4 bytes");

// The server upgrades lane (ServerUpgradeState): two payloads, told apart by the op byte. Ops 0 (install) and 1
// (take-out) name a box by its id (coop/interactables/server_farm); op 3 refuses the author's op `refused` at that box.
// Op 2 is a page of the canonical, box by box its level. A farm goes out in as many pages as it needs; a page stands
// alone, and one whose count is past what it holds, or that names an id twice, is refused whole.
inline constexpr uint8_t kServerUpgradeCanonical = 2;  // the op byte of a canonical page
inline constexpr int kServerUpgradePageBoxes = 40;
struct ServerUpgradeOpPayload {
    uint8_t  op;       // 1 -- 0 install, 1 take-out, 3 deny
    uint8_t  refused;  // 1 -- deny: the refused op
    uint8_t  _pad[2];  // 2 -- zeroed
    uint32_t id;       // 4 -- the box
};
static_assert(sizeof(ServerUpgradeOpPayload) == 8, "ServerUpgradeOpPayload must be 8 bytes");
static_assert(sizeof(ServerUpgradeOpPayload) <= 256 - 20 - 8,
              "ServerUpgradeOpPayload must fit in one reliable datagram (kMaxReliablePayload)");
struct ServerUpgradeEntry {
    uint32_t id;     // 4 -- the box
    uint8_t  level;  // 1 -- its upgrades, 0..3
};
static_assert(sizeof(ServerUpgradeEntry) == 5, "ServerUpgradeEntry must be 5 bytes");
struct ServerUpgradeCanonicalPayload {
    uint8_t  op;                                         // 1   -- kServerUpgradeCanonical
    uint8_t  count;                                      // 1   -- the entries in use, 0..kServerUpgradePageBoxes
    uint8_t  _pad[2];                                    // 2   -- zeroed
    ServerUpgradeEntry boxes[kServerUpgradePageBoxes];   // 200
};
static_assert(sizeof(ServerUpgradeCanonicalPayload) == 204, "ServerUpgradeCanonicalPayload must be 204 bytes");
static_assert(sizeof(ServerUpgradeCanonicalPayload) <= 256 - 20 - 8,
              "ServerUpgradeCanonicalPayload must fit in one reliable datagram (kMaxReliablePayload)");

// One page of the roach snapshot (RoachState): the full live set in array order, paged; pages of
// one snapshot share seq. The client assembles the pages and applies by ordinal. A roach walks
// walls and ceilings, so each entry carries its whole rotation, 65536 steps a turn on each axis.
struct RoachStatePayload {
    uint32_t seq;         // 4 -- snapshot sequence (per-host monotonic)
    uint8_t  page;        // 1 -- 0-based page index
    uint8_t  pageCount;   // 1 -- total pages in this snapshot (>=1)
    uint8_t  entryCount;  // 1 -- entries used in THIS page (<= kRoachEntriesPerPage)
    uint8_t  totalCount;  // 1 -- total live roaches in the snapshot (<= 128 = maxAmount CDO)
    struct Entry {
        float x, y, z;    // component world location
        float scale;      // uniform world scale
        uint16_t pitch, yaw, roll;  // component world rotation, 65536 a turn
        uint16_t pad;     // 0
    } entries[9];         // 216
};
inline constexpr int kRoachEntriesPerPage = 9;
inline constexpr int kRoachSnapshotCap    = 128;  // cockroachMaster.maxAmount CDO
static_assert(sizeof(RoachStatePayload) == 224, "RoachStatePayload must be 224 bytes");
static_assert(sizeof(RoachStatePayload) <= 256 - 20 - 8,
              "RoachStatePayload must fit in one reliable datagram");

// A local roach consumption (RoachConsumed): where the last snapshot had the roach.
struct RoachConsumedPayload {
    float x, y, z;        // the consumed roach's location in the last snapshot applied
    uint8_t husk;         // 1: the client's game was leaving a husk for it (a crush), which the host makes; else 0
    uint8_t _pad[3];      // zero on the wire
};
static_assert(sizeof(RoachConsumedPayload) == 16, "RoachConsumedPayload must be 16 bytes");

// The owner-entity lane (OwnerEntitySpawn/Pose/Destroy): identity is (sender slot, seq); the lane
// is a self-contained per-owner display mirror outside the element registry.
struct OwnerEntitySpawnPayload {
    uint16_t seq;         // 2 -- owner-local monotonic entity id
    uint8_t  classId;     // 1 -- index into the module's class table (0 = eyer_C)
    uint8_t  _pad;        // 1 -- zeroed
    float    x, y, z;     // 12 -- world location
    float    yaw;         // 4 -- degrees
};
static_assert(sizeof(OwnerEntitySpawnPayload) == 20, "OwnerEntitySpawnPayload must be 20 bytes");

struct OwnerEntityPosePayload {
    uint16_t seq;         // 2
    uint8_t  _pad[2];     // 2 -- zeroed
    float    x, y, z;     // 12
    float    yaw;         // 4
};
static_assert(sizeof(OwnerEntityPosePayload) == 20, "OwnerEntityPosePayload must be 20 bytes");

struct OwnerEntityDestroyPayload {
    uint16_t seq;         // 2 -- 0 = WILDCARD: destroy ALL entities of originSlot (host teardown)
    uint8_t  originSlot;  // 1 -- 0 = the transport sender; non-zero only on the host's teardown for a leaver's slot
    uint8_t  _pad;        // 1 -- zeroed
};
static_assert(sizeof(OwnerEntityDestroyPayload) == 4, "OwnerEntityDestroyPayload must be 4 bytes");

// The hook lane, owner half (HookState/HookDestroy): identity is (sender slot, seq), the
// owner-entity lane's shape, and for the same reason -- a hook that still belongs to its thrower is
// that player's own expression, not a row in the host's element registry. It leaves this lane for
// good the moment both ends are anchored, because then it is the host's save actor and the save
// key the game itself minted is its name.
//
// One kind carries create AND update. A mirror that has never heard of `seq` makes one; a mirror
// that has applies. The alternative, a spawn kind and a pose kind, buys nothing here (a hook is one
// small record either way) and costs the ordering hazard of a pose arriving before its spawn.
// The phase itself does not ride this message: the owner's own phase drives WHEN it sends, and a
// display mirror renders the same whatever phase it is in. What does ride it is the BITE -- what
// the head is tied to -- because the host builds the hook's physics constraint on its own copy of
// that actor (coop/items/hook_constraint) and a display mirror everywhere else ignores it. The
// bite is carried on every state rather than once at the edge, so a mirror rebuilt after its
// actor died is told again what it bit.
inline constexpr uint8_t kHookStateBitten = 1u << 0;  // the bite fields name a keyed actor
inline constexpr uint8_t kHookStateThrown = 1u << 1;  // the hook flew before it bit: attach_a's
                                                      // unfreeze input, which wakes a frozen prop
struct HookStatePayload {
    uint16_t seq;          // 2 -- owner-local monotonic hook id, never 0
    uint8_t  classId;      // 1 -- index into the lane's class table (0 = hook_C)
    uint8_t  flags;        // 1 -- kHookState*
    float    ax, ay, az;   // 12 -- the A end (the head) in world space; the B end rides the
                           //       owner's own puppet and is never sent
    float    aPitch, aYaw, aRoll;  // 12 -- the A end's world rotation
    float    dist;         // 4 -- the cable length the reel sets; the mirror's cable is dist/1.5
    WireKey  biteKey;      // 32 -- the bitten actor's save key; len 0 when nothing keyed was bitten
    WireKey  biteComponent;// 32 -- the bitten component's object name, the game's own save form
    uint32_t biteEid;      // 4 -- the bitten prop's element id, 0 when it is not a tracked prop
    float    blx, bly, blz;// 12 -- the head in the bitten component's frame, scale-free
                           //       (hook_C::attachLoc_A, the constraint reference the game keeps)
    float    bnx, bny, bnz;// 12 -- the surface normal at the bite, world space
    uint32_t _pad;         // 4 -- zeroed
};
static_assert(sizeof(HookStatePayload) == 128, "HookStatePayload must be 128 bytes");
static_assert(sizeof(HookStatePayload) <= 256 - 20 - 8,
              "HookStatePayload must fit in one reliable datagram");

// `seq` is never 0: there is no wildcard form, because nothing needs one. A departing peer's rows
// are dropped locally by every peer's own disconnect fan-out, and a wildcard that only hostile
// input could send is an attack surface with no caller.
//
// `originSlot` is honoured ONLY from the host (transport slot 0), which is the one party allowed
// to speak for another slot. A client naming someone else's slot is refused -- without that term
// any peer could delete any other peer's hooks.
struct HookDestroyPayload {
    uint16_t seq;         // 2 -- never 0
    uint8_t  originSlot;  // 1 -- 0 = the transport sender; non-zero honoured only from the host
    uint8_t  reserved;    // 1 -- zero
};
static_assert(sizeof(HookDestroyPayload) == 4, "HookDestroyPayload must be 4 bytes");

// HookRetrieve. The hook is named by its save key, the one name every copy of an anchored hook
// shares: the host's adopted hook, a client's anchored mirror and a joiner's copy from the save.
inline constexpr uint8_t kHookRetrieveRequest = 0;   // CLIENT->HOST: my player took this hook
inline constexpr uint8_t kHookRetrieveGone    = 1;   // HOST->ALL: this hook is gone
inline constexpr uint8_t kHookRetrieveRefused = 2;   // HOST->the requester: its request for this hook was refused
inline constexpr uint8_t kHookRetrieveNoTaker = 0xFF;
struct HookRetrievePayload {
    WireKey key;     // 32 -- the hook's save key
    uint8_t op;      // 1 -- kHookRetrieve*
    uint8_t taker;   // 1 -- op 1: the client slot whose pickup this was, else kHookRetrieveNoTaker
    uint8_t pad[2];  // 2 -- zero
};
static_assert(sizeof(HookRetrievePayload) == 36, "HookRetrievePayload must be 36 bytes");

// BuildingSnapshot. A piece is named by its save key; the host's element id binds the joiner's copy.
inline constexpr uint8_t kBuildingSnapshotPiece = 0;  // a piece the host holds
inline constexpr uint8_t kBuildingSnapshotGone  = 1;  // a piece the joiner's save held that the host has lost
inline constexpr uint8_t kBuildingSnapshotEnd   = 2;  // the replay's last op for the slot
struct BuildingSnapshotPayload {
    uint8_t       op;       // 1 -- kBuildingSnapshot*
    uint8_t       pad[3];   // 3 -- zero
    uint32_t      eid;      // 4 -- piece: the host's element id; else 0
    float         locX, locY, locZ;  // 12 -- world cm: piece: where it stands; gone: where the lost copy stood at the cut; end: 0
    WireKey       key;      // 32 -- piece: the key it carries now; gone: the key the joiner's copy holds; end: empty
    WireKey       origKey;  // 32 -- piece: the key it was found with, equal to `key` unless the host re-keyed it; else empty
    WireClassName cls;      // 64 -- piece: its class; else empty
};
static_assert(sizeof(BuildingSnapshotPayload) == 148, "BuildingSnapshotPayload must be 148 bytes");
static_assert(sizeof(BuildingSnapshotPayload) <= 256 - 20 - 8,
              "BuildingSnapshotPayload must fit in one reliable datagram");

// BuildingState: the op byte at the head of each blob (the layout of every op is in coop/building/building_state.h).
inline constexpr uint8_t kBuildingStateBirth    = 1;  // a wall, poster, rug or nail is born: identity and record
inline constexpr uint8_t kBuildingStateState    = 2;  // its record changed, or the join's copy of it
inline constexpr uint8_t kBuildingStateDestroy  = 3;  // it ended
inline constexpr uint8_t kBuildingStateMark     = 4;  // [dev] the building state drill's expected state
inline constexpr uint8_t kBuildingStateNailMark = 5;  // [dev] the same for a nail: its ends, attachment, flags and poses

// One chunk of a serialized blob, shared by every chunked kind; the assembly key is (sender slot,
// kind, blobSeq); chunks arrive in order; coop/blob_chunks owns send and reassembly. The email
// blob is { u8 version; u8 username; u16 topicChars; u16 textChars; u16 pfpChars; topic UTF-16LE;
// text; pfpLeaf }, capped at 256 / 4096 / 96 chars; signal rows are coop/signal_wire.
struct BlobChunkPayload {
    uint32_t blobSeq;    // 4 -- per-SENDER monotonically increasing (per kind)
    uint8_t  chunkIdx;   // 1
    uint8_t  chunks;     // 1 -- total (>=1)
    uint16_t chunkLen;   // 2 -- used bytes in data[]
    uint8_t  data[220];  // 220
};
static_assert(sizeof(BlobChunkPayload) == 228, "BlobChunkPayload must be 228 bytes");
static_assert(sizeof(BlobChunkPayload) <= 256 - 20 - 8,
              "BlobChunkPayload must fit in one reliable datagram");

// A content-keyed delete: FNV-1a 64 over the row's serialized append blob, the same on every peer
// whatever its local array order.
struct ContentHashPayload {
    uint64_t contentHash;
};
static_assert(sizeof(ContentHashPayload) == 8, "ContentHashPayload must be 8 bytes");

// The refiner decode pane (CompState): decodeActive is wire-only state on a mirror and is never
// written to its own latch, since a latched mirror would simulate the decode itself.
struct CompStatePayload {
    uint8_t decodeActive;  // 1
    uint8_t completed;     // 1 -- a completion ran since the last state: the mirror plays its beep, which a
                           //      completion the continue restarted within the second leaves no edge for
    uint8_t isFinalLevel;  // 1 -- with completed: it reached the cap (the done beep, else the progress beep),
                           //      the host's reading, since the mirror's own level lags the chunked data
    uint8_t _pad;          // 1
    float   progress;      // 4 -- comp_progress (0..100)
    float   downloading;   // 4 -- comp_downloading (this tick's increment; the B\s readout)
};
static_assert(sizeof(CompStatePayload) == 12, "CompStatePayload must be 12 bytes");

// The committed coordinate locks (DishAimState): the three cursors, the selected index and the
// direction toggle that gates a catch. The live cursor is DeskCursorPose.
struct DishAimStatePayload {
    float   c0X, c0Y;                // 8  -- Coordinate_0
    float   c1X, c1Y;                // 8  -- Coordinate_1
    float   c2X, c2Y;                // 8  -- Coordinate_2
    int32_t selected;                // 4  -- the selected cursor index
    uint8_t direction;               // 1  -- the Direction toggle (the catch gate)
    uint8_t _pad[3];                 // 3
};
static_assert(sizeof(DishAimStatePayload) == 32, "DishAimStatePayload must be 32 bytes");

// DeskPingVerdict's ops (coop/interactables/desk_ping_sync).
namespace desk_ping {
inline constexpr uint8_t kOpIntent = 0;   // client to host: roll the verdict of this ping
inline constexpr uint8_t kOpRefused = 1;  // host to the pinger: the verdict is not rolled, for `reason`
inline constexpr uint8_t kOpFound = 2;    // host to the pinger: the verdict caught a signal; the find is its own
inline constexpr uint8_t kOpInsta = 3;    // client to host: roll the verdict of this cheat-menu insta-catch
inline constexpr uint8_t kOpProgress = 4; // ping owner -> host -> clients: visual scan progress snapshot
inline constexpr uint8_t kProgressEnded = 0;   // op 4, reason: the scan ended (the pinger's, or the host's word it left)
inline constexpr uint8_t kProgressActive = 1;  // op 4, reason: a snapshot of a scan that runs
inline constexpr uint8_t kRefusedBusy = 0;  // the host's desk was pinging, or held another verdict
inline constexpr uint8_t kRefusedLost = 1;  // any other: no claim, no ping running, an aim not finite or not pingable,
                                            // cheats the host's game does not allow, or a desk that did not roll it
}  // namespace desk_ping

// A ping's verdict and its answers (DeskPingVerdict). Each answer echoes the intent's seq.
struct DeskPingVerdictPayload {
    uint8_t  op;         // desk_ping::kOp*
    uint8_t  reason;     // op 1: desk_ping::kRefused*; op 4: desk_ping::kProgress*
    uint8_t  pinger;     // op 4: the slot whose ping the progress shows (0 = the host); the host stamps a client's
    uint8_t  _pad;       // zeroed
    uint32_t seq;        // ops 0 and 3: the pinger's verdict count; echoed by ops 1-2; op 4: the ping's count
    float    viewX;      // ops 0 and 3: the coords panel's viewCoordinate, the dishes' target
    float    viewY;
    DishAimStatePayload aim;  // ops 0 and 3: the committed triangle the verdict's circle comes from
    int32_t progressStage;    // op 4: visual-only scan state; receivers never set coord_isPing
    float progressOuter;
    float progressInner;
    float progressPing;
};
static_assert(sizeof(DeskPingVerdictPayload) == 64, "DeskPingVerdictPayload must be 64 bytes");
static_assert(sizeof(DeskPingVerdictPayload) <= 228, "DeskPingVerdictPayload must fit the inline reliable buffer");

// A server-scope setting's session value (ServerSetting): a flags byte, then the row's key and its
// value as text, `keyLen + valueLen` bytes of `text`, no terminator, sent as
// `4 + keyLen + valueLen` bytes. Bit 0 of `flags` (kServerSettingAnnounced): the row is a notify row
// whose value changed, so each peer prints one line; `by` is then whose change it was, a guest's slot or 0 for the
// host's own, and on a message without the bit it is not read. The bit
// means changed since the last take; a change undone inside one take still announces. Source raises
// a separate server_cvar event (clientmode_shared.cpp:1235); here the bit rides the value, so the
// line cannot overtake it. The two limits mirror config_registry::kServerSettingKeyMax (equal) and
// kServerSettingTextMax (the registry's is at most this one), which this catalog cannot include; the
// sender's file asserts it.
inline constexpr uint8_t kServerSettingKeyMax  = 24;
inline constexpr uint8_t kServerSettingTextMax = 200;
inline constexpr uint8_t kServerSettingAnnounced = 0x01;
struct ServerSettingPayload {
    uint8_t keyLen;
    uint8_t valueLen;
    uint8_t flags;
    uint8_t by;
    char    text[kServerSettingKeyMax + kServerSettingTextMax];
};
static_assert(sizeof(ServerSettingPayload) == 228, "ServerSettingPayload must be 228 bytes, the inline reliable buffer whole");

// GrimeChange's ops (GrimeState). 0 is no op.
namespace grime_op {
inline constexpr uint8_t kFall = 1;    // host to clients: the decal's process fell to `value`
inline constexpr uint8_t kEnd = 2;     // host to clients: the decal ended; `value` is 0
inline constexpr uint8_t kAnswer = 3;  // host to the asker alone: what the host holds for the decal, written as is
inline constexpr uint8_t kAsk = 4;     // client to host: the asker's copy fell to `value`
}  // namespace grime_op
// One change of one grime decal, named by its element id. `gen` is the eid's generation at the host (a byte that rises at
// every mint of the eid), so a change cannot reach a decal of an earlier life of its id.
struct GrimeChange {
    uint16_t eid;    // 2 -- the decal's element id, in the host range
    uint8_t  op;     // 1 -- grime_op::*
    uint8_t  gen;    // 1 -- the eid's generation
    float    value;  // 4 -- the process, 0 to kGrimeDirtMax
};
static_assert(sizeof(GrimeChange) == 8, "GrimeChange must be 8 bytes");

// A grime decal's bind (DecalBind): its element id and generation, its class (FNV-1a 32 of the class name), where it stands
// (the actor's location), its turn (the actor's rotation as a unit quaternion with w not negative, each part times 32767),
// the process it holds, and `twins`, the host's elements at this class and place (1 for nearly every decal, 255 at most).
struct DecalBindPayload {
    uint16_t eid;      // 2  -- the host-range element id
    uint8_t  gen;      // 1  -- the eid's generation
    uint8_t  twins;    // 1  -- host elements at this class and place, 1 to 255
    uint32_t clsHash;  // 4  -- FNV-1a 32 of the class name
    float    value;    // 4  -- the process now
    float    loc[3];   // 12 -- the actor's location
    int16_t  q[4];     // 8  -- the actor's orientation, x y z w
};
static_assert(sizeof(DecalBindPayload) == 32, "DecalBindPayload must be 32 bytes");

// A joiner's drain is done (DecalDrainDone): `rows` DecalBinds were sent in it, and `unminted` grime decals of the host's had
// no element at this send.
struct DecalDrainDonePayload {
    uint16_t rows;
    uint16_t unminted;
};
static_assert(sizeof(DecalDrainDonePayload) == 4, "DecalDrainDonePayload must be 4 bytes");

// BuryState's ops (the payload's first byte). 0 is no op.
namespace bury_op {
inline constexpr uint8_t kMoundRow = 1;        // a mound the host holds: its id, class, place, name, and the buried prop's eid
inline constexpr uint8_t kMoundGone = 2;       // the mound ended on the host
inline constexpr uint8_t kMoundPulled = 3;     // the host's mound gave up the prop buried in it (before its MoundGone)
inline constexpr uint8_t kMoundDrainDone = 4;  // the last row of a joiner's drain
inline constexpr uint8_t kHoleBorn = 5;        // a hole the host's world holds: its id, class, matType, place, rotation, scale, age
inline constexpr uint8_t kHoleGone = 6;        // the hole ended on the host
inline constexpr uint8_t kHoleDrainDone = 7;   // the last hole of a joiner's drain, which follows its mounds' drain-done
}  // namespace bury_op
// The mound classes a row names, by index: dirthole_item_C, dirthole_item_3am_C, dirthole_item_goreSlither_C.
inline constexpr uint8_t kBuryClassCount = 3;
// BuryMoundRowPayload's flags.
inline constexpr uint8_t kBuryFlagGrab = 0x01;      // a player-buried prop: `propEid` names it
inline constexpr uint8_t kBuryFlagShowItem = 0x02;  // the buried prop stays shown
// 0x04 was the hash-name flag of an earlier build and is never reused.
inline constexpr uint8_t kBuryFlagsMask = kBuryFlagGrab | kBuryFlagShowItem;
// The most bytes of a mound's `name` (the FName of the item the spawner picked, UTF-8) a row carries. The longest name met on the
// rig's save is 21 bytes over 263 mounds; a name past it crosses cut at a UTF-8 boundary, counted and said by the host. MTA sends an
// element's name whole, in a bitstream with no fixed row (a name at most MAX_ELEMENT_NAME_LENGTH, reference/mtasa-blue/Shared/sdk/
// Common.h:30); a fixed row carries a fixed bound.
inline constexpr uint8_t kBuryNameMax = 64;
// One mound (BuryState op 1). `id` is the host's lane-local id, never reused in a session. `place` and `yaw` are the actor's
// location and yaw; `time` and `s` the mound's life and age as the host holds them. `propEid` is the prop eid of a grab
// mound's buried prop (0 otherwise). `name`: nameLen bytes of well-formed UTF-8 (0 for a name that did not read), zero past them.
struct BuryMoundRowPayload {
    uint8_t  op;                  // 1  -- bury_op::kMoundRow
    uint8_t  cls;                 // 1  -- the class index, below kBuryClassCount
    uint8_t  flags;               // 1  -- kBuryFlag*
    uint16_t pad;                 // 2  -- zero
    uint32_t id;                  // 4  -- the lane-local id, non-zero
    float    place[3];            // 12 -- the actor's location
    float    yaw;                 // 4  -- the actor's yaw
    float    time;                // 4  -- the mound's life
    float    s;                   // 4  -- the mound's age
    uint32_t propEid;             // 4  -- a grab mound's buried prop, non-zero then
    uint8_t  nameLen;             // 1  -- the bytes of `name` in use, at most kBuryNameMax
    char     name[kBuryNameMax];  // 64 -- the item's name, UTF-8
};
static_assert(sizeof(BuryMoundRowPayload) == 102, "BuryMoundRowPayload must be 102 bytes");
// A mound's end or pull-out, or a hole's end (BuryState op 2, op 3, op 6): the op and the id.
struct BuryIdPayload {
    uint8_t  op;  // 1 -- bury_op::kMoundGone, kMoundPulled or kHoleGone
    uint32_t id;  // 4 -- the lane-local id
};
static_assert(sizeof(BuryIdPayload) == 5, "BuryIdPayload must be 5 bytes");
// The last row of a joiner's drain of mounds (BuryState op 4) or of holes (op 7): `rows` rows were sent in it.
struct BuryDrainDonePayload {
    uint8_t  op;    // 1 -- bury_op::kMoundDrainDone or kHoleDrainDone
    uint32_t rows;  // 4 -- the rows sent
};
static_assert(sizeof(BuryDrainDonePayload) == 5, "BuryDrainDonePayload must be 5 bytes");
// The hole classes a HoleBorn and a dig name, by index: dirthole_C (the shovel's, a zombie's, a funguy's, a goreSlither's) and
// dirthole_rake_C.
inline constexpr uint8_t kBuryHoleClassCount = 2;
// A hole's matType (dirthole's construction picks its material by it): 0 dirt or grass, 1 gravel, 2 sand.
inline constexpr uint8_t kBuryMatTypeCount = 3;
// The scale a hole carries is the actor's three scale components, each above 0 and at most this: the shovel and the rake make
// (1, 1, 1), a funguy's is uniform 0.5 to 1.5, a zombie's is (2, 2, 1).
inline constexpr float kBuryHoleScaleMax = 10.f;
// One hole (BuryState op 5). `id` is the host's lane-local id, never reused in a session, in a space of its own (the ops tell it from a
// mound's id). `rot` is the actor's pitch, yaw and roll in degrees; `age` the seconds the hole has stood (its life is 300).
struct BuryHoleBornPayload {
    uint8_t  op;        // 1  -- bury_op::kHoleBorn
    uint32_t id;        // 4  -- the lane-local id, non-zero
    uint8_t  cls;       // 1  -- the class index, below kBuryHoleClassCount
    uint8_t  matType;   // 1  -- below kBuryMatTypeCount
    uint16_t pad;       // 2  -- zero
    float    place[3];  // 12 -- the actor's location
    float    rot[3];    // 12 -- pitch, yaw, roll
    float    scale[3];  // 12 -- each above 0 and at most kBuryHoleScaleMax
    float    age;       // 4  -- 0 to a million seconds
};
static_assert(sizeof(BuryHoleBornPayload) == 49, "BuryHoleBornPayload must be 49 bytes");

// BuryAsk's ops (the payload's first byte). 0 is no op.
namespace bury_ask_op {
inline constexpr uint8_t kDig = 1;   // a client's own game made a hole for its shovel or rake: the host judges it and makes the hole
inline constexpr uint8_t kUse = 2;   // a client's player used its held item on a hole: the host runs the hole's own verb with a copy of it
inline constexpr uint8_t kThrow = 5;  // a client's shovel threw the dirt it holds: the host judges it and spawns the dirtball
}  // namespace bury_ask_op
// A client's dig (BuryAsk op 1). `requestId` is the client's, non-zero, and the answer to this ask names it. The class, the matType
// and the place are what the client's own game made, read from its hole: the host judges them against its own trace of the ground. The
// host makes the hole at its own trace's hit with the game's dig scale of 1 and the rotation the game's dig derives from the ground,
// so the ask carries neither.
struct BuryDigAskPayload {
    uint8_t  op;         // 1  -- bury_ask_op::kDig
    uint32_t requestId;  // 4  -- non-zero
    uint8_t  cls;        // 1  -- below kBuryHoleClassCount
    uint8_t  matType;    // 1  -- below kBuryMatTypeCount
    uint16_t pad;        // 2  -- zero
    float    place[3];   // 12 -- the hole's location
};
static_assert(sizeof(BuryDigAskPayload) == 21, "BuryDigAskPayload must be 21 bytes");
// A client's use of a hole (BuryAsk op 2). `holeId` is the host's lane-local hole id the client's copy was made for. The held item's record
// follows as BuryCarry chunks whose blobSeq is `requestId`.
struct BuryUseAskPayload {
    uint8_t  op;         // 1 -- bury_ask_op::kUse
    uint32_t requestId;  // 4 -- non-zero
    uint32_t holeId;     // 4 -- non-zero
};
static_assert(sizeof(BuryUseAskPayload) == 9, "BuryUseAskPayload must be 9 bytes");
// A client's shovel throw (BuryAsk op 5): the transform the game's throwShovelItem spawns the dirtball at (the shovel's dirt component in
// the world: its place and rotation, in degrees; the scale is 1) and the velocity it sets on the ball (mainPlayer.cpp:2362-2380,
// :17024-17048). The host spawns the ball itself, so no ball eid rides the ask.
struct BuryThrowAskPayload {
    uint8_t  op;         // 1  -- bury_ask_op::kThrow
    uint32_t requestId;  // 4  -- non-zero
    float    place[3];   // 12 -- finite, within kMaxCoord
    float    rot[3];     // 12 -- pitch, yaw, roll: finite, each within a full turn either way
    float    vel[3];     // 12 -- finite, at most throw_bounds::kMaxShovelThrowCmS in magnitude
};
static_assert(sizeof(BuryThrowAskPayload) == 41, "BuryThrowAskPayload must be 41 bytes");

// BuryAnswer's ops (the payload's first byte). 0 is no op.
namespace bury_answer_op {
inline constexpr uint8_t kRefused = 1;   // the host did not do what the ask named
inline constexpr uint8_t kConsumed = 2;  // the hole's verb took the held item the ask carried: the client destroys the item it pledged
}  // namespace bury_answer_op
// Why the host refused (BuryRefusedPayload.reason); the client says a fixed text for each. 0 is no reason.
namespace bury_reason {
inline constexpr uint8_t kFar = 1;     // the place is past the sender's reach
inline constexpr uint8_t kFast = 2;    // the sender's last dig is too near in time
inline constexpr uint8_t kCap = 3;     // the sender's living holes are at their count
inline constexpr uint8_t kHand = 4;    // the sender's hand has not held the tool, or the item a use carries (class and name)
inline constexpr uint8_t kGround = 5;  // the ground at the place is not one the dig takes
inline constexpr uint8_t kDead = 6;    // the hole the ask names is gone
inline constexpr uint8_t kFilter = 7;  // the hole's own verb ran and refused the item (filterItems): the game's own hint is its text
inline constexpr uint8_t kErie = 8;    // an erie plush has no lane here
inline constexpr uint8_t kBusy = 9;    // an earlier use of the sender is still waiting to be run
inline constexpr uint8_t kCannot = 10; // the host cannot run a use, now or later in this process: its feedback seams are refused
inline constexpr uint8_t kNoDirt = 11; // the host knows of no dirt on the sender's shovel: no dig of it granted since a throw
inline constexpr uint8_t kCount = 12;  // one past the last reason
}  // namespace bury_reason
// One refusal (BuryAnswer op 1): the request it answers, and why.
struct BuryRefusedPayload {
    uint8_t  op;         // 1 -- bury_answer_op::kRefused
    uint32_t requestId;  // 4 -- the ask's, non-zero
    uint8_t  reason;     // 1 -- a bury_reason below kCount, not 0
};
static_assert(sizeof(BuryRefusedPayload) == 6, "BuryRefusedPayload must be 6 bytes");
// One consumed item (BuryAnswer op 2): the request whose carried item the hole's verb took.
struct BuryConsumedPayload {
    uint8_t  op;         // 1 -- bury_answer_op::kConsumed
    uint32_t requestId;  // 4 -- the ask's, non-zero
};
static_assert(sizeof(BuryConsumedPayload) == 5, "BuryConsumedPayload must be 5 bytes");

// The payload of the keyed monotone-decreasing window dirt scalar (WindowCleanState): the window's Key, the value, and
// adopt: 0 applies the minimum of local and wire, 1 (a host snapshot, trusted from slot 0 only) writes the value as is.
struct KeyedScalarPayload {
    WireKey  key;        // 32 -- the window's Key (an FName string)
    float    value;      // 4  -- the dirt scalar (>= 0; 0 = fully clean)
    uint8_t  adopt;      // 1  -- 1 = connect-snapshot, adopt the host's value as is;
                         // 0 = live wipe, apply the minimum
    uint8_t  _pad[3];    // 3  -- 8-byte alignment / reserved
};
static_assert(sizeof(KeyedScalarPayload) == 40, "KeyedScalarPayload must be 40 bytes");
// The most dirt a grime decal holds: the largest `process` any grime class declares (the oil and the blood-test decals
// start at 300; the base decal at 100). A grime value above it is no state the game can have, and a receiver refuses it.
inline constexpr float kGrimeDirtMax = 300.f;
static_assert(sizeof(KeyedScalarPayload) <= 256 - 20 - 8,
              "KeyedScalarPayload must fit in one reliable datagram");

// The Erie's drag in the receiver's puppet's hand (ErieCarry).
struct ErieCarryPayload {
    uint32_t eid;     // the drag's element id
    uint8_t  on;      // 1 the receiver carries it, 0 that hold ended
    uint8_t  pad[3];  // zero
};
static_assert(sizeof(ErieCarryPayload) == 8, "ErieCarryPayload must be 8 bytes");

// The prop the host made for the receiver's hand (HandGive).
struct HandGivePayload {
    uint32_t eid;     // its element id
    uint8_t  into;    // coop::hand_give::Into: the grip, or on from it into the hand slot
    uint8_t  pad[3];  // zero
};
static_assert(sizeof(HandGivePayload) == 8, "HandGivePayload must be 8 bytes");

// A broom stroke (BroomStroke): the three things a stroke reads of its holder, as the client's
// stroke read them, in world units. The segment is what the trace runs along; the push adds the
// holder's heading times the broom's force to the holder's velocity, and a puppet's heading is its
// display body (which holds while the camera turns) and its velocity is rebuilt from a speed along
// that heading, so the host must not read either off the puppet.
struct BroomStrokePayload {
    float startX, startY, startZ;   // 12 -- the camera the client's `arm` read
    float endX, endY, endZ;         // 12 -- the reach end along its forward
    float fwdX, fwdY, fwdZ;         // 12 -- the holder's actor forward, a unit vector
    float velX, velY, velZ;         // 12 -- the holder's velocity, cm/s
};
// One sponge dab on the bay window's 1645x512 dirt render target (WindowStroke), a client's intent. The window is a
// singleton, so no identity travels. x/y is the dab's top-left pixel as the stroke computed it from
// its own hit, size the dab's edge, and opac/col the brush material scalars the sponge set for that
// dab (col 0 paints clean). clientSeq numbers the client's dabs: the host's WindowDraw echo carries it back.
struct WindowStrokePayload {
    float    x;          // 4 -- dab top-left, render-target pixels
    float    y;          // 4
    float    size;       // 4 -- dab edge, pixels
    float    opac;       // 4 -- brush "opac"
    float    col;        // 4 -- brush "col"
    uint16_t clientSeq;  // 2 -- the sender's own count of its dabs, wrapping
    uint8_t  _pad[2];    // 2 -- reserved, zero
};
static_assert(sizeof(WindowStrokePayload) == 24, "WindowStrokePayload must be 24 bytes");
static_assert(sizeof(WindowStrokePayload) <= 256 - 20 - 8,
              "WindowStrokePayload must fit in one reliable datagram");

// One draw on the bay window's dirt render target, in the host's order (WindowDraw). `key` is the window's portable identity hash
// (the key of the picture kind), `seq` the host's count of the window's draws. originSlot and clientSeq name the client dab the
// draw replays (0 and 0 for a draw of the host's own), so that client skips its echo. brush 0 is the window's constant dirt
// splotch (x, y, w, h and rot place it; opac is informational), brush 1 a sponge's: opac and col are the scalars the brush
// carried for that draw. A receiver draws the same draw through the window's canvas session.
struct WindowDrawPayload {
    uint32_t seq;         //  4
    uint64_t key;         //  8
    uint8_t  originSlot;  //  1
    uint16_t clientSeq;   //  2
    uint8_t  brush;       //  1 -- 0 splotch, 1 sponge
    float    x, y;        //  8 -- the draw's top-left, render-target pixels
    float    w, h;        //  8 -- its size
    float    rot;         //  4 -- degrees
    float    opac;        //  4
    float    col;         //  4
};
static_assert(sizeof(WindowDrawPayload) == 44, "WindowDrawPayload must be 44 bytes");
static_assert(sizeof(WindowDrawPayload) <= 256 - 20 - 8, "WindowDrawPayload must fit in one reliable datagram");

// The host's world speed (WorldSpeed): its global time dilation. The engine clamps one to at most 20.
struct WorldSpeedPayload {
    float speed;  // 4 -- the dilation, 1 the world's own
};
static_assert(sizeof(WorldSpeedPayload) == 4, "WorldSpeedPayload must be 4 bytes");
inline constexpr float kWorldSpeedMax = 20.f;

// A client's ask for the window's picture (WindowWant): the window's key, the same hash WindowDraw carries.
struct WindowWantPayload {
    uint64_t key;  // 8
};
static_assert(sizeof(WindowWantPayload) == 8, "WindowWantPayload must be 8 bytes");

// A client's ask to mark a spot (PingAsk): the point its view ray hit, cm.
struct PingAskPayload {
    float at[3];  // 12
};
static_assert(sizeof(PingAskPayload) == 12, "PingAskPayload must be 12 bytes");

// A player's mark (Ping): whose it is and where.
struct PingPayload {
    uint8_t slot;     //  1 -- the pinging player's slot
    uint8_t pad[3];   //  3
    float   at[3];    // 12 -- cm
};
static_assert(sizeof(PingPayload) == 16, "PingPayload must be 16 bytes");

// A player's seat on a prop (ChairSeatAsk, ChairSeatState).
inline constexpr uint8_t kChairSit = 0, kChairStand = 1, kChairRefused = 2;   // `op`; the last is the host's alone
struct ChairSeatPayload {
    uint32_t eid;     // 4 -- the prop's element id; 0 in the host's stand
    uint8_t  box;     // 1 -- which of its sit boxes (ue_wrap/devices/sit_box)
    uint8_t  slot;    // 1 -- the sitter; an ask is always the sender's own, and this is not read
    uint8_t  op;      // 1 -- kChair*
    uint8_t  reason;  // 1 -- a refusal's PropActReason, else 0
};
static_assert(sizeof(ChairSeatPayload) == 8, "ChairSeatPayload must be 8 bytes");

// The host's first dreamer (DreamerState) or a client's claim of its dream (DreamerClaim).
struct DreamerPayload {
    uint8_t waiting;      // 1 -- 1 while a dreamer waits, and in a claim; 0 none (dream empty, day 0)
    uint8_t reserved[3];  // 3 -- 0
    int32_t day;          // 4 -- the dreamer's `day`: a nightmare on this day number or later dreams it
    WireKey dream;        // 32 -- the dream's class name (dream_dreambase_C), ASCII
};
static_assert(sizeof(DreamerPayload) == 40, "DreamerPayload must be 40 bytes");
// A client's ask for the scare of the toilet it used (ToiletScareAsk).
struct ToiletScareAskPayload {
    WireKey key;  // 32 -- the toilet's save key
};
static_assert(sizeof(ToiletScareAskPayload) == 32, "ToiletScareAskPayload must be 32 bytes");

// A Furfur's showing or vanishing (FurfurState): its world-actor id, its place and facing, and the player it haunts.
struct FurfurStatePayload {
    uint32_t eid;        // 4  -- its WorldActor element id
    float x, y, z;       // 12 -- its world location
    float yaw;           // 4  -- its facing
    uint8_t shown;       // 1  -- 1: it shows; 0: it vanishes
    uint8_t slot;        // 1  -- the haunted player's slot, below kMaxPeers
    uint8_t seen;        // 1  -- a vanishing's: 1 when that player saw it; 0 with shown 1
    uint8_t pad;         // 1  -- 0
};
static_assert(sizeof(FurfurStatePayload) == 24, "FurfurStatePayload must be 24 bytes");

// A client's use of an ATM (AtmAsk). The ATM by where the asker's copy stands (an ATM is a placed actor with no element
// id); a deposit's own number for the bill held, or a withdrawal's count of each bill type in the screen's list order,
// with the list's length and a hash of its names so a list of another order is refused. The bill's name, the price and
// the balance are the host's own. Spent is the asker's word on an agreed deposit: its nonce and billCount, the rest zero.
inline constexpr uint8_t kAtmMaxBills = 24;
inline constexpr uint8_t kAtmMaxCount = 250;        // the screen's own cap on one bill type
enum class AtmOp : uint8_t { Deposit = 1, Withdraw = 2, Spent = 3 };
struct AtmAskPayload {
    float    atX, atY, atZ;              // 12 -- the ATM's location on the asker's copy
    uint8_t  op;                         // 1  -- AtmOp
    uint8_t  billCount;                  // 1  -- Withdraw: the list's length, 1..kAtmMaxBills; Deposit: 0; Spent: 1 or 0
    uint16_t pad;                        // 2  -- zeroed
    uint32_t nonce;                      // 4  -- Deposit: the asker's own number for the bill; Spent: that number; Withdraw: 0
    uint32_t namesHash;                  // 4  -- Withdraw: FNV-1a of the list's lowercase names in order; Deposit: 0
    uint8_t  counts[kAtmMaxBills];       // 24 -- Withdraw: each type's count, 0..kAtmMaxCount, zero past billCount
};
static_assert(sizeof(AtmAskPayload) == 48, "AtmAskPayload must be 48 bytes");
// The host's answer to a deposit (AtmAnswer).
struct AtmAnswerPayload {
    uint32_t nonce;      // 4 -- the deposit's own number
    uint8_t  granted;    // 1 -- 1: agreed, destroy the bill and say so; 0: refused
    uint8_t  pad[3];     // 3 -- zeroed
};
static_assert(sizeof(AtmAnswerPayload) == 8, "AtmAnswerPayload must be 8 bytes");

static_assert(sizeof(BroomStrokePayload) == 48, "BroomStrokePayload must be 48 bytes");
static_assert(sizeof(BroomStrokePayload) <= 256 - 20 - 8,
              "BroomStrokePayload must fit in one reliable datagram");

// What a keypad did (KeypadState): one verb the host's copy ran, replayed on the receiver's copy,
// or the state a chain settled on, written there. The state fields are the sender's: before the verb
// on a verb record, whose replay lands the same state through the keypad's own chain, and the
// settled state on a State record, which is written whole, the password with it (a set-new-code
// chain changes it on the keypad and its pair).
enum class KeypadEvent : uint8_t {
    State      = 0,  // the settled state: written, then setActive, handing the power on when arg is 1
    Digit      = 1,  // inputNumber(arg), arg 0..9
    Open       = 2,  // open(arg != 0): the verdict, or in set-new-code mode the new password
    Guesser    = 3,  // open2()
    Reset      = 4,  // reset(): set-new-code mode
    FalseEntry = 5,  // falseEnterEvent()
};
inline constexpr uint8_t kKeypadEventMax = static_cast<uint8_t>(KeypadEvent::FalseEntry);
struct KeypadSyncPayload {
    WireKey  key;        // 32 -- the keypad's Key FName (string)
    uint8_t  bufLen;     // 1  -- digits in `buf` (0..16; codes are short)
    uint8_t  buf[16];    // 16 -- the typed digits, one per byte (each 0..9)
    uint8_t  active;     // 1  -- the keypad's active: its verdict and the gated door's power
    uint8_t  event;      // 1  -- KeypadEvent
    uint8_t  arg;        // 1  -- Digit: the digit; Open: the verdict; State: 1 when its chain handed the verdict on
    uint8_t  isReset;    // 1  -- set-new-code mode
    uint8_t  pwLen;      // 1  -- bytes in `pw` (0..16)
    uint8_t  pw[16];     // 16 -- the password's UTF-8 bytes: a map's code can be letters
    uint8_t  _pad[2];    // 2  -- zero
};
static_assert(sizeof(KeypadSyncPayload) == 72, "KeypadSyncPayload must be 72 bytes");
static_assert(sizeof(KeypadSyncPayload) <= 256 - 20 - 8,
              "KeypadSyncPayload must fit in one reliable datagram");

// The power panel (PowerControlState), its breakers a mask in field order: bit0 coord, 1 downl, 2 play, 3 calc,
// 4 light. Op 0, a client's press: `bits` the breakers it flipped, `flags` bit0 set when the laptop's breaker
// page pressed them (bit1 marks a click-time reach-intent sent before the page's 1.5-25 s Delay), `terminal` for
// a page press the portable PC it was made through, by element id (none: the
// laptop itself), `seq` the press's number, counted per session. Op 1, the host's canonical: `bits` the
// breakers, `flags` bit0 the panel's `disabled`, `leverBits` the breakers a lever just flipped and `leverSlot`
// whose lever (every other peer plays its click), `ack` per slot the last press seq the host has taken.
inline constexpr uint8_t kPowerPanelOpPress = 0;
inline constexpr uint8_t kPowerPanelOpCanonical = 1;
struct PowerPanelPayload {
    uint8_t  op;         // 1
    uint8_t  bits;       // 1
    uint8_t  flags;      // 1
    uint8_t  leverBits;  // 1
    uint8_t  leverSlot;  // 1  -- whose lever made leverBits (0xFF when none)
    uint8_t  _pad;       // 1
    uint16_t seq;        // 2
    uint16_t ack[coop::players::kMaxPeers];  // 32 -- by slot
    uint32_t terminal;   // 4  -- op 0, a page press: the portable PC's element id, 0xFFFFFFFF for the laptop
};
static_assert(sizeof(PowerPanelPayload) == 44, "PowerPanelPayload must be 44 bytes");
static_assert(sizeof(PowerPanelPayload) <= 256 - 20 - 8, "PowerPanelPayload must fit one reliable datagram");
// A page press through a portable PC that has no element id yet: the host cannot say where it stands.
inline constexpr uint32_t kPowerPanelTerminalUnnamed = 0xFFFFFFFEu;

// The base's generators (PowerGridState) in gamemode.generators order; a slot past `count` is unused. Op 0, the
// host's rows, with `ack` per slot the last predicted op it took; each row carries its generator's repair puzzle
// (coop/world/power_puzzle). A client's ops name generator `index`, each predicted and counted by `seq` per
// session but the hit: 1 its Activate press (the host judges it on its own panel and branches as the button does:
// a broken generator's repair, a whole one's service), 2 an upgrade its insert spent, 4 its player's input to the
// generator's panel (`field` and its absolute `value`, PowerGridPuzzle's order); 3 its player's hit (`damage`),
// which only the host runs.
inline constexpr int kPowerGridGenerators = 4;
inline constexpr uint8_t kPowerGridOpRows = 0;
inline constexpr uint8_t kPowerGridOpActivate = 1;
inline constexpr uint8_t kPowerGridOpUpgrade = 2;
inline constexpr uint8_t kPowerGridOpHit = 3;
inline constexpr uint8_t kPowerGridOpPuzzle = 4;
// Op 4's fields: the three sines (offset, frequency, amplitude), the switches as one byte, then the nine rotators.
inline constexpr uint8_t kPowerPuzzleFieldSwitches = 3;
inline constexpr uint8_t kPowerPuzzleFieldRotator0 = 4;
inline constexpr uint8_t kPowerPuzzleFields = 13;
struct PowerGridPuzzle {
    uint8_t valid;          // 1  -- 0 when the host's panel was not yet readable
    uint8_t targetSine[3];  // 3  -- offset, frequency, amplitude, each 0..15
    uint8_t switchesTarget; // 1
    uint8_t colors[18];     // 18 -- the grid, 9 cells of 4 edges (top, right, bottom, left), 4 bits an edge,
                            //       edge k of the 36 in byte k/2, the low nibble first
    uint8_t sine[3];        // 3
    uint8_t switches;       // 1  -- bit i: switch i on
    uint8_t rotators[3];    // 3  -- rotator i's turn (0..3) in bits 2i..2i+1 of the three bytes, little-endian
};
struct PowerGridRow {
    uint8_t broken;          // 1
    uint8_t cyc;             // 1
    uint8_t upgradeLevel;    // 1  -- 0..6
    uint8_t present;         // 1  -- 0 when the host's slot holds no live generator
    int32_t cycle;           // 4  -- the wear, 100 new, 0 broken
    PowerGridPuzzle puzzle;  // 30
};
struct PowerGridPayload {
    uint8_t      op;       // 1
    uint8_t      count;    // 1  -- rows: gamemode.generators.Num at send, capped
    uint8_t      index;    // 1  -- ops 1..4: the generator's place
    uint8_t      field;    // 1  -- op 4
    uint16_t     seq;      // 2  -- ops 1, 2, 4
    uint16_t     ack[coop::players::kMaxPeers];  // 32 -- op 0, by slot
    float        damage;   // 4  -- op 3
    uint8_t      value;    // 1  -- op 4
    uint8_t      _pad;     // 1
    PowerGridRow rows[kPowerGridGenerators];  // 152
};
static_assert(sizeof(PowerGridPuzzle) == 30, "PowerGridPuzzle must be 30 bytes");
static_assert(sizeof(PowerGridRow) == 38, "PowerGridRow must be 38 bytes");
static_assert(sizeof(PowerGridPayload) == 196, "PowerGridPayload must be 196 bytes");
static_assert(sizeof(PowerGridPayload) <= 256 - 20 - 8, "PowerGridPayload must fit one reliable datagram");

// The fuse towers (FuseTowerState) by (kind, id); a row past `count` is unused. Op 0, the host's rows, with `ack`
// per slot the last op it took and `refused` the last claim it refused; the host writes the radio tower's row
// first, so the cap never drops it. A client's ops name the tower by `kind` and `tower` and are counted by `seq`
// per session: 1 a press of puzzle button `index`, 2 the confirm lever (the coordinate tower's one lever), 3 the
// coordinate tower's panel retract, 6 the radio tower's reset lever, which the host runs through the tower's own
// use; 4 a pull of fuse `index` and 5 an insert into fuse slot `index`, which its own game made, the host takes
// or refuses, and its rows answer (on the two easiest difficulties the game spends no fuse, so a client's insert
// is cancelled there, sent with no claim, and the host runs it).
inline constexpr int kFuseTowers = 4;
inline constexpr uint8_t kFuseTowerKindCoordinate = 0;
inline constexpr uint8_t kFuseTowerKindRadio = 1;
inline constexpr uint8_t kFuseTowerKinds = 2;
inline constexpr uint8_t kFuseTowerMaxFuses = 8;
inline constexpr uint8_t kFuseTowerMaxLights = 25;  // the radio tower's puzzle is up to 5x5
inline constexpr uint8_t kFuseTowerOpRows = 0;
inline constexpr uint8_t kFuseTowerOpButton = 1;
inline constexpr uint8_t kFuseTowerOpLever = 2;
inline constexpr uint8_t kFuseTowerOpRetract = 3;
inline constexpr uint8_t kFuseTowerOpPull = 4;
inline constexpr uint8_t kFuseTowerOpInsert = 5;
inline constexpr uint8_t kFuseTowerOpReset = 6;
// A row's flags. The panel's two are the coordinate towers'; a radio row carries neither.
inline constexpr uint8_t kFuseTowerBroken = 0x01;
inline constexpr uint8_t kFuseTowerOpened = 0x02;       // the panel stands open
inline constexpr uint8_t kFuseTowerAnim = 0x04;         // the panel moves; its end flips kFuseTowerOpened
inline constexpr uint8_t kFuseTowerLeverMoving = 0x08;  // the confirm lever's timeline runs
inline constexpr uint8_t kFuseTowerLeverUp = 0x10;      // the lever stands up or heads up (the radio's: plays forward)
inline constexpr uint8_t kFuseTowerResetMoving = 0x20;  // the radio tower's reset lever runs; it plays one way
inline constexpr uint8_t kFuseTowerStolen = 0x40;       // the radio tower is hidden by its stolen-tower event
inline constexpr uint8_t kFuseTowerAnimating = 0x80;    // the radio tower's own `animation`: every use is ignored
struct FuseTowerRow {
    int32_t  id;          // 4
    uint8_t  flags;       // 1
    uint8_t  fuseCount;   // 1  -- 0..8
    uint8_t  lightCount;  // 1  -- 0..25
    uint8_t  kind;        // 1  -- 0 coordinate, 1 radio
    uint32_t lights;      // 4  -- bit i: puzzle light (a radio cell) i lit
    uint8_t  fuses[8];    // 8  -- 0 empty, 1 good, 2 blown
};
struct FuseTowerPayload {
    uint8_t       op;          // 1
    uint8_t       count;       // 1  -- op 0: rows
    uint8_t       index;       // 1  -- ops 1, 4, 5: the button or the fuse slot
    uint8_t       kind;        // 1  -- ops 1..6: the tower's kind
    int32_t       tower;       // 4  -- ops 1..6: the tower's id
    uint16_t      seq;         // 2  -- ops 1..6
    uint16_t      ack[coop::players::kMaxPeers];      // 32 -- op 0, by slot
    uint16_t      refused[coop::players::kMaxPeers];  // 32 -- op 0, by slot
    uint16_t      _pad2;       // 2
    FuseTowerRow rows[kFuseTowers];  // 80
};
static_assert(sizeof(FuseTowerRow) == 20, "FuseTowerRow must be 20 bytes");
static_assert(sizeof(FuseTowerPayload) == 156, "FuseTowerPayload must be 156 bytes");
static_assert(sizeof(FuseTowerPayload) <= 256 - 20 - 8, "FuseTowerPayload must fit one reliable datagram");

// The ATV's rig pose, velocity and condition (AtvState), keyed by its Key. A receiver keeps its own
// physics running and is corrected: the velocity is written from the wire every packet, the
// position error is closed by a bounded corrective velocity, and past a speed-scaled threshold the
// whole rig is put on the author's pose.
struct AtvStatePayload {
    WireKey  key;          // 32 -- the ATV's Key (FName string)
    float    x, y, z;      // 12 -- root body world location (cm; the root Mesh == the actor)
    float    pitch, yaw, roll;  // 12 -- full rotation (the ATV tips/flips, unlike a biped)
    float    linVelX, linVelY, linVelZ;  // 12 -- root body linear velocity (cm/s) at sample time
    float    angVelX, angVelY, angVelZ;  // 12 -- root body angular velocity (deg/s)
    // The host's stamp on a block it sends (occupantSlot, syncerSlot, kAtvFromSyncer): what a client
    // sends in them is overwritten by the host, never read.
    uint8_t  occupantSlot; // 1  -- the SEATED driver's peer slot (0xFF = seat free), the seat the host
                           //      judged. The SEAT, not the syncer: device_occupancy's E-press deny reads
                           //      it, so a peer merely GRABBING the ATV must not appear here.
    uint8_t  syncerSlot;   // 1  -- who writes this ATV's pose and condition, assigned by the host: 0 = the
                           //      host itself, k = client slot k
    uint8_t  stateBits;    // 1  -- bit0=isDriven, bit1=kAtvBrake, bit2=grabbed (the sender's grav hand holds it),
                           //      bit3=kAtvFromSyncer, bit4=kAtvTrap, bit5=kAtvLights, bit6=kAtvTurbo, bit7=kAtvHorn
    uint8_t  adopt;        // 1  -- 1 = host connect-snapshot (warp as is), 0 = live stream
    // The riding kerfur's element id, 0 = none; the host's, on every block it sends (a client's carry 0 and the host never
    // reads them). MTA carries an occupant's vehicle on the ped's add
    // (reference/mtasa-blue/Server/mods/deathmatch/logic/packets/CEntityAddPacket.cpp:874-884); ours rides the ATV's
    // stamp, since an ATV has one rider and the stamp already reaches the driver and every joiner.
    uint32_t riderEid;     // 4
    uint8_t  driveBits;    // 1  -- bit0 kAtvThrottle: the driver's forward or back key is down (its engine's drive sound)
    // The ATV's three passenger seats, the host's table on every block it sends (a client's block carries what its own
    // copy holds, which the host overwrites and never reads). A byte is the peer slot in that seat, 0xFF = free; a
    // zero would name the host, so a producer writes every byte. A receiver takes a block's rows only when each is 0xFF
    // or below kMaxPeers; otherwise it keeps the rows it had for that ATV.
    uint8_t  passengerSlot[3];  // 3 -- seats 1, 2 and 3; the condition block below stays the struct's tail
    // The condition block: the tires' and dirt's accumulators travel from the syncer (fuel and health are the host
    // copy's absolute, a client syncer's burn taken only under its ack, see ackSeq); a mirror's own accrual is held at
    // zero, so overwriting never races an irreversible act. Presence (tiresMask, hasSpare) is the
    // host's own copy's on every block the host sends, its re-send of a syncer's block included; a client's block
    // carries what its copy holds, which the host only compares: every change of a part is run by the host (AtvPartIntent).
    float    tiresDurability[4];  // 16 -- 0..100 per wheel (order: the game's tires[] index order)
    float    tiresDirt[4];        // 16 -- 0..1 per wheel
    float    bodyDirt;            // 4  -- ATV_C `dirt` (body scalar; updDirt writes it to the mesh)
    float    spareDurability;     // 4  -- spareTire_durability (no visual consumer; value truth)
    float    spareDirt;           // 4  -- spareTire_dirt
    float    fuel;                // 4  -- 0..100
    float    health;              // 4  -- -1..100 as a client syncer may send it; the host copy's own is the truth
    float    battery;             // 4  -- 0..100 rounded up to a tenth, or -1 with none fitted; the driver's copy alone drains by
                                  //      driving. Taken as fuel is; whether one is fitted is AtvHostState's to say
    uint8_t  tiresMask;           // 1  -- bit i = tires[i] (PRESENCE -- the host's own copy only)
    uint8_t  tiresValid;          // 1  -- 0 = the producer could not read the arrays; the receiver touches nothing (mask 0
                                  //      is a legal state, all four ejected, so absence needs its own bit)
    uint8_t  hasSpare;            // 1  -- hasSpareTire (PRESENCE -- the host's own copy only)
    int8_t   spareFixes;          // 1  -- spareTire_fixes; signed: ejectWheel writes fixes-1 uncapped, so -1 is reachable,
                                  //      and getTireDamage's input is fixes (a uint8 wrap would render the wrong material)
    int8_t   tiresFixes[4];       // 4  -- per-wheel repair countdown (int32 in-game, int8 on wire)
    uint8_t  tiresTypes[4];       // 4  -- setWheelsType input (zero runtime writers measured; kept
                                  //      because it IS reducer input and 4 B closes the class)
    uint32_t ackSeq;              // 4  -- a client syncer: the newest AtvHostState stateSeq whose vitals it APPLIED for this
                                  //      ATV (0 until the first). The host: its own copy's current stateSeq, on its re-send
                                  //      of a syncer's block and on every block of its own copy. The host takes a client
                                  //      syncer's fuel, health and charge only from a block whose ackSeq is its current stateSeq.
};
static_assert(offsetof(AtvStatePayload, riderEid) == 84, "riderEid must follow adopt at offset 84");
static_assert(offsetof(AtvStatePayload, passengerSlot) == 89, "passengerSlot must follow driveBits at offset 89");
static_assert(sizeof(AtvStatePayload) == 164, "AtvStatePayload must be 164 bytes");
static_assert(sizeof(AtvStatePayload) <= 256 - 20 - 8, "AtvStatePayload must fit in one reliable datagram");

// stateBits bit 3: the block is the syncer's, re-sent by the host (a client syncer's pose and condition), not the
// host's own copy. A receiver applies the pose and condition of such a block to an ATV it does not sync; the host's
// own copy takes effect only when the host is the syncer.
constexpr uint8_t kAtvFromSyncer = 0x08;

// stateBits bit 4: the host's own copy has its `trap` set (the story event's explosion). The host writes it in every
// block it sends and ignores a client's bit; a client copy takes it from the stamp (atv_sync.cpp).
constexpr uint8_t kAtvTrap = 0x10;

// stateBits bits 1, 5, 6 and 7: the syncer's own copy's brake, lights, turbo and horn, written at each block build. The host
// takes them from an admitted block and applies a change to its copy; its re-send carries exactly these four to the others
// (bits 0 and 2 are the syncer's own, read by the host's judgement only). The horn is a LEVEL, as MTA's full keysync
// carries it (the pad's ShockButtonL, reference/mtasa-blue/Shared/mods/deathmatch/logic/Utils.cpp:798 read, :815 write):
// the syncer latches a press until one block has carried it and the block clears the latch, so a tap between two blocks
// is still sent, and a change of any of these bits makes the syncer's next block due at once, once per change. This
// replaces our earlier edge request. A receiver replays the horn on a change of the level (atv_stream_gates.cpp).
constexpr uint8_t kAtvBrake = 0x02;
constexpr uint8_t kAtvLights = 0x20;
constexpr uint8_t kAtvTurbo = 0x40;
constexpr uint8_t kAtvHorn = 0x80;
constexpr uint8_t kAtvControlBits = kAtvBrake | kAtvLights | kAtvTurbo | kAtvHorn;

// driveBits bit 0: the driver's forward or back key is down on the sender's copy. The host re-sends a client syncer's block
// with this bit alone (the rest of the byte and the pad zeroed); a receiver's copy runs the drive sound of it
// (atv_engine.cpp), never the game's own drive state.
constexpr uint8_t kAtvThrottle = 0x01;

// An ATV (AtvSpawn): the host ATV's own game Key and its class, so the receiver spawns the exact skin
// under that Key. The Key is at most 31 chars (an ATV's is 22, or "ATV"); a receiver drops a longer one.
struct AtvSpawnPayload {
    WireKey       key;         // 32 -- the host ATV's game Key (A::GetKeyString)
    WireClassName className;   // 64 -- "ATV_C" or a skin subclass
    float         x, y, z;     // 12 -- spawn pose (cm)
    float         pitch, yaw, roll;  // 12
};
static_assert(sizeof(AtvSpawnPayload) == 120, "AtvSpawnPayload must be 120 bytes");
static_assert(sizeof(AtvSpawnPayload) <= 256 - 20 - 8,
              "AtvSpawnPayload must fit in one reliable datagram (kMaxReliablePayload)");

// An ATV's teardown (AtvDestroy), named by its game Key.
struct AtvDestroyPayload {
    WireKey key;       // 32
};
static_assert(sizeof(AtvDestroyPayload) == 32, "AtvDestroyPayload must be 32 bytes");

// The end of the host's ATV set for one joiner (AtvSetComplete): how many AtvSpawns the snapshot sent ahead of it.
struct AtvSetCompletePayload {
    uint32_t count;    // 4 -- the AtvSpawns of this set
};
static_assert(sizeof(AtvSetCompletePayload) == 4, "AtvSetCompletePayload must be 4 bytes");

// A client's sit in one of an ATV's seats, or its leaving it (AtvSeat). One seq counter per client for its sits,
// leaves and takeovers (1..255, wrapping to 1); the host keeps no record of it and echoes it in the answer.
struct AtvSeatPayload {
    WireKey key;       // 32 -- the ATV's Key
    uint8_t seat;      // 1  -- 0 the driver's, 1..3 a passenger seat (a sit names the seat it asks for; the host may grant
                       //      another free one, and says which in the answer); anything above 3 is refused
    uint8_t action;    // 1  -- 1 sit, 0 leave; anything else is malformed
    uint8_t seq;       // 1
    uint8_t pad;       // 1  -- zero
};
static_assert(sizeof(AtvSeatPayload) == 36, "AtvSeatPayload must be 36 bytes");
static_assert(sizeof(AtvSeatPayload) <= 256 - 20 - 8, "AtvSeatPayload must fit in one reliable datagram");

// A client's grav-hand grab of an ATV (AtvTakeover): the request to become its syncer.
struct AtvTakeoverPayload {
    WireKey key;       // 32 -- the ATV's Key
    uint8_t seq;       // 1  -- the client's one counter, as AtvSeatPayload's
    uint8_t pad[3];    // 3  -- zero
};
static_assert(sizeof(AtvTakeoverPayload) == 36, "AtvTakeoverPayload must be 36 bytes");
static_assert(sizeof(AtvTakeoverPayload) <= 256 - 20 - 8, "AtvTakeoverPayload must fit in one reliable datagram");

// Why the host refused an AtvSeat or AtvTakeover. Wire-visible: the values are stable and a client logs them.
enum class AtvRefusal : uint8_t {
    Admitted = 0,
    NotWorldReady = 1,   // never answered; counted
    Malformed = 2,
    UnknownAtv = 3,
    NoSeat = 4,
    NotOccupant = 5,
    SenderDead = 6,
    SeatPaced = 7,
    AlreadySeated = 8,
    Occupied = 9,
    NoBody = 10,
    OutOfReach = 11,
    NoTarget = 12,
    Seated = 13,
    Synced = 14,
    TakeoverPaced = 15,
};

// The host's verdict on one request (AtvAnswer), with the seat and the syncer it holds for that ATV: 0xFF and 0 when
// it holds no entry for the key. Every answer to a passenger request, an accept or a refusal, carries that request's
// passenger seat in passengerSeat (the granted seat on an accept); an answer to a driver request carries 0.
struct AtvAnswerPayload {
    WireKey key;           // 32 -- the request's key
    uint8_t seq;           // 1  -- the request's seq
    uint8_t admitted;      // 1  -- 1 granted, 0 refused
    uint8_t occupantSlot;  // 1  -- the host's driver seat for that ATV (0xFF = free)
    uint8_t syncerSlot;    // 1  -- the host's syncer for that ATV (0 = the host)
    uint8_t reason;        // 1  -- an AtvRefusal
    uint8_t passengerSeat; // 1  -- 1..3 the passenger seat asked or granted, 0 for a driver request
    uint8_t pad[2];        // 2  -- zero
};
static_assert(sizeof(AtvAnswerPayload) == 40, "AtvAnswerPayload must be 40 bytes");
static_assert(sizeof(AtvAnswerPayload) <= 256 - 20 - 8, "AtvAnswerPayload must fit in one reliable datagram");

// A client's work on an ATV's wheels or spare (AtvPartIntent). The scalars are the wheel the sender's hand held, read
// on its machine as it sent: a fitted or stowed wheel's three; or the worn-out wheel's on the copy it syncs. The host
// clamps them to the game's domains. The battery is not here: its fit and unscrew are AtvRequest's (atv_host_op::kBatteryIn, kBatteryOut).
namespace atv_part {
constexpr uint8_t kRemoveWheel = 0;    // the wrench's last step on a fitted wheel: `index`
constexpr uint8_t kFitWheel = 1;       // the held wheel into the empty socket `index`
constexpr uint8_t kStowSpare = 2;      // the held wheel into the spare box
constexpr uint8_t kTakeSpare = 3;      // the spare out of its box
constexpr uint8_t kEjectWheel = 4;     // a hit wore the fitted wheel `index` out on the copy the sender syncs: it flies off
constexpr uint8_t kOpCount = 5;
}  // namespace atv_part
struct AtvPartIntentPayload {
    WireKey key;         // 32 -- the ATV's Key
    uint8_t op;          // 1  -- an atv_part op; anything else is malformed
    uint8_t index;       // 1  -- kRemoveWheel, kFitWheel, kEjectWheel: the wheel, 0..3; else 0
    int8_t  fixes;       // 1  -- kFitWheel, kStowSpare, kEjectWheel: the wheel's repair countdown; else 0
    uint8_t pad;         // 1  -- zero
    float   durability;  // 4  -- kFitWheel, kStowSpare: the wheel's durability; else 0 (a worn-out wheel's is 0)
    float   dirt;        // 4  -- kFitWheel, kStowSpare, kEjectWheel: the wheel's dirt; else 0
};
static_assert(sizeof(AtvPartIntentPayload) == 44, "AtvPartIntentPayload must be 44 bytes");
static_assert(sizeof(AtvPartIntentPayload) <= 256 - 20 - 8, "AtvPartIntentPayload must fit in one reliable datagram");

// A wash of an ATV's body (AtvWash): what ATV_C::cleanSponge took off, summed to at least the condition block's dirt step.
// The host's answer to a wash it refused carries the dirt its copy holds instead, for the asker to write back.
constexpr uint8_t kAtvWashFall = 0;
constexpr uint8_t kAtvWashDirt = 1;
struct AtvWashPayload {
    WireKey key;   // 32 -- the ATV's Key
    float   fall;  // 4  -- a fall: above 0, at most 1 (the whole of an ATV's dirt); the dirt itself: 0 to 1
    uint8_t what;  // 1  -- kAtvWashFall, or (host to client only) kAtvWashDirt
};
static_assert(sizeof(AtvWashPayload) == 37, "AtvWashPayload must be 37 bytes");

// The drone's state (DroneState): transform, activity, effect bits and the dust anchor.
struct DroneStatePayload {
    float   x, y, z;           // 12 -- root actor world location (cm)
    float   pitch, yaw, roll;  // 12 -- full rotation (the drone leans/pitches in flight)
    uint8_t active;            // 1  -- Adrone_C::Active (dormant<->flying); a change is sent at once
    uint8_t stateBits;         // 1  -- bit 0 rotor dust, bit 1 arrived, bit 2 has sack, bit 3 leaveAfter5min
    uint8_t adopt;             // 1  -- 1 = host connect-snapshot (snap as is), 0 = live stream
    uint8_t _pad;              // 1
    float   dustX, dustY, dustZ;  // 12 -- the dust emitter's world location, which the host's tick pins to its ground
                                  //        trace; the mirror replays the same calls. Valid while bit 0 is set.
    uint32_t hostMs;              // 4  -- the host's clock when it sent this pose (ms, wraps): the client plays the
                                  //        poses back on the host's own timing, not on when they happened to arrive
};
static_assert(sizeof(DroneStatePayload) == 44, "DroneStatePayload must be 44 bytes");

// A shop order (OrderRequest), client to host: this header, then chunkItems packed items, each
//     uint8  head;        // low 7 bits: the name's length (1..kMaxOrderRowName); top bit: the kind,
//                         //   clear for a row name, set for a class (the queue mirror's; see OrderQueue)
//     <length bytes>      // the name (ASCII)
//     a class item only:  uint8 asPropLen (0..kMaxOrderRowName, 0 for None), then the asProp name
// A request's item is a row name and nothing else, and one by class drops the request: the host
// prices it from its own table (a client may name what, never what it costs) and rolls its own
// delivery time. An order that does not fit one
// datagram is split into messages sharing orderId; the host assembles by (sender slot, orderId)
// and commits once all totalItems arrived.
struct OrderRequestHeader {
    uint32_t orderId;     // 4 -- client-local monotonic order id (unique per sender slot)
    uint16_t totalItems;  // 2 -- total items in the WHOLE order (1..kMaxOrderItems)
    uint16_t baseIndex;   // 2 -- index of this chunk's first item (== items already sent)
    uint16_t chunkItems;  // 2 -- items carried in THIS message
    uint16_t _pad;        // 2
};
static_assert(sizeof(OrderRequestHeader) == 12, "OrderRequestHeader must be 12 bytes");

// The host's delivery queue as clients mirror it (OrderQueue): this header, then, for an append,
// chunkItems packed items as OrderRequest packs them, each by its row or, for an item a world event
// built outside the shop with no row (the daily delivery, a gift), by its class and asProp. An append that does
// not fit one datagram is split into consecutive messages; a client assembles them in order (one
// lane) and appends once all totalItems arrived. An append of no items (totalItems 0, the order the
// host could not read) still takes its place, so the queues keep one length.
struct OrderQueueHeader {
    uint8_t  op;          // 1 -- 0 reset (empty the queue), 1 append, 2 pop the first order
    uint8_t  _pad[3];     // 3
    float    eta;         // 4 -- append: the order's delivery time (Fstruct_storeOrder.time); else 0
    uint16_t totalItems;  // 2 -- append: items in the whole order (0..kMaxOrderItems); else 0
    uint16_t baseIndex;   // 2 -- append: index of this message's first item
    uint16_t chunkItems;  // 2 -- append: items carried in this message
    uint16_t _pad2;       // 2
};
static_assert(sizeof(OrderQueueHeader) == 16, "OrderQueueHeader must be 16 bytes");

// Economy wire bounds (host trust boundary -- a client must not make the host allocate unbounded).
inline constexpr int kMaxOrderItems   = 64;  // a cart > 64 line-items is rejected as garbage
inline constexpr int kMaxOrderRowName = 96;  // `list_store` keys are short identifiers; cap the string

// Why the host refused a shop order (OrderRefused). Refusal only: a committed order moves the
// balance, which BalanceSync already corrects.
enum class OrderRefusedReason : uint8_t {
    UnknownItem  = 1,  // a row name that is not in the host's own list_store
    Unaffordable = 2,  // the host's OWN balance is short (the client's BP gate tested a mirror that
                       // was stale, or two clients ordered in the same drain pass, or it was bypassed)
    NoCatalog    = 3,  // ue_wrap::store_catalog is INVALID on the host -- fail closed, never guess
    CommitFailed = 4,  // the native makeAnOrder never produced its saveSlot.orders row
};

struct OrderRefusedPayload {
    uint32_t orderId;  // 4 -- echoes OrderRequestHeader.orderId so the client can find its cart items
    uint8_t  reason;   // 1 -- OrderRefusedReason
    uint8_t  _pad[3];  // 3
};
static_assert(sizeof(OrderRefusedPayload) == 8, "OrderRefusedPayload must be 8 bytes");

// A coin-gun sale (CoinGunSell): the sold prop by key, with the eid as the keyless fallback, the
// way PropDestroy names it, and the ask's number. Nothing else is trusted: the host re-derives the
// value from its own copy through sellObject, mints the coins itself and positions them from the sold
// prop, so no price, count or gun id belongs here. A client that cannot name the prop sends nothing.
struct CoinGunSellPayload {
    WireKey  key;        // 32 -- the SOLD prop's save Key. len=0 -> keyless, resolve by eid.
    uint32_t elementId;  // 4  -- the SOLD prop's Element id in the SENDER's band. 0 = none.
    uint32_t seq;        // 4  -- the ask's number, echoed by CoinGunResult
};
static_assert(sizeof(CoinGunSellPayload) == 40, "CoinGunSellPayload must be 40 bytes");

// The host's answer to a sale (CoinGunResult): Sold carries the host's price, which can differ from
// the seller's local toast since price multipliers are per instance; every other code is a refusal
// that must be said, or a shot would read as doing nothing.
enum class CoinGunResultCode : uint8_t {
    Sold          = 1,  // minted; `points` is the price the host derived from ITS copy
    NoSuchProp    = 2,  // neither the key nor the eid resolves to a live prop in the host's world
    AlreadySold   = 3,  // this exact artifact was already minted for and has not died yet
    NoGun         = 4,  // the sender's hand holds no prop_coingun_C on the host's side, the gun the sale runs on
    NotSellable   = 5,  // the host's own sellObject said sold=0 for this prop's name
    HostInternal  = 6,  // a reflection resolve / dispatch on the host failed -- our bug, not theirs
    TooFarAway    = 7,  // the named prop is not within the sender's reach: the gun traces 10 m from the sender's
                        // own camera, so anything farther is an enumeration, not a sale. Also the answer when the
                        // sender has no live puppet to measure against (fail closed)
    TooFast       = 8,  // the sender's budget of sales is spent
    Held          = 9,  // another player holds, hooks or has reserved the prop
};

struct CoinGunResultPayload {
    uint8_t  code;       // 1 -- CoinGunResultCode
    uint8_t  allBronze;  // 1 -- Sold only: 1 when the host saw the whole mint and every coin was under 25 points
    uint8_t  _pad[2];    // 2
    int32_t  points;     // 4 -- the price the host minted (Sold only; 0 on every refusal)
    uint32_t seq;        // 4 -- the ask's number, from CoinGunSell
};
static_assert(sizeof(CoinGunResultPayload) == 12, "CoinGunResultPayload must be 12 bytes");

// A coin collect (CoinCollect): the coin's host-band eid is its whole identity, since a coin is a
// host-minted world actor with no save key; the client echoes the id the host issued.
struct CoinCollectPayload {
    uint32_t elementId;  // 4 -- the coin's WorldActor eid, in the HOST's band
    uint32_t _pad;       // 4 -- 8-byte alignment
};
static_assert(sizeof(CoinCollectPayload) == 8, "CoinCollectPayload must be 8 bytes");

// --- Admission ---
// See the AuthHello, AuthChallenge and AuthProof kinds for the exchange and for why no public key
// appears in these payloads. Sizes are the primitives': 32 = an Ed25519 public key = a SHA-256
// digest = our nonce; 64 = an Ed25519 signature. The largest is 100 bytes, well inside
// kMaxReliablePayload.
inline constexpr int kAuthNonceBytes = 32;
inline constexpr int kAuthSigBytes   = 64;

struct AuthHelloPayload {
    uint8_t nonce[kAuthNonceBytes];  // 32 -- the CLIENT's freshness, which the host signs
};
static_assert(sizeof(AuthHelloPayload) == 32, "AuthHelloPayload must be 32 bytes");

// LOBBY-PASSWORD FLAGS on the challenge. The host TELLS the joiner whether a
// password is wanted, rather than the joiner inferring it from the browser row:
// a DIRECT or LAN connect has no row at all, and a client that guessed wrong
// would either withhold a required proof or emit one to a host that never asked
// (which is exactly the emission `lobby_password.h`'s rule forbids).
inline constexpr uint8_t kAuthFlagPasswordRequired = 0x01;

struct AuthChallengePayload {
    uint8_t nonce[kAuthNonceBytes];  // 32 -- the HOST's freshness, which the client signs
    uint8_t sig[kAuthSigBytes];      // 64 -- host's signature over the client's nonce blob
    uint8_t flags;                   // kAuthFlag* -- what the host requires of us
    uint8_t _pad[3];                 // explicit: the struct is memcpy'd whole off the wire
};
static_assert(sizeof(AuthChallengePayload) == 100, "AuthChallengePayload must be 100 bytes");

struct AuthProofPayload {
    uint8_t sig[kAuthSigBytes];      // 64 -- client's signature over the host's nonce blob
    // THE PASSWORD TAG IS A SEPARATE FIELD AND NOT PART OF THE SIGNED BLOB, and
    // that separation is the whole security argument -- see `lobby_password.h`.
    // Mixing a KDF of the password into a signature the verifier can recompute is
    // an OFFLINE ORACLE; kept apart, a rogue host learns nothing it can grind,
    // and a client that has not BOUND the host to its advertised identity sends
    // hasPw = 0 rather than a tag.
    uint8_t hasPw;                   // 1 = tag is present and meaningful
    uint8_t _pad[3];
    uint8_t pwTag[32];               // HMAC-SHA256(K, blob) -- zero when hasPw = 0
};
static_assert(sizeof(AuthProofPayload) == 100, "AuthProofPayload must be 100 bytes");

// A character birth (EntitySpawn): the class, the host-allocated element id ([1, 32768); 0 is
// invalid), the transform and scale, whether the host's copy came from the save (the client then
// adopts its own twin by class instead of spawning), whether it is hidden, and the kerfur reconcile eid.
struct EntitySpawnPayload {
    WireClassName className;       // 64 -- "npc_zombie_C", "kerfurOmega_mannequin_C", etc.
    uint32_t      elementId;       // 4 -- host-allocated, [1, 32768); 0 = invalid
    uint8_t       savePersisted;   // 1 -- 1 = a save object the joining client also loaded; adopt the local twin by class (the
                                   //      kerfur's save key is random per peer, so only the presence of a key is portable)
    uint8_t       hostHidden;      // 1 -- 1 = the host's copy is hidden (set for a family with a hidden look alone):
                                   //      the mirror is made hidden, before it is ever drawn
    uint8_t       _pad[2];         // 2 -- align loc to 4
    float         locX, locY, locZ;            // 12 -- world cm at spawn time
    float         rotPitch, rotYaw, rotRoll;   // 12 -- FRotator
    float         scaleX, scaleY, scaleZ;      // 12 -- actor scale at spawn; receivers sanitize via SanitizeWireScaleAxis
    uint32_t      retireOffEid;    // 4 -- for a kerfur the host turned on in the join window: the host eid of the off-prop it
                                   //      replaced; the joiner retires that mirror by eid. 0 = not a window turn-on.
};
static_assert(sizeof(EntitySpawnPayload) == 112, "EntitySpawnPayload must be 112 bytes");
static_assert(sizeof(EntitySpawnPayload) <= 256 - 20 - 8,
              "EntitySpawnPayload must fit in one reliable datagram");

// The basalt pillars that grew (HexPillarGrow): `count` rows, and no more bytes than they take.
inline constexpr int kHexPillarRows = 25;
struct HexPillarGrowPayload {
    uint8_t count;    // 1 -- 1..kHexPillarRows
    uint8_t _pad[3];  // 3 -- zeroed
    struct Row {
        uint32_t elementId;  // 4 -- the pillar's world-actor element
        float    growth;     // 4 -- its growth, -0.002 to about 1
    } rows[kHexPillarRows];  // 200
};
static_assert(sizeof(HexPillarGrowPayload) == 204, "HexPillarGrowPayload must be 204 bytes");
static_assert(sizeof(HexPillarGrowPayload) <= 256 - 20 - 8, "HexPillarGrowPayload must fit in one reliable datagram");

// A world actor birth (WorldActorSpawn): the class, the host-allocated element id, the transform
// and scale, and an opaque birth blob the receiving class interprets.
struct WorldActorSpawnPayload {
    WireClassName className;                   // 64 -- "piramid2_C", "baocoin_C", ...
    uint32_t      elementId;                   // 4  -- host-allocated, [1, 32768); 0 = invalid
    float         locX, locY, locZ;            // 12 -- world cm at spawn/snapshot time
    float         rotPitch, rotYaw, rotRoll;    // 12 -- FRotator
    float         scaleX, scaleY, scaleZ;      // 12 -- actor Scale3D; receivers run SanitizeWireScaleAxis
    // The birth blob. Opaque to this lane: the receiving class decodes its own bytes and no type
    // comes off the wire. birthLen 0 means the producer carried nothing and the receiver leaves the
    // class default alone; a producer that cannot read logs loudly instead of sending 0. Three
    // allowlisted classes write a property inside their deferred spawn window in three different
    // types (an int, an object reference, two strings), which is why a blob and not a typed field.
    // A member, never bytes appended past sizeof: both ends copy sizeof(p).
    uint8_t       birthLen;                    // 1  -- bytes valid in `birth`; 0 = none carried
    uint8_t       birth[64];                   // 64 -- class-interpreted; see the class's own decoder
    uint8_t       _pad[3];                     // 3  -- explicit; the struct is 4-aligned for the floats
    // The payload uses 172 of the 228 usable bytes. A class whose birth content does not
    // fit length-prefixed in 64 bytes needs the blob sized first.
};
static_assert(sizeof(WorldActorSpawnPayload) == 172,
              "WorldActorSpawnPayload must be 172 bytes");
static_assert(sizeof(WorldActorSpawnPayload) <= 256 - 20 - 8,
              "WorldActorSpawnPayload must fit in one reliable datagram");

// The receiver-side scale sanitizer, a trust-boundary check like the coordinate bounds: a
// non-finite, zero or absurd scale must not reach FinishSpawning. Unit scale is the fallback.
inline float SanitizeWireScaleAxis(float s) {
    if (!(s > 0.01f && s < 100.f)) return 1.f;  // NaN fails both comparisons -> 1
    return s;
}

// A character death (EntityDestroy): the element id of the mirror to tear down.
struct EntityDestroyPayload {
    uint32_t elementId;  // host-allocated, [1, 32768); 0 = invalid
    uint32_t _pad;       // 8-byte alignment
};
static_assert(sizeof(EntityDestroyPayload) == 8, "EntityDestroyPayload must be 8 bytes");
static_assert(sizeof(EntityDestroyPayload) <= 256 - 20 - 8,
              "EntityDestroyPayload must fit in one reliable datagram (kMaxReliablePayload)");

// A teleport (TeleportClient): the pose to apply with K2_TeleportTo. NaN and Inf are rejected
// before the engine call; a host receiving one ignores it.
struct TeleportClientPayload {
    float locX, locY, locZ;        // 12 -- world cm
    float rotPitch, rotYaw, rotRoll; // 12 -- degrees
};
static_assert(sizeof(TeleportClientPayload) == 24, "TeleportClientPayload must be 24 bytes");
static_assert(sizeof(TeleportClientPayload) <= 256 - 20 - 8,
              "TeleportClientPayload must fit in one reliable datagram");

// RestoreVitals carries no payload: the receiver maxes out food, sleep and health.

// An item activation (ItemActivate): an equipment item whose world effect lives on the player (the
// flashlight's cone is on the player actor, so the puppet carries it), or a world prop with its own
// light or audio named by its key hash. itemClassHash is a CRC32 of the class name; the cone fields
// snapshot the sender's light after the Blueprint ran, so the puppet mirrors brightness and focus
// without a mode table.
struct ItemActivatePayload {
    uint32_t itemClassHash;   // CRC32 of item UClass FName string (cross-peer stable)
    // The sender's Player element id (host range from the host, peer range from a client); the
    // receiver routes by its slot and uses it as the self-echo guard. 0 = not yet minted; the
    // receiver then routes by the sender slot.
    uint32_t senderElementId;
    uint8_t  state;           // 0 = off / inactive, 1 = on / active
    uint8_t  flags;           // bit0: has_actor_key (1 = use actorKeyHash)
    uint8_t  mode;            // mp.flashlightMode (0 spread, 1 focused); carried, not written
    uint8_t  _pad;            // 1
    uint32_t actorKeyHash;    // CRC32(Aprop_C::Key string) when flags.has_actor_key=1; 0 otherwise
    float    intensity;       // light_R.Intensity after the Blueprint ran (Unitless scale ~0..10)
    float    outerConeAngle;  // light_R.OuterConeAngle (degrees; ~40 default, ~12 focused)
    float    innerConeAngle;  // light_R.InnerConeAngle (degrees; ~0 default, varies)
};
static_assert(sizeof(ItemActivatePayload) == 28,
              "ItemActivatePayload must be exactly 28 bytes");
static_assert(sizeof(ItemActivatePayload) <= 256 - 20 - 8,
              "ItemActivatePayload must fit in one reliable datagram");

// flags bits for ItemActivatePayload.flags
inline constexpr uint8_t kItemActivateFlag_HasActorKey = 0x01;

// A hit on a player (PlayerHit), host to the victim: the verb the host's copy of the hit ran on the
// victim's puppet, rebuilt on the victim's own player with only the arguments the Blueprint reads.
// `hit` of addDamage travels as a default hit result and `skipSetting` as false. Host-authored, so
// the receiver checks the format only: a zero-damage knock-down and a lethal 1E+27 are both real.
// ForceDrop is no hit: a creature that takes what a player holds asks for it, and the victim's own
// player lets go of it, which the game's puppet, holding nothing of its own, cannot do for it.
// Plain is a hit made by `Add Player Damage` itself with no bleeding, as the murder kerfur's spike is; PlainBlood is the same
// call with it, as a Rufus's hold is.
// KnockDown is the fall alone (`ragdollMode`), as a ghost car's hit is.
inline constexpr uint8_t kPlayerHitVerbAddDamage = 0;  // v0 = impact
inline constexpr uint8_t kPlayerHitVerbPunch     = 1;  // v0 = fullBody, v1 = boneImp, v2 = damageLocation
inline constexpr uint8_t kPlayerHitVerbForceDrop = 2;  // the player's forceDrop(); nothing else of the payload is read
inline constexpr uint8_t kPlayerHitVerbPlain     = 3;  // v0 = damageLocation; no blood
inline constexpr uint8_t kPlayerHitVerbKnockDown = 4;  // nothing else of the payload is read
inline constexpr uint8_t kPlayerHitVerbPlainBlood = 5;  // as Plain, with blood
inline constexpr uint8_t kPlayerHitBoneCount     = 6;  // bone: None, chest, head, pelvis, torso, lowlegs
// cue: a sound the hit's maker plays in 2D beside the verb, which the host refused and the victim plays.
inline constexpr uint8_t kPlayerHitCueNone       = 0;
inline constexpr uint8_t kPlayerHitCueWalker     = 1;  // a walking mannequin's break_flesh_3
inline constexpr uint8_t kPlayerHitCueStab       = 2;  // a Krampus's stab_cue
inline constexpr uint8_t kPlayerHitCueSlap       = 3;  // an antibreather's impact_bodyH_slap_Cue, at pitch 0.8
inline constexpr uint8_t kPlayerHitCueSlapPlain  = 4;  // a following Ariral's impact_bodyH_slap_Cue, at pitch 1.0
inline constexpr uint8_t kPlayerHitCueCount      = 5;

struct PlayerHitPayload {
    uint32_t targetElementId;  // the VICTIM's Player Element id (host-stamped)
    uint8_t  verb;             // kPlayerHitVerb*
    uint8_t  bone;             // punch's bn1 as an index into the six names; 0 (None) for addDamage
    uint8_t  cue;              // kPlayerHitCue*
    uint8_t  pad;              // 0, ignored
    uint32_t sourceEid;        // the creature's element (an Npc's, or a creature prop's), whose copy on the victim's
                               // machine becomes addDamage's `actor` or the damage verb's source; 0 = a null actor
    float    damage;           // raw amount; the victim's armor and branches act on it
    float    v0[3];
    float    v1[3];
    float    v2[3];
};
static_assert(sizeof(PlayerHitPayload) == 52,
              "PlayerHitPayload must be exactly 52 bytes");
static_assert(sizeof(PlayerHitPayload) <= 256 - 20 - 8,
              "PlayerHitPayload must fit in one reliable datagram");

// A wisp's touch of a player (WispTouch), host to the victim's own machine: the Npc element id of the wisp, whose
// copy there runs the touch.
struct WispTouchPayload {
    uint32_t wispEid;
};
static_assert(sizeof(WispTouchPayload) == 4, "WispTouchPayload must be exactly 4 bytes");

// The touched player's answer (WispTouchAnswer), client to host: the eid it was told, and whether its scene is on.
struct WispTouchAnswerPayload {
    uint32_t wispEid;
    uint8_t  begun;   // 0 or 1; anything else is malformed
    uint8_t  pad[3];  // zero
};
static_assert(sizeof(WispTouchAnswerPayload) == 8, "WispTouchAnswerPayload must be exactly 8 bytes");

// A creature's show (CreatureShow). `op` says which fields below it carries (coop/creatures/creature_show_wire); a
// field its op does not name is zero, an index field 0xFF or 0xFFFF. `asset` and `atten` are places in the asset
// list of the creature's class and `component` one in its component list (coop/creatures/creature_show_table), and
// `tag` is that asset list's own, so that a machine whose lists differ drops the message.
inline constexpr uint8_t kCreatureShowSoundAt = 0;    // a sound at a place
inline constexpr uint8_t kCreatureShowEffectAt = 1;   // an effect at a place
inline constexpr uint8_t kCreatureShowMontage = 2;    // a montage of a skeletal mesh component
inline constexpr uint8_t kCreatureShowAudioPlay = 3;  // an audio component plays
inline constexpr uint8_t kCreatureShowAudioStop = 4;  // an audio component stops
inline constexpr uint8_t kCreatureShowBurst = 5;      // a particle component bursts
inline constexpr uint8_t kCreatureShowLook = 6;       // one value of the creature's look, at place `section`
inline constexpr uint8_t kCreatureShowEffectOn = 7;   // an effect attached to a scene component, at a relative place
inline constexpr uint8_t kCreatureShowSoundFlat = 8;  // a sound heard everywhere, with no place; never a looping one
inline constexpr uint8_t kCreatureShowParticleStop = 9;  // a particle component is deactivated
inline constexpr uint8_t kCreatureShowOps = 10;
inline constexpr uint16_t kCreatureShowLooks = 8;     // how many values a creature's look holds at most
inline constexpr uint8_t kCreatureShowRestart = 0x01;  // the component starts over
inline constexpr uint8_t kCreatureShowLooping = 0x02;  // the sound loops, or the montage section follows itself
inline constexpr uint8_t kCreatureShowNoComponent = 0xFF;
inline constexpr uint16_t kCreatureShowNone = 0xFFFF;  // no asset, attenuation or section
struct CreatureShowPayload {
    uint32_t eid;       // the creature's Npc element
    uint8_t  op;        // kCreatureShow*
    uint8_t  flags;     // kCreatureShowRestart, kCreatureShowLooping
    uint8_t  component;
    uint8_t  pad;       // zero
    uint16_t asset;
    uint16_t atten;
    uint16_t section;   // a montage's starting section; a look's place in its row
    uint16_t tag;
    float    place[3];  // world; a burst's and an attached effect's are relative to the component
    float    turn[3];   // pitch, yaw, roll
    float    scale[3];
    float    volume;
    float    pitch;     // a montage's play rate
    float    position;  // a montage's start, in seconds
    int32_t  value;     // a look's
    uint32_t pad2;      // zero
};
static_assert(sizeof(CreatureShowPayload) == 72, "CreatureShowPayload must be exactly 72 bytes");

// A cremator's hit on a player (CrematorHit), host to the victim's own machine. `key` is the cremator's lane key as
// KeyedTogglePayload carries it; `verb` is kCrematorHitVerb*; `igniteSeconds` is read for the ignite verb alone.
inline constexpr uint8_t kCrematorHitVerbDamage = 0;
inline constexpr uint8_t kCrematorHitVerbIgnite = 1;
struct CrematorHitPayload {
    WireKey key;            // 32
    uint8_t verb;           // 1
    uint8_t pad[3];         // 3 -- zero
    float   igniteSeconds;  // 4
};
static_assert(sizeof(CrematorHitPayload) == 40, "CrematorHitPayload must be 40 bytes");
static_assert(sizeof(CrematorHitPayload) <= 256 - 20 - 8, "CrematorHitPayload must fit in one reliable datagram");

// WispGrab, host to one victim: the host's wisp is grabbing this client's puppet; the host
// tells the victim to ragdoll-die after a fixed delay. The
// receiver requires slot 0 as sender and its own element id as victim.
struct WispGrabPayload {
    uint32_t victimElementId;  // the addressed peer's Player Element id (self-verify == own)
    uint32_t wispElementId;    // the killerwisp NPC Element id (tear-mirror association)
    uint32_t killDelayMs;      // host-decided delay before the victim ragdolls (~tear length)
};
static_assert(sizeof(WispGrabPayload) == 12, "WispGrabPayload must be exactly 12 bytes");
static_assert(sizeof(WispGrabPayload) <= 256 - 20 - 8,
              "WispGrabPayload must fit in one reliable datagram");

// WispTear, host to all: play the tear on the local wisp mirror and attach the victim's puppet to
// its grab socket; on the victim's own machine there is no self-puppet.
struct WispTearPayload {
    uint32_t wispElementId;    // the killerwisp NPC Element id -> resolve the local mirror
    uint32_t victimSlot;       // cross-peer Registry slot of the victim (whose puppet to hold)
};
static_assert(sizeof(WispTearPayload) == 8, "WispTearPayload must be exactly 8 bytes");
static_assert(sizeof(WispTearPayload) <= 256 - 20 - 8,
              "WispTearPayload must fit in one reliable datagram");

// PyramidGather: the pyramid (a world actor element) and the wisp (a character element) of a
// committed gather; the client runs the game's gather commit on its mirrors.
struct PyramidGatherPayload {
    uint32_t pyramidEid;  // host-range WorldActor element id of the piramid2_C
    uint32_t wispEid;     // host-range Npc element id of the gathered killerwisp_C
};
static_assert(sizeof(PyramidGatherPayload) == 8, "PyramidGatherPayload must be exactly 8 bytes");
static_assert(sizeof(PyramidGatherPayload) <= 256 - 20 - 8,
              "PyramidGatherPayload must fit in one reliable datagram");

// The shared balance (BalanceSync): the absolute total, host to client.
struct BalancePayload {
    int32_t value;
};
static_assert(sizeof(BalancePayload) == 4, "BalancePayload must be exactly 4 bytes");

// The signature of a client's build claim (BuildSignature): which key signed it and the signature. What was signed is
// not sent: the host builds it from the Join's hash and its own game target and build number.
struct BuildSignaturePayload {
    uint8_t keyId;    // never 0
    uint8_t sig[64];
};
static_assert(sizeof(BuildSignaturePayload) == 65, "BuildSignaturePayload must be exactly 65 bytes");

// The slot assignment (AssignPeerSlot), host to one client: the slot and the host's own Player
// element id, which the client mirrors in slot 0 so the host's packets resolve to a Player.
struct AssignPeerSlotPayload {
    uint8_t  slot;            // 1..kMaxPeers-1
    uint8_t  _pad[3];         // zero
    uint32_t hostElementId;   // the host's local Player element id
};
static_assert(sizeof(AssignPeerSlotPayload) == 8,
              "AssignPeerSlotPayload must be exactly 8 bytes");

// The weather state (WeatherState). The host reads the fields off its live day-night cycle after
// its own scheduler ran; the client writes the config bits and dispatches the apply functions so
// the Blueprint listeners fan out (causeRain for rain, intComs_triggerSnow for snow).
//   flags: bit 0 isRaining, 1 isSnow, 2 enable_rain, 3 enable_fog, 4 enable_superfog,
//   5 enableSunlight, 6 enableMoonlight, 7 permanentRain.
// Wind: all four directional-wind fields travel and the client overwrites them every apply; the
// game's own setWindParameters writes only the rain pair, and the background pair diverged.
struct WeatherStatePayload {
    // The sender's Player element id; the receiver requires it to resolve to slot 0.
    uint32_t senderElementId;
    uint8_t  flags;              // see weather_flags bit layout above
    uint8_t  flags2;             // fog_flags2
    uint8_t  _pad[2];            // align the float block
    float    rainStrength;        // AdaynightCycle_C::rainStrength
    float    rainLightningChance; // AdaynightCycle_C::rainLightningChance
    float    rainDeactivateChance;// AdaynightCycle_C::rainDeactivateChance
    float    rainWindSpeed;       // AdaynightCycle_C::rainWindSpeed
    // The host's current interpolated levels, so a joiner snaps to them instead of ramping over
    // minutes. Not in the dedup signature, which hashes only the flags and the four rain scalars.
    float    rain;            // AdaynightCycle_C::rain -- the rainStrength EASE TARGET.
                              // Anchored on apply so ReceiveTick doesn't drag the synced
                              // rainStrength back to the client's local target.
    float    finalFogDensity; // AdaynightCycle_C::finalFogDensity -- the visible
                              // height-fog density (pushed via SetFogDensity). Snapped +
                              // SetFogDensity so the joiner's fog is instant, not eased up.
    float    fogAlpha;        // AweatherFogController_C::Alpha -- the rolling-fog actor's
                              // ramp intensity. THE DRIVER (thickFog = Alpha*Strength).
                              // Copied onto the client mirror actor so it renders at the
                              // host's fog level and keeps ramping in lockstep: the actor
                              // accepts the write, being a plain accumulator and not
                              // Timeline-locked. 0 when the host has no rolling-fog actor.
    float    fogStrength;     // AweatherFogController_C::Strength -- the per-spawn density
                              // scale. Snapped WITH Alpha, since Strength is randomized per
                              // fog event and Alpha alone would not reproduce the host's
                              // thickFog.
    // The wind fields. Correct for rain wind and the particle, audio and engine speed; the leaf
    // shake is windTarget below.
    float    windSpeedBg;       // AdirectionalWind_C::windSpeed_background
    float    windStrengthBg;    // AdirectionalWind_C::windStrength_background
    float    windSpeedRain;     // AdirectionalWind_C::windSpeed_rain
    float    windStrengthRain;  // AdirectionalWind_C::windStrength_rain
    // The gust input: windTarget's relative location, the leaf-shake driver the tick springs
    // intensity from. Re-rolled per peer by a random timer, so the client suppresses its own roll and
    // writes the host's. Gated by kWindValid.
    float    windTargetX;       // AdirectionalWind_C::windTarget->RelativeLocation.X
    float    windTargetY;       //                                              .Y
    float    windTargetZ;       //                                              .Z
    // The rolling fog's noise: its density is (perlin(time) + 1) / 2 * Strength, faded by Alpha, and time starts at a
    // random -1000..1000 on each peer and advances by dt / fogPhase, Alpha by dt / Duration. Without these a client's
    // fog sat at another point of the noise, thin where the host's was dense (Ghezra/Multivoid issue 55). 0 when the
    // host has no rolling-fog actor.
    float    fogTime;           // AweatherFogController_C::time
    float    fogPhase;          // AweatherFogController_C::fogphase
    float    fogDuration;       // AweatherFogController_C::duration
};
static_assert(sizeof(WeatherStatePayload) == 80, "WeatherStatePayload must be 80 bytes");
static_assert(sizeof(WeatherStatePayload) <= 256 - 20 - 8,
              "WeatherStatePayload must fit in one reliable datagram");

// One firefly emitter (FireflySpawn): the world spawn location; template, rotation and scale are
// the Blueprint's fixed values.
struct FireflySpawnPayload {
    float x;  // world spawn location (the grass hit point near the host's camera)
    float y;
    float z;
};
static_assert(sizeof(FireflySpawnPayload) == 12, "FireflySpawnPayload must be 12 bytes");

// One cosmetic emitter cue (EventCue): the registry index and the world position. cueId is on the
// wire and the registry is append-only.
struct EventCuePayload {
    uint32_t cueId;  // index into event_cue_sync's cue registry (append-only)
    float x;         // world spawn location of the cue emitter
    float y;
    float z;
};
static_assert(sizeof(EventCuePayload) == 16, "EventCuePayload must be 16 bytes");

// One pickup blip (InventoryPickup): the collector's world position at collect time, so the cue
// plays there regardless of puppet state.
struct InventoryPickupPayload {
    float x;  // the collector's world location at collect time
    float y;
    float z;
};
static_assert(sizeof(InventoryPickupPayload) == 12, "InventoryPickupPayload must be 12 bytes");

// A typed chat line (ChatMessage), text only: the speaker is the transport's sender slot, so a
// peer cannot speak as someone else. UTF-8, length-prefixed, not NUL-terminated.
struct ChatMessagePayload {
    uint16_t channel;   // the id of the channel it is written to; 0 = the sender holds no table yet, the main one
    uint8_t  len;       // bytes used in text[] (0 < len <= sizeof(text))
    char     text[203]; // the line, UTF-8
};
static_assert(sizeof(ChatMessagePayload) == 206, "ChatMessagePayload must be 206 bytes");
static_assert(sizeof(ChatMessagePayload) <= 256 - 20 - 8,
              "ChatMessagePayload must fit in one reliable datagram");

// A command line a client sends the host (CommandRequest): the text after the `/`, UTF-8, length-prefixed, not
// NUL-terminated. The sender is the transport's slot; the payload names no one.
struct CommandRequestPayload {
    uint8_t len;        // bytes used in text[] (0 < len <= sizeof(text))
    char    text[203];  // the line after the slash, UTF-8
};
static_assert(sizeof(CommandRequestPayload) == 204, "CommandRequestPayload must be 204 bytes");
static_assert(sizeof(CommandRequestPayload) <= 256 - 20 - 8,
              "CommandRequestPayload must fit in one reliable datagram");

// One reply line the host sends one client (CommandReply): UTF-8, length-prefixed, not NUL-terminated.
struct CommandReplyPayload {
    uint8_t len;        // bytes used in text[] (<= sizeof(text))
    char    text[203];  // the line, UTF-8
};
static_assert(sizeof(CommandReplyPayload) == 204, "CommandReplyPayload must be 204 bytes");
static_assert(sizeof(CommandReplyPayload) <= 256 - 20 - 8,
              "CommandReplyPayload must fit in one reliable datagram");

// What a MuteNotice says: the player is muted, a chat line of theirs was refused, the mute is lifted, or a new name of
// theirs waits for its end.
enum class MuteNoticeWhat : uint8_t { Muted = 0, LineRefused = 1, Lifted = 2, NameHeld = 3 };

// MuteNoticePayload -- the receiving player's own mute (MuteNotice). Host to one client. `secondsLeft` 0 means
// no end; the reason is UTF-8, length-prefixed, not NUL-terminated (coop/comms/mute_notice).
struct MuteNoticePayload {
    uint8_t  what;          // MuteNoticeWhat
    uint32_t secondsLeft;
    uint8_t  reasonLen;     // bytes used in reason[] (<= sizeof(reason))
    char     reason[95];
};
static_assert(sizeof(MuteNoticePayload) == 101, "MuteNoticePayload must be 101 bytes");
static_assert(sizeof(MuteNoticePayload) <= 256 - 20 - 8,
              "MuteNoticePayload must fit in one reliable datagram");

// PermissionGrantsPayload -- the receiving machine's own projected grants (PermissionGrants). Host to one
// client. `count` is the number of projected nodes the host's table holds, `bits` one bit per node in table
// order (coop/permissions/grants_core.h); a client whose own table has another count refuses the message.
struct PermissionGrantsPayload {
    uint8_t  count;
    uint32_t bits;
};
static_assert(sizeof(PermissionGrantsPayload) == 5, "PermissionGrantsPayload must be 5 bytes");

// ChatSpeakerPayload -- WHO the ChatLine that immediately follows is from
// (ChatSpeaker). Host to client only.
//
// The nick is carried rather than looked up, because a lookup answers a DIFFERENT
// question: NicknameForSlot(slot) is who is in that slot NOW, and history is about
// who said it THEN. Slots recycle, so after one departure a resident rendering a
// seeded row from its own roster and a joiner rendering the host's frozen copy would
// hold permanently different names for the same message.
//
// nickArgb is the speaker's CUSTOM colour or 0 for none -- the RECEIVER resolves the
// fallback. Sending a resolved colour instead would freeze a render-side palette onto
// the wire, and sending nothing would lose the pick.
struct ChatSpeakerPayload {
    uint16_t speakerId;   // per-burst index; the following ChatLine names it
    uint8_t  slot;        // world-entity handle -- drives the overhead bubble ONLY
    uint8_t  nickLen;     // bytes used in nick[]
    uint32_t nickArgb;    // the speaker's CUSTOM colour, 0 = none (receiver resolves)
    char     nick[80];    // UTF-8, NOT NUL-terminated (coop::text::kNickMaxBytes)
};
static_assert(sizeof(ChatSpeakerPayload) == 88, "ChatSpeakerPayload must be 88 bytes");
static_assert(sizeof(ChatSpeakerPayload) <= 256 - 20 - 8,
              "ChatSpeakerPayload must fit in one reliable datagram");

// One host-authored chat line (ChatLine); see the kind for why chat is host-authored.
struct ChatLinePayload {
    uint32_t lineSeq;     // host-monotone; THE total order. 0 only with the Unrecorded flag
    uint16_t speakerId;   // names the ChatSpeaker that preceded this row
    uint16_t channel;     // the id of the channel it was written to (ChatChannels)
    uint8_t  flags;       // kChatLineFlagSeed, kChatLineFlagUnrecorded; any other bit refuses the line
    uint8_t  len;         // bytes used in text[]
    char     text[203];   // the message, UTF-8
};
static_assert(sizeof(ChatLinePayload) == 213, "ChatLinePayload must be 213 bytes");
static_assert(sizeof(ChatLinePayload) <= 256 - 20 - 8,
              "ChatLinePayload must fit in one reliable datagram");

inline constexpr uint8_t kChatLineFlagSeed = 0x01;        // part of a JOIN SEED -> lands retained, never live
inline constexpr uint8_t kChatLineFlagUnrecorded = 0x02;  // a nearby line: no number, in no record

// ChatAnswerPayload (ChatAnswer). `metres` is the channel's reach for NobodyNear, 1..1000, and 0 for ChannelGone.
enum class ChatAnswerReason : uint8_t { ChannelGone = 1, NobodyNear = 2 };
struct ChatAnswerPayload {
    uint8_t  reason;  // ChatAnswerReason
    uint16_t metres;
};
static_assert(sizeof(ChatAnswerPayload) == 3, "ChatAnswerPayload must be 3 bytes");
static_assert(sizeof(ChatAnswerPayload) <= 256 - 20 - 8,
              "ChatAnswerPayload must fit in one reliable datagram");

// One channel of the chat's table as it travels (ChatChannelsPayload). The name is the host's own, UTF-8 and zero-padded;
// a row with a word has none. coop/comms/chat_table packs it and judges it at the receipt.
struct ChatChannelRow {
    uint16_t id;        // what a line names; never 0 in a used row
    uint16_t metres;    // who hears, 0 = everyone
    char     sign;      // what stands before a line to pick the channel, 0 = none
    uint8_t  flags;     // kChatChannelTab, kChatChannelOverhead
    uint8_t  word;      // coop::chat_channels::Word
    char     name[30];
};
static_assert(sizeof(ChatChannelRow) == 37, "ChatChannelRow must be 37 bytes");

inline constexpr uint8_t kChatChannelTab = 0x01;
inline constexpr uint8_t kChatChannelOverhead = 0x02;

// The host's channel table whole, host to client only: `count` rows used, the rest zero.
struct ChatChannelsPayload {
    uint8_t        count;
    ChatChannelRow rows[6];
};
static_assert(sizeof(ChatChannelsPayload) == 223, "ChatChannelsPayload must be 223 bytes");
static_assert(sizeof(ChatChannelsPayload) <= 256 - 20 - 8,
              "ChatChannelsPayload must fit in one reliable datagram");

// One turbine's driver state (TurbineState): the six inputs of the turbine's own spring and
// integrator; the receiver writes them raw and the turbine's tick does the rest.
struct TurbineStatePayload {
    WireKey key;            // 32 -- "t_<qx>_<qy>_<qz>" quantized world position
    float   headRotation;   // the facing (world yaw deg; spring output)
    float   targetRot;      // spring target
    float   rot;            // servo integrator (unbounded deg, raw)
    float   alphaBlades;    // blade spin phase (deg accumulator)
    float   bladesMomentum; // blade spring output (spin rate)
    float   mult;           // per-instance BeginPlay rand(0.9,1.0) rate skew
};
static_assert(sizeof(TurbineStatePayload) == 56, "TurbineStatePayload must be 56 bytes");

// A woodchipper's state (WoodchipperState: op 0 fuel and active), or a client's pour (op 1) or
// press (op 2) (WoodchipperIntent).
inline constexpr uint8_t kWoodchipperOpState = 0, kWoodchipperOpPour = 1, kWoodchipperOpSetActive = 2;
struct WoodchipperPayload {
    WireKey key;       // 32 -- the chipper's key
    float   fuel;      // 4 -- its fuel (0..100); a pour's gain
    uint8_t active;    // 1 -- on; the state a press wanted
    uint8_t op;        // 1 -- kWoodchipperOp*
    uint8_t _pad[2];   // 2 -- zero
};
static_assert(sizeof(WoodchipperPayload) == 40, "WoodchipperPayload must be 40 bytes");

// An ATV's host state (AtvHostState), or a client's request (AtvRequest). One payload, told apart by `op`: a request's
// is 1..7, a state's 16 or 17. The syncer's horn is neither: it is a bit of AtvState's stateBits (kAtvHorn).
namespace atv_host_op {
// AtvRequest (client -> host): the acts of a player's item on an ATV -- a refuel, a repair, a module fitted or taken off, a
// battery fitted (`amount` the held battery's charge) or unscrewed -- and a copy's ask for the host's state (kSync: sent
// when a copy is adopted holding none; the host answers with its state and applies nothing).
inline constexpr uint8_t kRefuel = 1, kRepair = 2, kFit = 3, kTakeoff = 4, kBatteryIn = 5, kSync = 6, kBatteryOut = 7;
// AtvHostState (host -> clients): the host copy's vitals, and the answer to a request.
inline constexpr uint8_t kState = 16, kAnswer = 17;
}  // namespace atv_host_op
// An answer's verdict, carried in `module`: 0 is a request the host applied, the rest refused it. kDuplicate is a module
// the ATV already holds; kFull a tank or health that is already full. `kGone` carries no state.
namespace atv_host_reason {
inline constexpr uint8_t kOk = 0, kNotReady = 1, kGone = 2, kReach = 3, kNoItem = 4, kRate = 5, kDuplicate = 6,
                         kNotHeld = 7, kNotSyncer = 8, kMalformed = 9, kFull = 10;
}  // namespace atv_host_reason
// `flags`: the host copy's empty and broken marks (a state, an answer);
// kAtvHostNoState, on an answer that carries no state (the fuel, health, marks and modules are zero and mean nothing);
// kAtvHostBattery, the battery field read on the host's copy (without it a receiver leaves its copy's battery alone).
inline constexpr uint8_t kAtvHostEmpty = 0x08, kAtvHostBroken = 0x10, kAtvHostNoState = 0x20, kAtvHostBattery = 0x40;
struct AtvHostPayload {
    WireKey  key;          // 32 -- the ATV's Key
    float    fuel;         // 4 -- the host copy's fuel (a state, an answer)
    float    health;       // 4 -- the host copy's health (a state, an answer)
    float    amount;       // 4 -- a refuel's gain (request)
    uint32_t reqId;        // 4 -- a request's id, per client, from 1; an answer echoes it
    uint32_t stateSeq;     // 4 -- the state's sequence, per ATV, the host's (a state, an answer)
    uint8_t  op;           // 1 -- atv_host_op
    uint8_t  flags;        // 1 -- kAtvHost*
    uint8_t  module;       // 1 -- a fitted or taken-off module's value (request); an answer's atv_host_reason
    uint8_t  moduleCount;  // 1 -- how many of `modules` are fitted (a state, an answer)
    uint8_t  modules[16];  // 16 -- the host copy's fitted module values, in the ATV's order (a state, an answer)
    float    battery;      // 4 -- the host copy's battery charge, -1 with none fitted (a state, an answer)
};
static_assert(sizeof(AtvHostPayload) == 76, "AtvHostPayload must be 76 bytes");

// The edge a PropConvert re-skins.
namespace propconvert_kind {
inline constexpr uint8_t kToClump = 0;  // pile-A -> clump (grab): spawn a kinematic clump, drive by pose
inline constexpr uint8_t kToPile  = 1;  // clump -> pile-B (land): spawn a settled, grabbable pile
}  // namespace propconvert_kind

// A trash re-skin (PropConvert): both peers own the same entity bound to the shared host-minted
// eid, and the morph re-skins it across pile, clump and pile; oldEid == newEid on every edge, so
// the receiver re-points its single rendering instead of creating a second entity. The host alone
// emits it, from its trash channel; a client's copy is refused at the host's receive edge
// (client_authorship.h).
struct PropConvertPayload {
    uint32_t      oldEid;                 // == E (the bound pile/clump being re-skinned)
    uint32_t      newEid;                 // == E (SAME id on the bind model; identity is preserved)
    WireClassName pileClass;              // ToPile: the chipPile leaf class; ToClump: the clump leaf class
    float locX, locY, locZ;               // resting/grab transform of the new rendering
    float rotPitch, rotYaw, rotRoll;
    float scaleX, scaleY, scaleZ;         // the host's real scale of the new form (a clump and a pile differ), applied on
                                          // every convert
    uint8_t chipType;                     // the trash variant (carried across both edges)
    uint8_t kind;                         // propconvert_kind: kToClump (grab) or kToPile (land)
    uint8_t ctx;                          // the host's per-eid generation, bumped on every trash transition; a later pose or
                                          // convert with an older ctx is dropped
    WirePileLook look;                    // kToPile: the landed pile's visible mesh; absent (sclX 0) on kToClump
};
static_assert(sizeof(PropConvertPayload) == 123, "PropConvertPayload must be 123 bytes");

// A grab intent (GrabIntent): the eid of the mirrored pile the client wants; intent only, no state.
struct GrabIntentPayload {
    uint32_t eid;        // the trash entity eid the client requests to grab
    uint16_t reqId;      // the sender's request counter; a GrabRefused echoes it, so an answer to an
                         // earlier request for the same eid cannot end a later one
    uint8_t  _pad[2];    // 8-byte alignment; zero
};
static_assert(sizeof(GrabIntentPayload) == 8, "GrabIntentPayload must be 8 bytes");
static_assert(sizeof(GrabIntentPayload) <= 256 - 20 - 8, "GrabIntentPayload must fit one datagram");

// A pack intent (PackTrashIntent): the element the client bagged and what it bagged it with. The
// kinds are the sender's reading of its own target and tool, and the host re-tests both against the
// actor its own registry resolves, so they are a cross-check rather than an authority.
struct PackTrashIntentPayload {
    uint32_t eid;          // the pile or clump the client used the bag on
    uint8_t  targetKind;   // 0 = pile, 1 = clump
    uint8_t  toolKind;     // 0 = folded bag, 1 = bag roll
    uint8_t  _pad[2];      // 8-byte alignment; bytes beyond the kinds zero
};
static_assert(sizeof(PackTrashIntentPayload) == 8, "PackTrashIntentPayload must be 8 bytes");
static_assert(sizeof(PackTrashIntentPayload) <= 256 - 20 - 8,
              "PackTrashIntentPayload must fit one datagram");

// The upgrade levels (UpgradeLevels), host to all: the whole struct, absolute. The ORDER is
// ue_wrap::upgrades' table order, fixed in that file precisely so this payload does not depend on
// the cooked declaration order of a BP struct. Sent whole rather than as a changed index: it is
// 72 bytes on a change-polled lane, and a whole-struct write cannot leave a peer holding half of
// one purchase.
struct UpgradeLevelsPayload {
    int32_t level[18];   // ue_wrap::upgrades::kLevelCount
};
static_assert(sizeof(UpgradeLevelsPayload) == 72, "UpgradeLevelsPayload must be 72 bytes");
static_assert(sizeof(UpgradeLevelsPayload) <= 256 - 20 - 8,
              "UpgradeLevelsPayload must fit one datagram");
// An upgrade purchase (UpgradeIntent): which panel row, and which of its two buttons. The index is
// the row's own `index` field, the only name the row has -- the widget is designer-placed in
// ui_laptop and carries no key or element id -- and the host tests it against its own table, so an
// index naming no row of that kind is refused rather than trusted.
namespace upgrade_intent {
inline constexpr uint8_t kBuy = 0, kSell = 1, kModuleBuy = 2, kModuleSell = 3;
}  // namespace upgrade_intent

struct UpgradeIntentPayload {
    uint8_t panelIndex;  // the row's `index`: a level row's, or a module row's for those two values of `dir`
    uint8_t dir;         // upgrade_intent
    uint8_t _pad[6];     // 8-byte alignment; bytes beyond the two zero
};
static_assert(sizeof(UpgradeIntentPayload) == 8, "UpgradeIntentPayload must be 8 bytes");
static_assert(sizeof(UpgradeIntentPayload) <= 256 - 20 - 8,
              "UpgradeIntentPayload must fit one datagram");

// Why the host refused a grab intent (GrabRefused). For reasons 1 to 8 the client's handling is
// one -- the request is over -- and the reason is there for the log a player sends us. Reason 9
// answers no request: the host ended a carry the client already had.
enum class GrabRefusedReason : uint8_t {
    AlreadyHeld  = 1,   // the pile's carry latch is open: somebody holds it
    SlotBusy     = 2,   // the sender already holds another clump
    PuppetGone   = 3,   // the sender's puppet is not live on the host, or has fallen: no hand to hold with
    OutOfReach   = 4,   // the pile is real and the sender is not near it
    Unresolvable = 5,   // the eid names nothing on the host
    NotAPile     = 6,   // the eid names a live actor that is not a chip pile
    NoVerb       = 7,   // the game's grab verb did not resolve
    NoClump      = 8,   // the grab verb ran and left no clump in the puppet's hand
    HoldEnded    = 9,   // not an answer to a request (reqId 0): the host ended the sender's carry --
                        // its hand or a broom took the clump, or the sender's puppet fell
};
struct GrabRefusedPayload {
    uint32_t eid;        // 4 -- the eid the refused GrabIntent named
    uint8_t  reason;     // 1 -- GrabRefusedReason
    uint8_t  _pad;       // 1
    uint16_t reqId;      // 2 -- the refused GrabIntent's reqId
};
static_assert(sizeof(GrabRefusedPayload) == 8, "GrabRefusedPayload must be 8 bytes");

// A drone intent (DroneFlyIntent): the press itself. For the console's two faces it carries which face, the sender's
// reading of its own cursor, the only machine that has one; the console carries no identity to name (see the kind's
// comment), so the host resolves the console the sender stands at and re-tests the lid there. The third verb is the drone
// menu's "take the sack off", which no console is asked about: the host judges the sender's reach to the drone itself.
namespace drone_verb {
constexpr uint8_t kCall = 0;        // the keyboard's call/send
constexpr uint8_t kLeaveTimer = 1;  // the leave timer face, a toggle on the host
constexpr uint8_t kDropSack = 2;    // the drone's sack, taken off
constexpr uint8_t kMax = kDropSack;
}  // namespace drone_verb
struct DroneFlyIntentPayload {
    uint8_t verb;        // 1 -- drone_verb::k*
    uint8_t _pad[7];     // 8-byte alignment; zero
};
static_assert(sizeof(DroneFlyIntentPayload) == 8, "DroneFlyIntentPayload must be 8 bytes");
static_assert(sizeof(DroneFlyIntentPayload) <= 256 - 20 - 8,
              "DroneFlyIntentPayload must fit one datagram");

// A drive eraser press (EraserPressIntent). Client to host, event 0: the drive the presser saw seated, by eid; the
// eraser itself is level-placed, one per world, so the host resolves its own and tests the sender's reach to it. Host
// to clients, event 1-5 (ue_wrap::drive_eraser::Show): what the host's eraser did, for each client's eraser to show.
struct EraserPressIntentPayload {
    uint32_t driveEid;   // the drive in the presser's eraser slot (event 0), or the refused press's drive (event 5)
    uint8_t  event;      // 0 = a client's press; 1 click, 2 start, 3 done, 4 deny, 5 refused
    uint8_t  _pad[3];    // 8-byte alignment; zero
};
static_assert(sizeof(EraserPressIntentPayload) == 8, "EraserPressIntentPayload must be 8 bytes");

// A throw intent (ThrowIntent). mode kRelease: the native drop; the host derives the launch from
// the puppet's smoothed hand motion. mode kHardThrow: the native camera-directed throw; the client
// sends its camera-forward unit vector and the host applies the game's formula with the real mass
// and the puppet's velocity. The clump re-piles itself on landing either way.
namespace throw_mode { constexpr uint8_t kRelease = 0; constexpr uint8_t kHardThrow = 1; }
struct ThrowIntentPayload {
    uint32_t eid;        // what the client requests to throw, a trash entity or an Erie's drag (must be the one it holds)
    uint8_t  mode;       // throw_mode::kRelease (E) | kHardThrow (LMB)
    uint8_t  _pad[3];    // align dir to 4; bytes zero
    float    dirX, dirY, dirZ;  // kHardThrow ONLY: client camera-forward unit vector at the press (zero for kRelease)
};
static_assert(sizeof(ThrowIntentPayload) == 20, "ThrowIntentPayload must be 20 bytes (eid+mode+pad+dir)");
static_assert(sizeof(ThrowIntentPayload) <= 256 - 20 - 8, "ThrowIntentPayload must fit one datagram");

// PileResyncRequest has no body; the sender slot says whom to re-stream to. No handler exists yet.
struct PileResyncRequestPayload {
    uint8_t _pad[8];     // no payload body; kept 8 bytes for a uniform minimum datagram
};
static_assert(sizeof(PileResyncRequestPayload) == 8, "PileResyncRequestPayload must be 8 bytes");

// A position correction (PropSnapPos): the eid and the host's current transform, and for a prop its
// physics flags there; the client snaps its bound native at the quiescence sweep and converges the
// prop's frozen and sleep to the host's. Identity is preserved; idempotent. It carries the host's
// drive context for the prop, and the client drops one older than a drive END still on its copy; a
// keyed prop a hand held after its correction went out gets a follow-up after the release.
struct PropSnapPosPayload {
    uint32_t eid;                       // the save-authoritative pile eid to reposition
    float    locX, locY, locZ;          // host's CURRENT authoritative world position (cm)
    float    rotPitch, rotYaw, rotRoll; // host's CURRENT authoritative rotation (deg)
    uint8_t  physFlags;                 // propspawn_flags on the host; meaningful for an Aprop_C only
    // The host's drive context for the eid when this was read (prop_drive_host): the claim
    // generation (0 = never driven this session) and 1 while that generation's drive is open, 0 once
    // its end edge went out. The client drops a correction older than a drive end it applied.
    uint8_t  driveGen;
    uint8_t  driveOpen;
    uint8_t  _pad;
};
static_assert(sizeof(PropSnapPosPayload) == 32, "PropSnapPosPayload must be 32 bytes (eid + loc + rot + flags)");
static_assert(sizeof(PropSnapPosPayload) <= 256 - 20 - 8, "PropSnapPosPayload must fit one datagram");

// The world clock (ClockPose): the cycle's two accumulators and the day number. The client's cycle
// rebuilds the hour and minute from `day` itself, and its time scale is its own (0).
struct TimeSyncPayload {
    float totalTime;   // the absolute elapsed clock, never wrapped
    float day;         // the within-day accumulator the sun and the midnight threshold both read
    int32_t dayZ;      // the day number, saveSlot.savedtime.Z
};
static_assert(sizeof(TimeSyncPayload) == 12, "TimeSyncPayload must be 12 bytes");

// The clock stream datagram (MsgType::ClockPose), newest wins. It is the clock's one channel: it
// flows from the connect, so a joiner's first sample once its world exists is its late-join answer.
struct ClockPosePacket {
    PacketHeader    header;  // 20
    TimeSyncPayload clock;   // 12
};
static_assert(sizeof(ClockPosePacket) == 32, "ClockPosePacket must be 32 bytes");

// The desk simulation's outputs (MsgType::DeskSimPose), host-owned and streamed newest-wins; the
// client overwrites its own. The crossing count and canDL carry the host's edges in order with the
// outputs (coop/interactables/desk_sim_sync).
struct DeskSimSnapshot {
    float decoded;    // 4 -- DL_SignalDownloadDLData.decoded (progress)
    float resDetec;   // 4 -- DL_resDetecPercent (needle)
    float rate;       // 4 -- DL_downloading (0 = idle)
    float frData;     // 4 -- DL_frData (freq-match)
    float poData;     // 4 -- DL_poData (polarity-match)
    float frOffset;   // 4 -- DL_FrFilterOffset (knob position)
    float poOffset;   // 4 -- DL_poFilterOffset
    uint32_t crossings;    // 4 -- the host's needle crossings since its session began
    uint8_t  canDL;        // 1 -- canSaveSignal's latch on the host
    uint8_t  _pad[3];      // 3 -- zeroed
    uint64_t downloadKey;  // 8 -- the caught signal's identity at the latest crossing (desk_sim_sync), 0 for none
};
static_assert(sizeof(DeskSimSnapshot) == 44, "DeskSimSnapshot must be 44 bytes");

struct DeskSimPosePacket {
    PacketHeader   header;  // 20
    DeskSimSnapshot sim;    // 44
};
static_assert(sizeof(DeskSimPosePacket) == 64, "DeskSimPosePacket must be 64 bytes");

// One desk input delta (DeskInput): exactly one field per message; the receiver applies it through
// the field's native side-effect path and primes its own poll baseline.
enum class DeskInputField : uint8_t {
    FrFilterSpeed = 0,   // float   DL_FrFilterSpeed
    PoFilterSpeed = 1,   // float   DL_poFilterSpeed
    FrFilterActive = 2,  // bool    DL_activeFrFilter
    PoFilterActive = 3,  // bool    DL_activePoFilter
    PolarityDir = 4,     // int32   DL_PolarityDir
    PlayVolume = 5,      // int32   play_volume (+ live signalSound.SetVolumeMultiplier)
    PlaySelectIndex = 6, // int32   play_selectIndex
    CompMaxLevel = 7,    // int32   comp_maxLevel
    CoordIsPing = 12,    // bool    coord_isPing edge notification (rising = the presser's ENTER); receivers
                         //         never write it, it is the ping machine's run flag; bookkeeping only
    CooldownCharge = 13, // float   coord_cooldown -- UPWARD jumps only (a press charge; decay is
                         //         per-peer local and never rides the wire)
    RemapMin = 14,       // float   remapValue.X, the signal view's lower bound (+ updRemap)
    RemapMax = 15,       // float   remapValue.Y, its upper bound (+ updRemap)
    VisualizerMode = 16, // bool    visualizerMode, graph or spectrogram (+ setCanvas, endCanvas)
    FrFilterOffset = 17, // float   DL_FrFilterOffset, where a peer's own turn of the frequency dial stopped
                         //         (desk_input_sync's dial handoff); the host clamps it to 0..1000 and its sim
                         //         stream carries it on
    PoFilterOffset = 18, // float   DL_poFilterOffset, the same for the polarity dial (wrapped into 0..360)
    DialHolder = 19,     // HOST->ALL: intVal = the dial (0 frequency, 1 polarity) | the holder's slot << 8, boolVal = held;
                         //         one player turns a dial at a time, and a client takes this from the host alone
    Count = 20,
};

struct DeskInputPayload {
    uint8_t field;     // 1 -- DeskInputField
    uint8_t boolVal;   // 1 -- for bool fields (0/1)
    uint8_t _pad[2];   // 2
    float   floatVal;  // 4 -- for float fields
    int32_t intVal;    // 4 -- for int fields
};
static_assert(sizeof(DeskInputPayload) == 12, "DeskInputPayload must be 12 bytes");

// The quick-scan notification (DeskScanEvent): the observed charge, for the log line; mirrors
// replay the visual, the beep rides DeskSndFx.
struct DeskScanEventPayload {
    float observedCooldown;  // 4 -- the presser's post-charge cooldown (diagnostic)
};
static_assert(sizeof(DeskScanEventPayload) == 4, "DeskScanEventPayload must be 4 bytes");

// ---- The desk audio-effect forward (DeskSndFx) ----
//
// The component index is a compile-time wire contract, never discovery order: both peers map the
// index to the same property name on the desk screen class through the static table in
// ue_wrap/desk/desk_audio.cpp. The order below is frozen.
enum class DeskSndComp : uint8_t {
    KeyPress    = 0,  // audio_coordKeyPress    -- one-shot, every accepted key down/up
    CoordFail   = 1,  // audio_coordFail        -- one-shot, broken-radar fail
    ButtonSound = 2,  // audio_coordButtonSound -- one-shot channel (playButtonSound: SetSound+Play)
    PingSound   = 3,  // audio_coord_pingSound  -- one-shot channel (playPingSound: SetSound+Play)
    CorrdsLoop  = 4,  // corrds_loop            -- LOOP: cursor movement (spaceRenderer edge-guard)
    PingLoop    = 5,  // audio_coord_pingLoop   -- LOOP: the ping FSM loop
    Deny        = 6,  // deny                   -- one-shot its Activate fires: the refiner refusing a start,
                      //                           a stop or an upload
    Count       = 7,
};
inline constexpr int kDeskSndFirstLoop = 4;  // comps 4 and 5 are the loops (state, join-re-asserted)
inline constexpr int kDeskSndLoops = 2;

enum class DeskSndOp : uint8_t {
    Play    = 0,  // one-shot: mirror replays SetSound(cue)+Play(0) on the comp
    LoopOn  = 1,  // mirror replays SetActive(true, true)  (all native ON sites reset)
    LoopOff = 2,  // mirror replays SetActive(false, false) (bReset ignored on deactivate)
    Pulse   = 3,  // one-shot: mirror replays Activate(true), the component's own sound
};

inline constexpr int kDeskSndCueCap = 40;  // longest measured cue name = 35 chars
                                           // (newdesk_panelCoord_pingChangeCursor) + NUL + slack

struct DeskSndFxPayload {
    uint8_t op;                  // 1 -- DeskSndOp
    uint8_t comp;                // 1 -- DeskSndComp
    uint8_t cueLen;              // 1 -- strlen(cue); 0 for loop ops
    uint8_t _pad;                // 1
    char    cue[kDeskSndCueCap]; // 40 -- ASCII cue object short name, NUL-padded
};
static_assert(sizeof(DeskSndFxPayload) == 44, "DeskSndFxPayload must be 44 bytes");

// One deck playback edge (PlayDeckEvent).
struct PlayDeckEventPayload {
    uint8_t  op;           // 1 -- 0=play 1=stop
    uint8_t  _pad[3];      // 3
    int32_t  selectIndex;  // 4 -- play: the presser's validated play_selectIndex; stop: -1
    uint32_t gen;          // 4 -- play: the minted playback generation; stop: the gen it ends
    uint32_t _pad2;        // 4
    uint64_t row;          // 8 -- play: the signal's content hash (coop/interactables/signal_wire), 0 = unreadable; stop: 0
};
static_assert(sizeof(PlayDeckEventPayload) == 24, "PlayDeckEventPayload must be 24 bytes");

// The modules lane (PhysModsState): the desk's slots and its radar panel's.
enum class ModulesOp : uint8_t { PlugAsk = 0, UnplugAsk = 1, Canonical = 2, Answer = 3 };

// The host's verdict on an ask. Gone and Filled say nothing to the player beyond the slot now seen.
enum class ModuleReason : uint8_t { Ok = 0, Gone, Filled, OutOfReach, Held, Busy, Rate };

struct PhysModsStatePayload {
    uint8_t op;         // 1 -- ModulesOp
    uint8_t slot;       // 1 -- asks and answers: the slot, the desk's 0..11 then its radar's 12..15; canonical: 0
    uint8_t byte;       // 1 -- UnplugAsk: the module byte; Answer: the asked op; Canonical: 1 for a change (heard)
    uint8_t reason;     // 1 -- Answer: ModuleReason
    uint32_t eid;       // 4 -- PlugAsk: the module prop; Answer: that prop, or the module an unplug made (0 none)
    uint8_t bytes[16];  // 16 -- Canonical: the slots' module bytes; else zero
};
static_assert(sizeof(PhysModsStatePayload) == 24, "PhysModsStatePayload must be 24 bytes");

// The steps of an oven's repair before its wiring (OvenProgressState): the oven by key, and a mask with
// bits 0..3 for the top-left, top-right, bottom-left and bottom-right screws out and bit 4 for the lid off.
struct OvenProgressStatePayload {
    WireKey key;      // 32 -- the oven's key
    uint8_t mask;     // 1  -- the steps done
    uint8_t _pad[3];  // 3  -- zero
};
static_assert(sizeof(OvenProgressStatePayload) == 36, "OvenProgressStatePayload must be 36 bytes");

// One drive-slot state line (DriveSlotState). role: 0 the desk play slot, 1 the desk comp slot,
// 2 the eraser slot. occupied 1 names the slotted drive; 0 means empty, with driveEid the last
// occupant for the latch completion.
struct DriveSlotStatePayload {
    uint8_t  role;       // 1 -- ue_wrap::drive_chain::kRole*
    uint8_t  occupied;   // 1
    uint16_t censusIdx;  // 2 -- eraser census index (0 today)
    uint32_t driveEid;   // 4
};
static_assert(sizeof(DriveSlotStatePayload) == 8, "DriveSlotStatePayload must be 8 bytes");

// The RackState blob head, followed by the row payload.
struct RackStateHead {
    uint32_t rackEid;  // 4
    uint8_t  op;       // 1 -- 0=set{idx,row} 1=take{idx} 2=deny{idx, orig op in _pad0}
                       //      3=canonical{16 x (u8 has + row)}
    uint8_t  idx;      // 1
    uint8_t  _pad0;    // 1 -- op 2: the denied ORIGINAL op
    uint8_t  _pad1;    // 1
};
static_assert(sizeof(RackStateHead) == 8, "RackStateHead must be 8 bytes");

// The dish pose stream (MsgType::DishPose): movers-only rows at 4 Hz while any dish slews, then
// full sweeps as a settle tail. Angles are relative: the yaw of the Z axis and the roll of the Y
// axis, the native loop's own channels. One applier with the DishSnapshot join row.
inline constexpr int32_t kMaxDishes = 24;

// Angles ride as unsigned centidegrees normalized to [0, 36000) -- 0.01 deg
// resolution against the loop's own 1.0 deg arrival tolerance. Keeps the full-24
// packets inside kMaxPacketBytes / kMaxReliablePayload.
inline uint16_t QuantDeg(float deg) {
    if (!(deg > -1.0e6f && deg < 1.0e6f)) return 0;  // NaN/inf/absurd -> 0 (UB-safe int cast)
    float n = deg - 360.f * static_cast<float>(static_cast<int>(deg / 360.f));
    if (n < 0.f) n += 360.f;
    if (n >= 360.f) n = 0.f;  // float edge: -1e-5 + 360 rounds to 36000
    return static_cast<uint16_t>(n * 100.f + 0.5f);
}
inline float DequantDeg(uint16_t q) { return static_cast<float>(q) * 0.01f; }

struct DishPoseRow {
    uint8_t  index;      // 1 -- gamemode.dishs index
    uint8_t  isMoving;   // 1
    uint16_t yawCdeg;    // 2 -- axis_Z.RelativeRotation.Yaw, centidegrees
    uint16_t rollCdeg;   // 2 -- axis_Y.RelativeRotation.Roll, centidegrees
};
static_assert(sizeof(DishPoseRow) == 6, "DishPoseRow must be 6 bytes");

struct DishPoseBody {
    uint8_t     count;             // 1 -- used rows
    uint8_t     _pad[3];           // 3
    DishPoseRow rows[kMaxDishes];  // 144
};
static_assert(sizeof(DishPoseBody) == 148, "DishPoseBody must be 148 bytes");

struct DishPosePacket {
    PacketHeader header;  // 20
    DishPoseBody body;    // 148
};
static_assert(sizeof(DishPosePacket) == 168, "DishPosePacket must be 168 bytes");

// The download's arm or reset (DishArm), host-authored: armed 1, the arm, with the decoded value and
// the host's polarity; 0, the reset (the gamemode's deleteActiveSignal), with the polarity its init rolled.
struct DishArmPayload {
    uint8_t armed;      // 1
    uint8_t _pad[3];    // 3
    float   decoded;    // 4 -- arm-time initializer only (the 10 Hz sim stream is
                        //      the standing authority; staleness heals <=100 ms)
    int32_t polarity;   // 4 -- host-rolled
};
static_assert(sizeof(DishArmPayload) == 12, "DishArmPayload must be 12 bytes");

// The joiner's dish seed (DishSnapshot). The precision has a seed of its own (DishCalib).
struct DishSnapshotRow {
    uint16_t yawCdeg;      // 2
    uint16_t rollCdeg;     // 2
    uint8_t  isMoving;     // 1
    uint8_t  activeDish;   // 1 -- gamemode.activeDishes[i]
};
static_assert(sizeof(DishSnapshotRow) == 6, "DishSnapshotRow must be 6 bytes");

struct DishSnapshotPayload {
    uint8_t         count;             // 1 -- used rows (dish i = rows[i])
    uint8_t         _pad[3];           // 3
    DishSnapshotRow rows[kMaxDishes];  // 144
};
static_assert(sizeof(DishSnapshotPayload) == 148, "DishSnapshotPayload must be 148 bytes");
static_assert(sizeof(DishSnapshotPayload) <= 256 - 20 - 8,
              "DishSnapshotPayload must fit in one reliable datagram");

// The precision of the dishes named (DishCalib from the host, DishCalibIntent from a client), each
// the dish's value itself: the toolgun's calibration tool writes any float, not only 0..1.
struct DishCalibEntry {
    uint8_t index;       // 1 -- gamemode.dishs index
    uint8_t _pad[3];     // 3
    float   value;       // 4
};
static_assert(sizeof(DishCalibEntry) == 8, "DishCalibEntry must be 8 bytes");

struct DishCalibPayload {
    uint8_t        count;               // 1
    uint8_t        _pad[3];             // 3
    DishCalibEntry entries[kMaxDishes]; // 192
};
static_assert(sizeof(DishCalibPayload) == 196, "DishCalibPayload must be 196 bytes");
static_assert(sizeof(DishCalibPayload) <= 256 - 20 - 8,
              "DishCalibPayload must fit in one reliable datagram");

// --- The tape caddy and the daily task ---

// One reel slot edge (ReelSlot): reel 0 big, 1 small; op 0 insert (progress valid), 1 eject.
struct ReelSlotPayload {
    float   progress;   // 4 -- INSERT: the value entering the unit (0..100); EJECT: last value
    uint8_t reel;       // 1 -- 0 = the big reel, 1 = the small reel
    uint8_t op;         // 1 -- 0 = INSERT (-1 -> P), 1 = EJECT (P -> -1)
    uint8_t _pad[2];    // 2
};
static_assert(sizeof(ReelSlotPayload) == 8, "ReelSlotPayload must be 8 bytes");

// The reel corrector (MsgType::ReelPose): newest wins by header seq. A channel value of -1 means an
// empty slot and is never applied; slot transitions belong to ReelSlot alone.
struct ReelPosePayload {
    float reelBig;   // 4
    float reelSmall; // 4
};
static_assert(sizeof(ReelPosePayload) == 8, "ReelPosePayload must be 8 bytes");

// The ReelPose datagram (header seq = the newest-wins guard).
struct ReelPosePacket {
    PacketHeader    header;  // 20
    ReelPosePayload body;    // 8
};
static_assert(sizeof(ReelPosePacket) == 28, "ReelPosePacket must be 28 bytes");

// TaskNewStatePayload (ReliableKind::TaskNewState=103) -- the HOST's saveSlot.taskNew mirror.
// Serialized field-by-field (the struct holds three engine TArrays -- never byte-copied). Counts
// are clamped AT SEND with a WARN (never silent); the receiver rejects counts over the caps.
// sigRequired/sigCompleted are indexed by process LEVEL (fixed MakeArray + Array_Set(processLvl));
// requiredDishes holds dish INDICES (Shuffle(gamemode.dishs) subset). i16 everywhere: measured
// values are tiny (counts < 100, indices < 24); caps carry headroom over the measured bounds.
inline constexpr uint8_t kTaskSigCap  = 24;  // measured: fixed MakeArray literal (<= enum-ish small)
inline constexpr uint8_t kTaskDishCap = 32;  // measured: <= gamemode.dishs.Num = 24 on the base map
struct TaskNewStatePayload {
    uint8_t active;                       // 1 -- taskNew.active
    uint8_t sigRequiredCount;             // 1
    uint8_t sigCompletedCount;            // 1
    uint8_t requiredDishesCount;          // 1
    int32_t rewardSig;                    // 4
    int32_t rewardSat;                    // 4
    float   reelBig;                      // 4 -- taskNew.reel_big (best-SENT; not the accruing pair)
    float   reelSmall;                    // 4 -- taskNew.reel_small
    int16_t sigRequired[kTaskSigCap];     // 48
    int16_t sigCompleted[kTaskSigCap];    // 48
    int16_t requiredDishes[kTaskDishCap]; // 64
};
static_assert(sizeof(TaskNewStatePayload) == 180, "TaskNewStatePayload must be 180 bytes");
static_assert(sizeof(TaskNewStatePayload) <= 256 - 20 - 8,
              "TaskNewStatePayload must fit in one reliable datagram");

// The night sky (SkyState): the star dome's world rotation (its random initial yaw plus spin), the
// moon phase, the eye and the earth teleport's black hole; the client writes the first two, runs the sky's setEye
// for the eye and its skyVisibility for the black hole.
struct SkyStatePayload {
    float skyPitch;    // sky mesh WORLD rotation (FRotator) -- pitch
    float skyYaw;      //   yaw  (the dominant value: random initial offset + accumulated spin)
    float skyRoll;     //   roll
    float moonPhase;   // Anewsky_C::moonPhase_mirror (= UsaveSlot_C::moonPhase)
    uint8_t eye;       // Anewsky_C::eye, the noon roll's setEye (the moon's texture swapped for an eye's)
    uint8_t blackHole; // Anewsky_C::skyHidden, the earth teleport's flip (the sky hidden, the black hole shown)
    uint8_t pad[2];
};
static_assert(sizeof(SkyStatePayload) == 20, "SkyStatePayload must be 20 bytes");

namespace weather_flags {
inline constexpr uint8_t kIsRaining       = 0x01;
inline constexpr uint8_t kIsSnow          = 0x02;
inline constexpr uint8_t kEnableRain      = 0x04;
inline constexpr uint8_t kEnableFog       = 0x08;
inline constexpr uint8_t kEnableSuperfog  = 0x10;
inline constexpr uint8_t kEnableSunlight  = 0x20;
inline constexpr uint8_t kEnableMoonlight = 0x40;
inline constexpr uint8_t kPermanentRain   = 0x80;
}  // namespace weather_flags

// Fog active-state bits (WeatherStatePayload::flags2), distinct from the config bits in flags:
// fog is rendered by event actors, so the host stamps their presence and the client asserts it.
namespace fog_flags2 {
inline constexpr uint8_t kFogActive      = 0x01;  // host has a live rolling-fog actor (AweatherFogController_C @ cycle->fogEventObject)
inline constexpr uint8_t kSuperFogActive = 0x02;  // host has a live AsuperFog_C
inline constexpr uint8_t kPermanentFog   = 0x04;  // host's permanentFog gamerule (re-arms the scheduler)
inline constexpr uint8_t kWindValid      = 0x08;  // the wind fields were read from a live host wind actor; the client applies wind only when set
inline constexpr uint8_t kBlackFogActive = 0x10;  // host has a live AblackFog_C (the black fog event)
}  // namespace fog_flags2

// The red sky (RedSky): the receiver runs the same gamemode toggle (spawnRedSky) when its sky differs.
struct RedSkyPayload {
    // The sender's Player element id; the receiver requires slot 0.
    uint32_t senderElementId;
    uint8_t  state;          // 0 = revert color curves, 1 = red
    uint8_t  _pad[3];        // zero
};
static_assert(sizeof(RedSkyPayload) == 8, "RedSkyPayload must be 8 bytes");
static_assert(sizeof(RedSkyPayload) <= 256 - 20 - 8,
              "RedSkyPayload must fit in one reliable datagram");

// The Bad Sun (BadSun): whether a copy of the world event exists. The receiver spawns one or destroys its inactive
// copies to match; the effect itself is each peer's own.
struct BadSunPayload {
    // The sender's Player element id; the receiver requires slot 0.
    uint32_t senderElementId;
    uint8_t  state;          // 0 = no Bad Sun, 1 = one exists
    uint8_t  _pad[3];        // zero
};
static_assert(sizeof(BadSunPayload) == 8, "BadSunPayload must be 8 bytes");
static_assert(sizeof(BadSunPayload) <= 256 - 20 - 8,
              "BadSunPayload must fit in one reliable datagram");

// A creature's running events (CreatureEventActive): the host's count of that creature's `setEvent(true)` calls not
// yet undone. `elementId` is the creature's, a host-allocated id, not a sender's. The receiver applies the difference
// to its mirror's registration in the gamemode's event count.
struct CreatureEventActivePayload {
    uint32_t elementId;
    uint8_t  count;          // 0..8
};
static_assert(sizeof(CreatureEventActivePayload) == 5, "CreatureEventActivePayload must be 5 bytes");
static_assert(sizeof(CreatureEventActivePayload) <= 256 - 20 - 8,
              "CreatureEventActivePayload must fit in one reliable datagram");

// A Geom Octa's decision (GeomOctaEvent). `op`: 0 Aggro, 1 FireVerdict. `verdictNo`: an Aggro's base (the host's count
// of verdicts sent for this Octa, for its life) or a FireVerdict's own number; any uint32, the receiver pairs by
// modular difference. `targetKind`: 0 none, 1 a player slot, 2 an element; `target` is the slot (below kMaxPeers) or
// the element id (host-allocated), and both are zero on an op 1 and for kind 0. `refire` is the FireVerdict's answer
// (1: the Octa fires again) and zero on an Aggro.
inline constexpr uint8_t kGeomOctaOpAggro   = 0;
inline constexpr uint8_t kGeomOctaOpVerdict = 1;
inline constexpr uint8_t kGeomOctaTargetNone    = 0;
inline constexpr uint8_t kGeomOctaTargetSlot    = 1;
inline constexpr uint8_t kGeomOctaTargetElement = 2;

// The black orb's encounter (OrbEvent): the orb's NPC element id and what happened.
inline constexpr uint8_t kOrbEventBegin = 1;  // to every client: the host's orb began
inline constexpr uint8_t kOrbEventDeath = 2;  // to the toucher: the orb caught this player
struct OrbEventPayload {
    uint32_t eid;     // the orb's NPC element id (host-allocated)
    uint8_t  op;      // kOrbEvent*
    uint8_t  pad[3];  // zero
};
static_assert(sizeof(OrbEventPayload) == 8, "OrbEventPayload must be 8 bytes");
static_assert(sizeof(OrbEventPayload) <= 256 - 20 - 8, "OrbEventPayload must fit in one reliable datagram");
// The ambient UFOs (UfoEvent): the UFO's world-actor element id, the op, and up to 16 vectors of a path.
inline constexpr uint8_t kUfoEventBallPath = 1;  // v[0] the turn (pitch, yaw, roll), v[1] end a, v[2] end b
inline constexpr uint8_t kUfoEventBooPath  = 2;  // v[0..count) the flight spline's points first.., local space
inline constexpr uint8_t kUfoEventMidasRun = 3;  // eid 0: the level's Midas UFO takes off
inline constexpr uint8_t kUfoEventMaxPoints = 16;
struct UfoEventPayload {
    uint32_t eid;     // the UFO's world-actor element id (host-allocated); 0 for MidasRun
    uint8_t  op;      // kUfoEvent*
    uint8_t  first;   // the index of v[0] in the whole path
    uint8_t  count;   // vectors valid in v, at most kUfoEventMaxPoints
    uint8_t  total;   // vectors in the whole path
    float    v[kUfoEventMaxPoints][3];
};
static_assert(sizeof(UfoEventPayload) == 200, "UfoEventPayload must be 200 bytes");
static_assert(sizeof(UfoEventPayload) <= 256 - 20 - 8, "UfoEventPayload must fit in one reliable datagram");

struct GeomOctaEventPayload {
    uint8_t  op;
    uint32_t octaEid;      // the Octa's NPC element id (host-allocated)
    uint32_t verdictNo;
    uint8_t  targetKind;
    uint32_t target;
    uint8_t  refire;
};
static_assert(sizeof(GeomOctaEventPayload) == 15, "GeomOctaEventPayload must be 15 bytes");
static_assert(sizeof(GeomOctaEventPayload) <= 256 - 20 - 8,
              "GeomOctaEventPayload must fit in one reliable datagram");

// A client's hit on an entity the host owns (HitIntent): the target's element id, the verb, the damage the
// client's swing claimed, the point the hit struck and the hit's impulse, in world centimetres. The host judges all of
// it; none is trusted.
inline constexpr uint8_t kHitVerbAddDamage = 0;
inline constexpr uint8_t kHitVerbExploded  = 1;
inline constexpr uint8_t kHitVerbIgnite    = 2;
inline constexpr uint8_t kHitVerbCount     = 3;

struct HitIntentPayload {
    uint32_t targetEid;    // 4  -- the target's Element id
    uint8_t  verb;         // 1  -- kHitVerb*
    uint8_t  pad;          // 1  -- zeroed
    uint16_t seq;          // 2  -- a prop target's swing sequence (prop_throw::MintFor), 0 for a creature
    float    damage;       // 4  -- the claimed amount
    float    hitLoc[3];    // 12 -- the impact point
    float    impact[3];    // 12 -- the hit's impulse
};
static_assert(sizeof(HitIntentPayload) == 36, "HitIntentPayload must be 36 bytes");
static_assert(sizeof(HitIntentPayload) <= 256 - 20 - 8,
              "HitIntentPayload must fit in one reliable datagram");

// A lightning strike (LightningStrike): the strike's world location; the receiver spawns the
// strike actor there, and it destroys itself.
struct LightningStrikePayload {
    // The sender's Player element id; the receiver requires slot 0.
    uint32_t senderElementId;
    float    locX, locY, locZ; // world cm
};
static_assert(sizeof(LightningStrikePayload) == 16, "LightningStrikePayload must be 16 bytes");
static_assert(sizeof(LightningStrikePayload) <= 256 - 20 - 8,
              "LightningStrikePayload must fit in one reliable datagram");

// Where a guest's lightning rod was used from (RodStrikeAsk): its camera as the use body began.
struct RodStrikeAskPayload {
    float origin[3];  // world cm
    float dir[3];     // unit forward
};
static_assert(sizeof(RodStrikeAskPayload) == 24, "RodStrikeAskPayload must be 24 bytes");

// An explosion (ExplosionSpawn): where it went off and the parameters its blast reads; the receiver spawns
// its own copy of the class there. Not sent: debris, impact, shake, tag and the event flags.
struct ExplosionSpawnPayload {
    uint8_t  classId;                    // ue_wrap::explosion::Cls
    uint8_t  flags;                      // bit0 ignoreWalls, bit1 Skip Setting
    uint8_t  objType;                    // explosion_C.objType, 0..255
    uint8_t  ignoreKind;                 // 0 none, 1 an element id, 2 a server box's id (server_farm)
    float    loc[3], rot[3], scale[3];   // rot = pitch, yaw, roll
    float    damage, radius, force, fireStrength, fireFuel, innerShake, outerShake;
    uint32_t ignoreId;                   // per ignoreKind; 0 when none
};
static_assert(sizeof(ExplosionSpawnPayload) == 72, "ExplosionSpawnPayload must be 72 bytes");
static_assert(sizeof(ExplosionSpawnPayload) <= 256 - 20 - 8,
              "ExplosionSpawnPayload must fit in one reliable datagram");

// An explosion a client's own player caused (ExplosionRequest), which the host performs.
struct ExplosionRequestPayload {
    uint8_t  kind;        // 1 projectile, 2 hand, 3 self (at the sender's body: the player's pilled burn, or the desk)
    uint8_t  srcClass;    // 1 rocket, 2 sticky bomb, 3 grenade, 4 pipe bomb, 5 the player, 6 poop grenade, 7 soap grenade,
                          // 8 the signal desk, 9 rifle, 10 lemonade, 11 antique grenade
    uint32_t shotId;      // projectile: the ShotReport's number, 1..0xFFFF; 0 otherwise
    float    pillLevel;   // self with srcClass 5; 0 otherwise
    float    loc[3];      // projectile, hand; 0 for self
};
static_assert(sizeof(ExplosionRequestPayload) == 22, "ExplosionRequestPayload must be 22 bytes");
static_assert(sizeof(ExplosionRequestPayload) <= 256 - 20 - 8, "ExplosionRequestPayload must fit in one reliable datagram");

// A client's ATV exploded (AtvExplodeRequest): the ATV by its Key. `trapFired` is 1 when the story event's trap fell
// in the explode's frame on the client's copy, which tells the host to clear its own copy's trap.
struct AtvExplodeRequestPayload {
    WireKey key;          // 32 -- the ATV's Key
    uint8_t trapFired;    // 1  -- 0 or 1; anything else is malformed
    uint8_t pad[3];       // 3  -- zero
};
static_assert(sizeof(AtvExplodeRequestPayload) == 36, "AtvExplodeRequestPayload must be 36 bytes");
static_assert(sizeof(AtvExplodeRequestPayload) <= 256 - 20 - 8, "AtvExplodeRequestPayload must fit in one reliable datagram");

// A client's light on a prop (PropIgniteIntent): the prop by its prop key, or by its host eid when it has
// none, and which verb ran (a salt rocket's attemptIgnite is verb 0, every prop's ignite verb 1, the ignite a prop's own hit
// made verb 2). The fuel is not on the wire.
struct PropIgniteIntentPayload {
    WireKey  key;         // len 0 = keyless: the eid names the rocket
    uint32_t elementId;   // the host's eid of the rocket
    uint8_t  verb;        // 0 attemptIgnite, 1 ignite, 2 a prop's own hit
    uint8_t  pad[3];      // zero
};
static_assert(sizeof(PropIgniteIntentPayload) == 40, "PropIgniteIntentPayload must be 40 bytes");
static_assert(sizeof(PropIgniteIntentPayload) <= 256 - 20 - 8, "PropIgniteIntentPayload must fit in one reliable datagram");

// The loading-screen brackets: SnapshotBegin carries the candidate count (the denominator),
// SnapshotComplete the count actually sent.
struct SnapshotBeginPayload {
    uint32_t propTotal;   // enumerated keyed-prop candidates the drain will stream to this slot
};
static_assert(sizeof(SnapshotBeginPayload) == 4, "SnapshotBeginPayload must be exactly 4 bytes");

struct SnapshotEndPayload {
    uint32_t propSent;    // PropSpawn messages actually sent this drain (<= propTotal after skips)
};
static_assert(sizeof(SnapshotEndPayload) == 4, "SnapshotEndPayload must be exactly 4 bytes");

// The link probe and its echo (LinkProbe / LinkProbeReply). The reply is the request's bytes
// returned unchanged, so the responder keeps no state at all. The token is the whole payload: the
// prober records when it minted each one, so a send time on the wire would be a field nobody reads
// and a number a peer could lie about.
struct LinkProbePayload {
    uint32_t token;    // the prober's per-slot probe counter, non-zero
};
static_assert(sizeof(LinkProbePayload) == 4, "LinkProbePayload must be 4 bytes");

// The phases of a join the HOST owns, and therefore the ones whose silence only the host can
// explain. The joiner's own phases (its download, its engine load) are watched on its own side
// from what it can see. A value this receiver does not know is a phase change like any other: it
// renews the wait once, and only its label is dropped.
enum class HostJoinPhase : uint8_t {
    // Waiting for the host's world to finish starting (ms since it began / the settle ceiling once it has
    // a gamemode, 0/0 before), then reading its save to a stable blob (no numerator: it retries until stable).
    CapturingWorld = 1,
    StreamingWorld = 2,    // handing the blob to the transport: bytes accepted / blob bytes
    SnapshotDeferred = 3,  // the bracket is held because the host's registry does not express its world
    StreamingSnapshot = 4, // enqueueing the connect bracket: props sent / candidates
    Draining = 5,          // the bracket is enqueued and the link is delivering it: KiB delivered / 0
};

// The beacon itself. `done` and `total` are the phase's own numerator and denominator, both 0 for a
// phase that has none; the joiner renews its wait on a phase change or a rise of `done`, never on a
// repeat. In Draining `done` is the KiB the link has delivered to this joiner and `total` is 0.
struct JoinPhaseNotePayload {
    uint8_t  phase;    // HostJoinPhase
    uint8_t  _pad[3];  // reserved, zero
    uint32_t done;
    uint32_t total;
};
static_assert(sizeof(JoinPhaseNotePayload) == 12, "JoinPhaseNotePayload must be 12 bytes");

// The admin's order and query of one player's stats and effects (StatOrder, StatOrderReply, StatQuery
// and StatQueryReply). The packing, every check of a client's answer and the table of the tokens
// awaiting an answer live in coop/player/stat_orders_wire; an order is judged by the client that
// takes it, which answers Refused and never drops it.
constexpr int kStatRows = 22;        // the stat table's rows (ue_wrap::vitals::Field::Count), carried by a query reply
constexpr int kStatEffectName = 12;  // an effect name: up to 11 ASCII characters and a NUL

// Host to one client: set a row, add an effect or remove one. `token` is the host's, echoed in the reply.
struct StatOrderPayload {
    uint32_t token;
    uint8_t  op;       // stat_orders::Op
    uint8_t  field;    // the stat table's row, for a set
    uint16_t pad;
    float    value;    // a set's value
    float    strength; // an added effect's strength
    float    seconds;  // an added effect's seconds
    char     effect[kStatEffectName];
};
static_assert(sizeof(StatOrderPayload) == 32, "StatOrderPayload must be 32 bytes");
static_assert(sizeof(StatOrderPayload) <= 256 - 20 - 8,
              "StatOrderPayload must fit in one reliable datagram");

// Client to host: what became of the order. `valueNow` is the row's read after the write, or the
// number of live entries of the effect's name listed after.
struct StatOrderReplyPayload {
    uint32_t token;
    uint8_t  result;   // stat_orders::Result, 0-3 on the wire
    uint8_t  op;
    uint16_t pad;
    float    valueNow;
};
static_assert(sizeof(StatOrderReplyPayload) == 12, "StatOrderReplyPayload must be 12 bytes");
static_assert(sizeof(StatOrderReplyPayload) <= 256 - 20 - 8,
              "StatOrderReplyPayload must fit in one reliable datagram");

// Host to one client: send the whole stat table and the effects.
struct StatQueryPayload {
    uint32_t token;
};
static_assert(sizeof(StatQueryPayload) == 4, "StatQueryPayload must be 4 bytes");
static_assert(sizeof(StatQueryPayload) <= 256 - 20 - 8,
              "StatQueryPayload must fit in one reliable datagram");

struct StatEffectEntry {
    char     name[kStatEffectName];
    float    strength;
    float    time;
    uint8_t  live;
};
static_assert(sizeof(StatEffectEntry) == 21, "StatEffectEntry must be 21 bytes");

// Client to host: every row's value with a mask of the rows that read, the first five effect
// entries and the total. 23 bytes are left: five more rows (row 27); a 28th row changes this layout.
struct StatQueryReplyPayload {
    uint32_t token;
    uint32_t validMask;               // bit i: row i read
    float    values[kStatRows];
    uint8_t  effectTotal;             // the effects listed, clamped to 255
    uint8_t  effectCount;             // the entries below
    uint8_t  result;                  // stat_orders::Result, 0-3 on the wire
    uint8_t  pad;
    StatEffectEntry effects[5];
};
static_assert(sizeof(StatQueryReplyPayload) == 205, "StatQueryReplyPayload must be 205 bytes");
static_assert(sizeof(StatQueryReplyPayload) <= 256 - 20 - 8, "StatQueryReplyPayload must fit in one reliable datagram");

// A spilled liquid's decal (SpillState), or a client's (SpillIntent).
struct SpillPayload {
    WireKey cls;           // 32 -- the decal's grime class name
    float   loc[3];        // 12 -- its world location
    float   rot[3];        // 12 -- its rotation: pitch, yaw, roll
    float   scale[3];      // 12 -- its scale
    float   decalRot[3];   // 12 -- its decal component's world rotation (begin play turns it at random)
    float   process;       // 4 -- its dirt, 0 or more (a wipe is the decal's element ending, not a word)
    int32_t type;          // 4 -- its grime Type
    uint8_t splash;        // 1 -- it just landed: a peer that did not hear it plays the splash
    uint8_t origin;        // 1 -- the slot whose own flight landed it, which heard it; 0xFF none
    uint8_t _pad[2];       // 2 -- zero
};
static_assert(sizeof(SpillPayload) == 92, "SpillPayload must be 92 bytes");

// A bottle's pour, heard where it poured (SpillPour, SpillPourIntent).
struct SpillPourPayload {
    float   loc[3];        // 12 -- the bottle
    uint8_t cue;           // 1 -- which pour sound: 1 a beer's or wine's fuel1
    uint8_t origin;        // 1 -- the slot that poured it, which heard it; 0xFF none
    uint8_t _pad[2];       // 2 -- zero
};
static_assert(sizeof(SpillPourPayload) == 16, "SpillPourPayload must be 16 bytes");

// A vent crawl's state for a joiner (VentCrawlState).
struct VentCrawlStatePayload {
    float   elapsed;       // 4 -- seconds since the crawl's cue on the host (phase 1)
    float   ventLoc[3];    // 12 -- the hanging vent's world location on the host: phase 1 at the crawl's start, phase 2 its end
    float   ventRot[3];    // 12 -- its world rotation: pitch, yaw, roll in degrees (the same two poses)
    uint8_t phase;         // 1 -- 1 crawling, 2 over (0, none, is never sent)
    uint8_t doorActive;    // 1 -- the signal room door's `active` on the host
    uint8_t hasVent;       // 1 -- the host's vent was read: ventLoc and ventRot hold the pose of its phase
    uint8_t _pad;          // 1 -- zero
};
static_assert(sizeof(VentCrawlStatePayload) == 32, "VentCrawlStatePayload must be 32 bytes");
static_assert(sizeof(VentCrawlStatePayload) <= 256 - 20 - 8,
              "VentCrawlStatePayload must fit in one reliable datagram");

// A cover (CoverState, CoverIntent).
inline constexpr uint8_t kCoverOpState = 0, kCoverOpUnscrew = 1, kCoverOpTakeOff = 2, kCoverOpPutBack = 3,
                         kCoverOpDoor = 4, kCoverOpAnswer = 5;
inline constexpr uint8_t kCoverDesk = 0, kCoverStation = 1;
inline constexpr uint8_t kCoverDeskPanels = 4;  // the desk's back plates: top left, bottom left, top right, bottom right
// Op 5's answer to an ask, the host's verdict in `bits`.
enum class CoverReason : uint8_t {
    Ok = 0,          // the ask was taken
    OutOfReach = 1,  // the sender's body is not near enough, or not here
    Busy = 2,        // the desk or station is mid-move, or refuses the change
    Already = 3,     // the plate or door is already in the wanted state
    NotHeld = 4,     // a put-back of a plate prop the sender does not hold
    NoStation = 5,   // the desk or the station named is not here
    Rate = 6,        // the sender asked faster than the host answers
};
struct CoverPayload {
    uint8_t  op;     // kCoverOp*
    uint8_t  what;   // kCoverDesk, kCoverStation
    uint8_t  index;  // ops 1-3, 5: the plate; a station: its place in the gamemode's list
    uint8_t  bits;   // op 0 desk: plates on in bits 0-3, unbolted in bits 4-7; op 0 station and op 4: bit 0 open;
                     // op 1: bit 0 the plate unbolted, as the sender wants it; op 5: a CoverReason
    uint32_t eid;    // op 3: the plate prop's element id; 0 in the other ops
};
static_assert(sizeof(CoverPayload) == 8, "CoverPayload must be 8 bytes");
// A fire extinguisher's foam (FireExtState, FireExtIntent).
inline constexpr uint8_t kFireExtOpThrust = 0, kFireExtOpSpray = 1, kFireExtOpSprayAsk = 2, kFireExtOpRunawayAsk = 3;
struct FireExtPayload {
    uint32_t eid;   // ops 0, 3: the extinguisher's prop element id; ops 1, 2: zero
    uint8_t  op;    // kFireExtOp*
    uint8_t  slot;  // op 1: the sprayer's slot; op 3: zero
    uint8_t  on;    // 1 the thrust or the spray runs; op 3: zero
    uint8_t  charged;  // ops 1, 2: 1 when `life` is the hand's charge (op 1: the host's count of it); op 0: 1 when `life` is the
                       // charge, 0 only for the end of a thrust whose extinguisher is gone; op 3: zero
    float    life;  // op 0: the charge, 0..1; ops 1, 2: the hand's charge; op 3: zero
};
static_assert(sizeof(FireExtPayload) == 12, "FireExtPayload must be 12 bytes");

// A base door's leaves (DoorDentState), by the door lane's key: door_r_root's and door_l_root's relative locations, cm.
struct DoorDentStatePayload {
    WireKey key;
    float right[3];
    float left[3];
};
static_assert(sizeof(DoorDentStatePayload) == 56, "DoorDentStatePayload must be 56 bytes");

// One target's hits of one shot (ShotReport, ShotHit): the target's element id, the prop swing sequence last minted for it (0
// for a creature), how many of the shot's hits it took, and their summed damage and impulse. hitLoc is the FIRST hit's point.
struct ShotHitEntry {
    uint32_t targetEid;
    uint16_t propSeq;
    uint8_t  count;
    uint8_t  pad;
    float    damage;
    float    hitLoc[3];
    float    impact[3];
};
static_assert(sizeof(ShotHitEntry) == 36, "ShotHitEntry must be 36 bytes");

inline constexpr uint8_t kShotReportMaxHits = 5;
inline constexpr uint8_t kShotHitMaxHits    = 6;
inline constexpr uint8_t kShotCueSpent      = 1;  // ShotCue.flags bit 0: the blast happened, the show copy ends
inline constexpr uint8_t kShotCueAlt        = 2;  // ShotCue.flags bit 1: the shot's projectile is the row's shotClassAlt (the zeus bolt)
inline constexpr uint8_t kShotCueRpgReplay  = 4;  // an in-flight RPG for a viewer that missed its birth
inline constexpr uint8_t kShotHitRetire     = 1;  // ShotHit.flags bit 0: the shot's actor died without its blast; no entries

// A shot a client's gun fired (ShotReport). The wire carries the 40 bytes before `hits` and `nHits` entries after them.
struct ShotReportPayload {
    uint8_t      row;
    uint8_t      nHits;
    uint16_t     shotSeq;
    float        origin[3];
    float        dir[3];
    float        end[3];
    ShotHitEntry hits[kShotReportMaxHits];
};
static_assert(offsetof(ShotReportPayload, hits) == 40, "ShotReportPayload's fixed part must be 40 bytes");
static_assert(sizeof(ShotReportPayload) == 220, "ShotReportPayload must be 220 bytes at its most");
static_assert(sizeof(ShotReportPayload) <= 256 - 20 - 8, "ShotReportPayload must fit in one reliable datagram");

// More hits of a reported shot (ShotHit). The wire carries the 4 bytes before `hits` and `nHits` entries after them. flags is
// 0, or kShotHitRetire with exactly 0 entries: the shot's actor died with no blast, so the host stops counting it open. Every
// other flag bit is reserved and refused.
struct ShotHitPayload {
    uint16_t     shotSeq;
    uint8_t      nHits;
    uint8_t      flags;
    ShotHitEntry hits[kShotHitMaxHits];
};
static_assert(offsetof(ShotHitPayload, hits) == 4, "ShotHitPayload's fixed part must be 4 bytes");
static_assert(sizeof(ShotHitPayload) == 220, "ShotHitPayload must be 220 bytes at its most");
static_assert(sizeof(ShotHitPayload) <= 256 - 20 - 8, "ShotHitPayload must fit in one reliable datagram");

// A judged shot (ShotCue): `slot` is the shooter's, written by the host, never taken from the report. flags: the kShotCue*
// bits; every other bit is reserved and 0.
struct ShotCuePayload {
    uint8_t  row;
    uint8_t  slot;
    uint16_t shotSeq;
    uint8_t  flags;
    float    origin[3];
    float    dir[3];
    float    end[3];
    uint32_t rpgSample;  // RPG_REPLAY snapshot; zero for every other cue
};
static_assert(sizeof(ShotCuePayload) == 45, "ShotCuePayload must be 45 bytes");
static_assert(sizeof(ShotCuePayload) <= 256 - 20 - 8, "ShotCuePayload must fit in one reliable datagram");

// Each group has its own header-sequence latch. The shooter's sample number also orders a rocket that moves between
// groups as earlier shots expire. Only group zero carries the laser's state.
inline constexpr int kRpgPoseGroups = 2;
inline constexpr int kRpgPoseRowsPerGroup = 32;
enum class RpgLaser : uint8_t { Off, On, Unavailable };
struct RpgRocketPose {
    uint16_t shotSeq;
    float pos[3];
    float rot[3];
};
struct RpgPoseBody {
    uint32_t sample;
    uint8_t group;
    uint8_t count;
    RpgLaser laserState;
    uint8_t pad;
    float laser[3];
    RpgRocketPose rockets[kRpgPoseRowsPerGroup];
};
struct RpgPosePacket {
    PacketHeader header;
    RpgPoseBody body;
};
static_assert(offsetof(RpgPoseBody, rockets) == 20);
static_assert(sizeof(RpgRocketPose) == 26);
static_assert(sizeof(RpgPosePacket) == 872);

// A hosted effect's look (ShotEffect): `row` is an effect row of the shot table, `shooterSlot` and `shotSeq` name the shot the
// host judged, `targetEid` the prop its effect was made on.
struct ShotEffectPayload {
    uint8_t  row;
    uint8_t  shooterSlot;
    uint16_t shotSeq;
    uint32_t targetEid;
};
static_assert(sizeof(ShotEffectPayload) == 8, "ShotEffectPayload must be 8 bytes");
static_assert(sizeof(ShotEffectPayload) <= 256 - 20 - 8, "ShotEffectPayload must fit in one reliable datagram");
// A custom picture's file name on a frame, a held poster, a held custom rug or a flag is the state kind 18 of
// PropActFamily::PictureName: printable ASCII, at most kPictureNameMax bytes (a file name off the player's own custom folder),
// never the picture itself; 0 bytes name none. A row of the host's picture table (PictureId) is `name` in UTF-16 units of the same.
inline constexpr uint8_t kPictureNameMax = 60;

// A row of the host's custom picture table (PictureId): `list` is the game mode's list (0 posters, 1 rugs, 2 flags, 3..6 the
// frame sizes H, S, V, T), `name` the file name under it as UTF-16 (printable ASCII, then zero units to the end), `id` the
// SHA-256 of the picture's bytes and `bytes` their length.
struct PictureIdPayload {
    uint8_t  list;
    uint16_t name[kPictureNameMax];
    uint8_t  id[32];
    uint32_t bytes;
};
static_assert(sizeof(PictureIdPayload) == 157, "PictureIdPayload must be 157 bytes");
static_assert(sizeof(PictureIdPayload) <= 256 - 20 - 8, "PictureIdPayload must fit in one reliable datagram");

// FileWant: a file the host announced, by the number of the kind it is wanted as and its SHA-256.
struct FileWantPayload {
    uint8_t kind;   // a content kind's number (coop/content_policy/content_kind.h)
    uint8_t id[32];
};
static_assert(sizeof(FileWantPayload) == 33, "FileWantPayload must be 33 bytes");

// Why the host denies a FileWant (FileDeny).
enum class FileDenyWhy : uint8_t {
    NeverAnnounced = 0,   // the host does not give the id out
    NoLongerKept = 1,     // it did when the ask was queued, and its bytes are gone
    SendFailed = 2,       // the stream could not start, or ended undelivered
};
inline constexpr uint8_t kFileDenyWhyMax = static_cast<uint8_t>(FileDenyWhy::SendFailed);

// FileDeny: the file of a Want the host will not answer, and why.
struct FileDenyPayload {
    uint8_t kind;
    uint8_t id[32];
    uint8_t why;   // a FileDenyWhy, 0..kFileDenyWhyMax
};
static_assert(sizeof(FileDenyPayload) == 34, "FileDenyPayload must be 34 bytes");

#pragma pack(pop)

// Largest datagram we ever send/receive. Recv buffers size to this.
inline constexpr int kMaxPacketBytes = 256;

// Max reliable payload that fits one datagram: 256 - 20 (PacketHeader) - 8 (ReliableHeader).
inline constexpr int kMaxReliablePayload = kMaxPacketBytes - 20 - 8;

// Coordinate / speed sanity bounds (cm). A pose outside these is garbage or a
// hostile teleport-spam and is REJECTED at the trust boundary so non-finite or
// absurd values never reach the engine transform (SetActorLocation). VOTV's map
// is a few km; +/-1e6 cm (10 km) is generous headroom.
inline constexpr float kMaxCoord = 1.0e6f;
inline constexpr float kMaxSpeed = 1.0e5f;  // cm/s (well above any real walk/sprint)
// The farthest a pose's base offset may name (cm, per axis): a player stands on a mover's slab, within its own bounds and a body's height.
inline constexpr float kMaxBaseOffsetCm = 1000.f;

// Reject a pose that is non-finite (NaN/Inf) or outside sane world bounds, BEFORE
// it can reach the engine. true == safe to apply.
inline bool ValidatePose(const PoseSnapshot& p) {
    const float vals[7] = {p.x, p.y, p.z, p.yaw, p.pitch, p.headYawDelta, p.speed};
    for (float v : vals)
        if (!std::isfinite(v)) return false;
    if (std::fabs(p.x) > kMaxCoord || std::fabs(p.y) > kMaxCoord || std::fabs(p.z) > kMaxCoord)
        return false;
    if (p.speed < 0.f || p.speed > kMaxSpeed) return false;
    // Angles are canonical FRotator axes in (-180, 180]; senders normalise at the wire boundary.
    // The engine's control rotation is unnormalised (looking down reads 350), so the range is the
    // full axis, not a small pitch band.
    if (p.yaw          < -180.f || p.yaw          > 180.f) return false;
    if (p.headYawDelta < -180.f || p.headYawDelta > 180.f) return false;
    if (p.pitch        < -180.f || p.pitch        > 180.f) return false;
    return true;
}

// The base claim of a pose ValidatePose passed: a known kind, a finite offset no farther than a player can stand from its mover,
// zero pad. A pose that fails keeps its place and loses only the claim (DropBase), as every receiver does to its own copy.
inline bool BaseFieldsValid(const PoseSnapshot& p) {
    if (p.baseKind > pose_base_kind::kMover) return false;
    const float offs[3] = {p.bx, p.by, p.bz};
    for (float v : offs)
        if (!std::isfinite(v) || std::fabs(v) > kMaxBaseOffsetCm) return false;
    return p._pad[0] == 0 && p._pad[1] == 0 && p._pad[2] == 0;
}

inline void DropBase(PoseSnapshot& p) {
    p.baseKind = pose_base_kind::kNone;
    p.baseId = 0;
    p.bx = p.by = p.bz = 0.f;
    p._pad[0] = p._pad[1] = p._pad[2] = 0;
}

// The world bounds of a held or driven prop's pose, for a pose already known finite: |xyz| within kMaxCoord and
// every angle a canonical axis in [-180, 180] (senders normalise at the wire boundary). One rule for a client's
// PropPose and for the rows of a client's PropDrivePose batch. true == in bounds.
inline bool PropPoseInBounds(const PropPoseSnapshot& p) {
    if (std::fabs(p.x) > kMaxCoord || std::fabs(p.y) > kMaxCoord || std::fabs(p.z) > kMaxCoord) return false;
    return std::fabs(p.pitch) <= 180.f && std::fabs(p.yaw) <= 180.f && std::fabs(p.roll) <= 180.f;
}

// A syncing client's PropDriveEnd for the host's body: the pose within the world bounds of a held pose. Floats
// already known finite. The velocities are clamped, not refused (coop/net/throw_bounds.h). true == in bounds.
inline bool PropDriveEndInBounds(const PropDriveEndPayload& p) {
    PropPoseSnapshot pose{};
    pose.x = p.x; pose.y = p.y; pose.z = p.z;
    pose.pitch = p.pitch; pose.yaw = p.yaw; pose.roll = p.roll;
    return PropPoseInBounds(pose);
}

// Reject a clock sample no clock can hold, BEFORE it is stored: a NaN or absurd value written into the
// cycle reaches the sun and moon rotation (a black sky, a rotator assert). The accumulators are cycle
// units, 4500 a day by default, and `day` goes below zero while the game's rewind runs the clock back;
// the day number counts days. Whether `day` is past this world's day length is the clock lane's test, as
// only the cycle knows its length. true == safe to store.
inline bool ValidateClock(const TimeSyncPayload& c) {
    return std::isfinite(c.totalTime) && std::isfinite(c.day) && std::fabs(c.totalTime) <= 1.0e7f &&
           std::fabs(c.day) <= 1.0e7f && c.dayZ >= 0 && c.dayZ <= 1000000;
}

}  // namespace coop::net
