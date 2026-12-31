// coop/interactables/interactable_sync.h -- keyed interactable state sync: one engine, twelve features, one Channel:
//   - DoorState (9):         base doors     (Adoor_C, open intent, host-authoritative)
//   - LightState (10):       light switches (Alightswitch_C::use, replayed on receipt)
//   - ContainerState (11):   container lids (Aprop_swinger_C::Open / Close)
//   - GarageDoorState (33):  the garage     (Agarage_C, keyed by level-export name)
//   - ApplianceState (35):   the save-actor appliance family
//   - LockerDoorState (50):  lockers and the drone-console box (level-export name)
//   - LightGroupState (129): light groups   (runTrigger on the root, host-authoritative)
//   - OvenRepairState (151): the kitchen oven's repair (its fix(), one way; the host's, on a grant of a client's ask)
//   - CameraActiveState (181), CameraLightState (182): a security camera's two bits (host-authoritative)
//   - CrematorState, CargoLiftState: the cremator's lever run, the cargo lift's direction (both host-authoritative)
// Gameplay/network layer (principle 7): the wire protocol, the senders, the receiver apply, the key index, the
// deferred-apply retry and the connect snapshot; the engine only through ue_wrap. Every channel is sent at the verbs
// that write its state, on the authority (the host for doors, light groups, cameras, cremators, the cargo lift and a repaired oven, the peer that ran
// it for the rest); a save's load reaches a joiner in the connect snapshot. The model: docs/devices.md.

#pragma once

#include <chrono>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace coop::net {
class Session;
struct KeyedTogglePayload;
}  // namespace coop::net

