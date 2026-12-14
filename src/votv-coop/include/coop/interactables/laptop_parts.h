// coop/interactables/laptop_parts.h -- the base PC's five cabled parts (the case, keyboard, mouse, ZIP slot and speaker),
// one host-owned assembly.
//
// The parts are child actors of laptop_C, which the prop lanes give no element id, so this lane carries them as a group.
// The host simulates them: its own grab is the game's, and a client's grab, release or throw is an intent the host judges
// (living sender, reach, the part free, the puppet's own use trace) and runs on the puppet's physics handle, driven from
// the puppet's synced aim. The cables are bound to the parts' rigid bodies, and a held part's target is kept within its
// cable (ue_wrap/devices/laptop_equipment).
//
// The host sends the layout (all five poses and their holders) when a part's hold starts, as a pose stream while one is
// held or still moving after a release, a throw or the cables' bind, and to a joiner at its world-ready edge. A client's
// copies are parked (no simulation) and placed from the layout; a Blueprint's SetSimulatePhysics on a parked copy is
// refused. docs/base-computer.md, "The wired equipment". Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct LaptopEquipmentStatePayload;
struct LaptopEquipmentIntentPayload;
struct LaptopEquipmentAnswerPayload;
}

namespace coop::laptop_parts {

// The host's watch, cable bind and pose stream; a client's apply of the latest layout. Every frame.
void Tick(net::Session& session);
// HOST: the layout to a slot that announced its world (connect_replay).
void OnPeerWorldReady(int slot);
// The receive paths (event_dispatch_state), each checked for size and sender before the call.
void OnState(const net::LaptopEquipmentStatePayload& state);
void OnIntent(net::Session& session, uint8_t slot, const net::LaptopEquipmentIntentPayload& intent);
void OnAnswer(const net::LaptopEquipmentAnswerPayload& answer);
void OnPeerLeft(int slot);
void OnDisconnect();

// CLIENT: the use and fire presses (trash_use_intercept). WantsClientUse says the press is this lane's, so the game's own
// refusal is suppressed; ClientUse and ClientThrow send the intent and return true when they took the press.
bool WantsClientUse(void* player);
bool ClientUse(net::Session& session, void* player);
bool ClientThrow(net::Session& session);

// Who holds the part `actor` is (a slot), or -1 for a free part or no part: the host's own reading, a client's from the
// layout.
int HolderOf(void* actor);

// For the drill (coop/dev/laptop_part_drill). CLIENT: a hold asked or granted; a layout applied; a received layout not
// applied yet; the part the host's last answer granted (-1 for none); how many applied layouts showed `part` held; the
// last answer of any request (its request and held flag, false before one); whether the parked copies' SetSimulatePhysics
// refusal is armed. HOST: whether the pose stream runs, and how many samples it has sent in all; whether a client's
// synced aim from its puppet reaches `part`.
bool ClientHasRequestedHold();
bool ClientHasLayout();
bool ClientLayoutPending();
int ClientHeldPart();
uint32_t ClientHeldLayouts(uint8_t part);
bool ClientLastAnswer(uint16_t& request, bool& held);
bool ClientParkGuardArmed();
bool HostStreaming();
uint32_t HostStreamSamples();
bool ClientUseTraceHitsPart(uint8_t slot, uint8_t part);

}  // namespace coop::laptop_parts
