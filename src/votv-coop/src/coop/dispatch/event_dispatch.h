// coop/dispatch/event_dispatch.h -- INTERNAL per-domain reliable-message handlers for
// coop::event_feed::Update's dispatch switch. event_feed.cpp handles the session and handshake
// kinds inline and chains the families declared below from its default case; each family's own switch is
// where its kinds are declared.
//
// Sibling-internal header, the coop/net/session_lanes.h shape: not part of the public coop/ include
// surface, and only event_feed.cpp and the event_dispatch_*.cpp translation units include it.
//
// Each Handle* re-switches on msg.kind and carries the full case body -- payload-length check,
// trust-boundary validation (sender slot and role gates, finite and bounds checks, eid range), then
// the module dispatch -- and returns true when msg.kind is in its family, whether it processed the
// message or dropped it in validation. event_feed's drain chains them, and a kind no family claims
// falls to the unknown-kind log. That makes each family's own switch the SINGLE membership
// declaration, so a new kind is the enum plus one case; no list of kinds is repeated here, because
// a second list is the wiring hazard the split removed.

#pragma once

#include "coop/net/session.h"

#include <cstdint>

namespace coop::event_feed {

// Role-range validation for an inbound eid-carrying packet (see the definition's comment for the
// full trust model). Shared by the entity family (ItemActivate) and the world family (RedSky,
// LightningStrike, WeatherState). Defined in event_dispatch_world.cpp.
bool VerifySenderEidRange(int senderPeerSlot, uint32_t senderElementId,
                          const char* kind);

// A prop's beginning and end: PropSpawn and PropDestroy. `localPlayer` threads into remote_prop for held-grab release and
// destroy safety.
bool HandlePropLifeEvent(net::Session& session,
                         const net::Session::ReliableMessage& msg,
                         void* localPlayer);

// Entity lifecycle and held-item family: prop conversion, world-actor spawn, destroy and convert,
// owner-entity mirroring, position snaps, and item activation. `localPlayer` threads into
// remote_prop for held-grab release and destroy safety.
bool HandleEntityEvent(net::Session& session,
                       const net::Session::ReliableMessage& msg,
                       void* localPlayer);

// Keyed device-state family: the mirrored state of doors, lights, lockers, containers, appliances,
// keypads, power, the ATV, drones, turbines, cleanliness and grime, plus the per-device claim,
// sleep, email, inventory and voice rows, the base computer's power level, the PC user's tab, a portable PC's lid, and
// the host's server-scope settings. `localPlayer` threads into the KerfurConvert client apply (prop teardown and
// materialize).
bool HandleStateEvent(net::Session& session,
                      const net::Session::ReliableMessage& msg,
                      void* localPlayer);

// Signal-pipeline family: the sky-signal chain, the laptop with its blobs and floppy box, the dish
// and its aim, the play deck, the drive slots and their rack, the desk with its input, log, scans
// and physics mods, the refiner's decode pane, the task board, the meadow store and the
// saved-signal list. The desk's short circuit is here too: DeskShortState is the HOST->CLIENT state, dropped on the
// host and from any sender but slot 0, and DeskShortRequest a client's cancelled short, checked for role()==Host AND a
// client sender slot; `session` is for those two checks.
bool HandleSignalEvent(net::Session& session, const net::Session::ReliableMessage& msg);

// CLIENT->HOST intent and request family: a client asks the host to perform something it alone is
// authoritative for. Read the case for its gate rather than assuming one. GrabIntent, ThrowIntent,
// PropDropIntent and ReelEjectIntent check role()==Host AND a client
// sender slot; KerfurConvertRequest checks the role only, mapping an out-of-range
// slot to the 0xFF sentinel and handing it on; RoachConsumed defers both gates to
// roach_sync::OnConsumedIntent. PropPropsIntent (a press of the toolgun's prop-properties tool) and its answer
// PropPropsState sit beside the remover's pair and hand their bytes to the lane, which checks the role and the format.
bool HandleIntentEvent(net::Session& session,
                       const net::Session::ReliableMessage& msg);

// Device-intent family: the presses on the station's fixed devices, a client's ask that the host use one. A door, a security
// camera, a keypad, the coffee maker, the laptop's tab and the drone console check role()==Host and a client sender slot
// here; the power button and the reset of the computer's loose parts hand theirs to the module, which checks. The drive
// eraser, a desk verb and a ping's verdict also carry the host's answer.
bool HandleDeviceIntentEvent(net::Session& session,
                             const net::Session::ReliableMessage& msg);

// Container-act family: a client's take of a record out of a world container, or put into one. The request and
// the commit check role()==Host AND a client sender slot, and hand the chunk to the host's lane; the reply is the
// HOST->CLIENT answer, dropped on the host and from any sender but slot 0.
bool HandleContainerActEvent(net::Session& session,
                             const net::Session::ReliableMessage& msg);

// Cremator family: the machine's lever run and its hits. CrematorState is the HOST->CLIENT state and CrematorHit the
// HOST->OWNER hit on a player, each dropped on the host and from any sender but slot 0; CrematorIntent is a client's
// handle press, checked for role()==Host AND a client sender slot.
bool HandleCrematorEvent(net::Session& session,
                         const net::Session::ReliableMessage& msg);
// Cargo lift family: the lift's direction and a call-button press. CargoLiftState is the HOST->CLIENT state, dropped on
// the host and from any sender but slot 0; CargoLiftIntent is a client's press, checked for role()==Host AND a client
// sender slot.
bool HandleCargoLiftEvent(net::Session& session,
                          const net::Session::ReliableMessage& msg);

// Walkie-talkie family: RadioState is any peer's, relayed, its sender's own; RadioHaunt is the host's, dropped on the host and from any
// sender but slot 0.
bool HandleRadioEvent(net::Session& session,
                      const net::Session::ReliableMessage& msg);

// The double's family: FarDouble is the host's, dropped on the host and from any sender but slot 0; FarDoubleReport is a client's,
// checked for role()==Host AND a client sender slot.
bool HandleFarDoubleEvent(net::Session& session,
                          const net::Session::ReliableMessage& msg);

// Requester-feedback family: what a verb the host ran for a client showed on the host (a hint, a glossary entry, a
// 2D sound), sent to that client for its own machine to show. RequesterFeedback is the HOST->CLIENT kind, dropped
// on the host and from any sender but slot 0.
bool HandleRequesterFeedbackEvent(net::Session& session,
                                  const net::Session::ReliableMessage& msg);

// Cheat family: a player's cheat request, the host's answer and the host's word to the others. CheatRequest checks
// role()==Host and a client sender slot here and hands the request to the host's judge (coop/cheats/cheat_request);
// CheatResult (the answer) and CheatNotice (another player's cheats, coop/cheats/cheat_told) are HOST->CLIENT, dropped
// on the host and from any sender but slot 0.
bool HandleCheatEvent(net::Session& session,
                      const net::Session::ReliableMessage& msg);

// ATV part family: a client's work on an ATV's wheels or spare, and its spawn-menu ATV. AtvPartIntent checks
// role()==Host and a client sender slot here and hands the request to the host's judge
// (coop/interactables/atv_part_intent); AtvSpawnAsk does the same for the spawn (coop/interactables/atv_spawn_ask).
bool HandleAtvPartEvent(net::Session& session,
                        const net::Session::ReliableMessage& msg);

// Wash family: a wash of what is no grime decal. AtvWash (coop/interactables/atv_wash) and SurfaceWash
// (coop/interactables/surface_wash) go either way; each case checks the sender against the receiver's role.
bool HandleWashEvent(net::Session& session,
                     const net::Session::ReliableMessage& msg);

// Wisp family: what a wisp does to a player. WispGrab and WispTear (the killer wisp, coop/creatures/wisp_tear_mirror)
// and WispTouch (the coloured ones, coop/creatures/wisp_touch) come from the host alone; WispTouchAnswer checks
// role()==Host and a client sender slot here.
bool HandleWispEvent(net::Session& session,
                     const net::Session::ReliableMessage& msg);

// Kerfur-command family: a client's radial command for a kerfur and the host's answer to it. KerfurCommand checks
// role()==Host and the sender slot here and hands the request to the host's lane (its short payload is counted in
// that lane's tally); KerfurCommandAnswer is the HOST->CLIENT answer, dropped on the host and from any sender but
// slot 0.
bool HandleKerfurCommandEvent(net::Session& session,
                              const net::Session::ReliableMessage& msg);

// Shots family: a client's gun shot and its hits (ShotReport, ShotHit), client to host, and the host's cue for a judged shot
// (ShotCue) and the look of an effect it made on a prop (ShotEffect), host to clients. Each case checks the role, the sender slot,
// the length and every field here and counts what
// it drops (coop/shots/shot_wire); the receivers behind it are in coop/shots.
bool HandleShotsEvent(net::Session& session,
                      const net::Session::ReliableMessage& msg);

// Bury family: the host's buried-item mounds and holes (BuryState, BuryAnswer), host to clients, and a client's dig, use of a hole or fill
// (BuryAsk, with the held item of a use as BuryCarry). The case checks the role and the sender here (coop/world/bury/bury_wire is the
// receive boundary: the op, the length and every field) and counts what it drops; the receivers behind it are coop/world/bury/
// bury_client, bury_hole_client, bury_hole_host, bury_dig_host and bury_use_host.
bool HandleBuryEvent(net::Session& session,
                     const net::Session::ReliableMessage& msg);

// Economy family: the delivery order with its queue, the coin gun's sale and collect, the laptop
// upgrade purchase and the point sack. OrderRequest, CoinGunSell and CoinCollect check the slot here
// and leave the role gate to the module they call; UpgradeIntent and PointSackRedeem check role()==Host
// AND a client sender slot; CoinGunResult and OrderRefused are HOST->CLIENT answers that drop on the
// host; OrderQueue, the host's delivery queue mirrored to clients, leaves both checks to
// order_queue_sync. `localPlayer` is the host's own player, passed into a collected coin.
bool HandleEconomyEvent(net::Session& session,
                        const net::Session::ReliableMessage& msg,
                        void* localPlayer);

// Driven-prop family: the close of a driven prop's stream (PropDriveEnd), and the prop syncer's claim
// and answer. PropDriveEnd on the host is a syncing client's End, handed to the claim judge; on a client
// it is the host's End, applied by the stream's receiver. PropSyncClaim checks role()==Host AND a client
// sender slot; PropSyncAnswer is the HOST->CLIENT verdict, refused from a client at the host's edge, and
// PropHoldRefused the host's refusal of a second hold, to every client; PropSelfEnd a prop that ends by its own act,
// a client's contact or answer to the host and the host's question to a client; SpawnerRollIntent a client's spawner
// roll for the host to make, dropped on a client; ScoopAsk a client's shovel or rake dig (a trash pile or a grave), for the host
// to judge and run; GroundHoseState a laid garden hose's record or its end, host to all, and GroundHoseIntent a
// client's hose route or take-up for the host to judge (both chunked blobs, the wrong way dropped here);
// ItemContentState what the host counts of one item a player owns, host to that player, applied to its held item and
// its inventory record.
bool HandlePropDriveEvent(net::Session& session,
                          const net::Session::ReliableMessage& msg);

// Food family: FoodState a world food's condition, host to all, FoodBite a client's bite and FoodRelease the food it
// let go, client to host, FoodHand the food in a hand, holder to all.
bool HandleFoodEvent(net::Session& session,
                     const net::Session::ReliableMessage& msg);

// Ambient family: AmbientTreeState a walking tree's size and landing and AmbientFixtureState a dirt hole's or beehive
// branch's place, host to all; WalkerSeen whether a client's player has a walker on screen, client to host, and
// WalkerState the host's walker's pose and the player it hunts, host to all.
bool HandleAmbientEvent(net::Session& session,
                        const net::Session::ReliableMessage& msg);

// Developer family: DevLoadFiller is the developer filler of the syncer drill's load arm, host to client;
// DevParityReport is the pile deferral drill's report, client to host; DevContainerParity is the container join
// drill's; DevDrillMarker is a drill's ordered marker, both ways.
bool HandleDevEvent(net::Session& session,
                    const net::Session::ReliableMessage& msg);

// Device family: the machines a player runs, each a host state to all and a client's ask to the host. The
// extinguisher (FireExtState, FireExtIntent), the mining rig (MinerState, MinerIntent), the robot cleaner
// (RoombaState, RoombaIntent), the woodchipper (WoodchipperState, WoodchipperIntent) and the portable generator
// (GeneratorState, GeneratorIntent) each check the direction against role() and the length here, then hand the
// payload to the device's own module. A placed radio or TV (MediaDeviceState) is one kind both ways, so the module reads
// the role and this checks the slot and the fields. A player's metal detector check (DetectorPulse) is also one kind both
// ways, a client's to the host and the host's to the others: the module reads the role and the slot. A level building's own
// prop (ChildPropBreak, ChildPropHitAsk) and a player's seat on a chair (ChairSeatAsk, ChairSeatState) are checked here in full;
// of a guest's wall or nail (BuildPlaceAsk, BuildPlaceRefused) the role, the slot and the length are, and coop/building/build_place
// the fields.
bool HandlePropDeviceEvent(net::Session& session,
                           const net::Session::ReliableMessage& msg);

// Ambient and world-event family: fireflies, scheduled events with their cues and snapshots,
// alarms, the server box, roaches, inventory pickups, chat, the host's world save, and the time, sky and
// weather stream.
bool HandleWorldEvent(const net::Session::ReliableMessage& msg);

}  // namespace coop::event_feed