namespace coop::interactable_sync {

// Resolve each channel's class + register its POST observers. Idempotent per
// channel; retried every net-pump tick until each BP class is loaded. Stores the
// session pointer (tracks reconnects). Game thread.
void Install(coop::net::Session* session);

// Receiver entry: a keyed state packet arrived. Resolves the live instance by key -- a
// self-healing index, deferred and retried when the instance has not streamed in yet -- and
// applies it, updating the poll baseline so the apply never echoes. The host's relay of a client's
// symmetric edge happens in the session, before this runs.
void OnReliable(uint16_t kind, const coop::net::KeyedTogglePayload& payload, uint8_t senderPeerSlot);

// The door lane's key for `door`, or "" when the lane does not index it in the current world: the
// name a door verb intent carries. Game thread.
std::wstring DoorKey(void* door);

// The live door the door lane indexes under `key` in the current world, or null. Game thread.
void* ResolveDoor(const std::wstring& key);

// `fn` runs after each rebuild of the door index, the point a door first answers to DoorKey and ResolveDoor (one
// callback; game thread). For the door dent lane, which holds a dent for a door that is not indexed yet.
void SetDoorIndexedListener(void (*fn)());

// Host: a door's state verb just ran on `door` (coop/interactables/door_state_verbs); the door lane
// sends the state it left when that changed. Game thread.
void OnDoorStateVerb(void* door);

// Host: one of a security camera's verbs just ran on `cam` (coop/interactables/toggle_verbs: its use, upd,
// updState, or the cursed camera's tick); both camera lanes send the bit they read when it changed. A client
// calls it too and it does nothing there. Game thread.
void OnCameraVerb(void* cam);

// The camera lane's key for `cam`, or "" when the lane does not index it in the current world: the name a
// camera toggle intent carries. Game thread.
std::wstring CameraKey(void* cam);

// The live camera the camera lane indexes under `key` in the current world, or null. Game thread.
void* ResolveCamera(const std::wstring& key);

// Every camera the camera lane indexes now, key and actor, appended to `out` (empty with a stale index), and `fn`, which
// runs after each pass has rebuilt both camera lanes' indexes (one callback; game thread): for
// coop/interactables/laptop_camera, which keeps more about the same cameras.
void LiveCameras(std::vector<std::pair<std::wstring, void*>>& out);
void SetCameraIndexedListener(void (*fn)());
// The camera index's pass count, and whether a wait for a camera it does not hold, begun at pass `queuedAt`, may be
// dropped: the channel's own settle rule.
uint64_t CameraIndexPasses();
bool CameraWaitSettled(uint64_t queuedAt);

// The cremator lane's key for `cremator`, or "" when the lane does not index it in the current world: the name a
// cremator press intent carries. Game thread.
std::wstring CrematorKey(void* cremator);

// The live cremator the cremator lane indexes under `key` in the current world, or null. Game thread.
void* ResolveCremator(const std::wstring& key);

// Host: a cremator's handle just finished (coop/interactables/cremator_state); the cremator lane sends the isActive it
// left when that changed. Only the host calls it (a client's handle finish looks again at its want instead). Game thread.
void OnCrematorVerb(void* cremator);

// The cargo lift lane's key for `lift` (its level-export FName), or "" when the lane does not index it: the name a
// lift press intent carries. Game thread.
std::wstring CargoLiftKey(void* lift);

// The live cargo lift the lane indexes under `key` in the current world, or null. Game thread.
void* ResolveCargoLift(const std::wstring& key);

// Every cargo lift the lane indexes now, key and actor (empty with a stale index), and the hub passes its index has
// completed: a table built from the list is stale once the pass count or the world moves. Game thread.
void LiveCargoLifts(std::vector<std::pair<std::wstring, void*>>& out);
uint64_t CargoLiftIndexPasses();

// Host: a cargo lift's press just ran; the lane sends the direction it left when that changed. Game thread.
void OnCargoLiftVerb(void* lift);

// Host: every indexed lift's direction sent again to `slot` alone, for a press that asked for the direction a lift
// already has, and for a press the host refused: the sender's copy hears the host's state.
void ResendCargoLiftsTo(uint8_t slot);

// Whether the door lane's own apply is running on `door` now: a client's copy of a door refuses
// every doorOpen and doorClose but that one. Game thread.
bool ApplyingDoor(void* door);

// The appliance lane's key for `a`, or "" when the lane does not index it in the current world.
// Game thread.
std::wstring ApplianceKey(void* a);

// The garage, door-box, container and oven lanes' names for their devices, the same way: the index
// key, or empty when the lane does not index the device. Game thread.
std::wstring GarageKey(void* g);
std::wstring DoorBoxKey(void* box);
std::wstring ContainerKey(void* swinger);
std::wstring OvenKey(void* oven);

// The live oven the oven lane indexes under `key` (the key OvenKey gives), or null. Game thread.
void* OvenActor(const std::wstring& key);

// The door lane's live indexed doors, key and actor, appended to `out` (empty with a stale index). Game thread.
void LiveDoors(std::vector<std::pair<std::wstring, void*>>& out);

// The oven lane's live indexed ovens, key and actor, appended to `out` (empty with a stale index). Game thread.
void LiveOvens(std::vector<std::pair<std::wstring, void*>>& out);

// `fn` runs after each rebuild of the oven index, the point a new oven first has a key (one callback; game thread).
// For the oven repair-step lane, which keeps what it cannot place until its oven is indexed.
void SetOvenIndexedListener(void (*fn)());

// The live swinger the container lane indexes under `key` (the key ContainerKey gives: the portable `mv_` one where
// the swinger has an identity, else its game key), or null. The held-item receiver's answer for a dragged lid,
// a child actor the prop key index leaves out. Game thread.
void* ContainerActor(const std::wstring& key);

// The container lane's live indexed lids, key and actor, appended to `out` (empty with a stale index): what
// coop/interactables/swinger_join_pose sends a joiner the place of. Game thread.
void ContainerLids(std::vector<std::pair<std::wstring, void*>>& out);

// The lane's deferral clock, for a wait that rests on the same index (swinger_join_pose): the hub passes the index
// has completed; whether a wait queued at pass `queuedAt` may be dropped (the index settled and was passed over
// twice since, the lane's own rule for the states it parks); and the outer backstop on such a wait.
// Game thread.
uint64_t ContainerIndexPasses();
bool ContainerWaitSettled(uint64_t queuedAtPass);
std::chrono::steady_clock::duration ContainerWaitBackstop();

// The light switch lane's key for `sw`, or "" when the lane does not index it in the current world.
// Game thread.
std::wstring LightSwitchKey(void* sw);

// The light group lane's key for `root`, or "" when the lane does not index it in the current world.
// Game thread.
std::wstring LightGroupKey(void* root);

// Host: a group's runTrigger just ran on `root` (coop/interactables/lightgroup_verbs); the group lane
// sends the state it left when that changed. Game thread.
void OnLightGroupVerb(void* root);

// Any peer: a switch's use() just ran on `sw` (coop/interactables/toggle_verbs); the switch lane
// sends the `a` it left when that changed, unless the lane's own apply ran it. Game thread.
void OnLightSwitchVerb(void* sw);

// Any peer: a garage's runTrigger just ran on `garage` (coop/interactables/toggle_verbs); the garage
// lane sends the Open it left when that changed. Game thread.
void OnGarageVerb(void* garage);

// Any peer: an appliance's action or its server box's visual just ran on `appliance`
// (coop/interactables/toggle_verbs); the appliance lane sends the bool it left when that changed.
// Game thread.
void OnApplianceVerb(void* appliance);

// Any peer: a locker's open or the drone console's action just ran on `box`
// (coop/interactables/toggle_verbs); the box lane sends the `opened` it left when that changed.
// Game thread.
void OnDoorBoxVerb(void* box);

// Any peer: a lid's open or close just ran on `swinger` (coop/interactables/toggle_verbs); the
// container lane sends the `opened` it left when that changed. Game thread.
void OnContainerVerb(void* swinger);

// Any peer: an oven's fix() just ran on `oven` (coop/interactables/toggle_verbs); the oven lane
// sends the `fixed` it left when that changed. Game thread.
void OnOvenVerb(void* oven);

// Whether the light group lane's own apply is running on `root` now: a client's copy of a group
// refuses every runTrigger but that one. Game thread.
bool ApplyingLightGroup(void* root);

// HOST-only: snapshot the FULL current state (open AND closed / on AND off) of
// every indexed instance (all channels) to a freshly connected client `peerSlot`.
// A joiner loads its own save, so a host-turned-OFF switch (from a saved/default
// ON) must be pushed too -- the receiver idempotently skips already-matching ones. Each open lid's
// place follows (coop/interactables/swinger_join_pose). Called from the net-pump connect edge.
// Game thread.
void QueueConnectBroadcastForSlot(int peerSlot);

// Per-tick retry pump for deferred applies (instances still streaming in). No-op
// when nothing is deferred; otherwise THROTTLED per channel. Call every net-pump
// tick on the game thread.
void Tick();

// Session teardown: clear every channel's per-session dedup + pending state.
void OnDisconnect();

}  // namespace coop::interactable_sync
