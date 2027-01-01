// coop/interactables/laptop_camera.h -- the cameras of the base's laptop are one for everyone: the camera picked last
// on the laptop is lit on every peer, and a camera turned, zoomed or renamed there is so for everyone.
//
// The laptop's one user holds the "laptop" claim. After the game's own setCam, setAngle, addAngle and name box commit
// it says what it did, paced, one waiting word a subject. The host admits a report from the holder, or from the last
// while nobody holds the PC, judges it from a queue per sender, writes what passes and answers with what it has then:
// everyone, or the sender alone when nothing was admitted. A client keeps the host's word, applies it when the camera
// is here and again after its load, and lets it wait while its own report is owed or unanswered. A camera is told per
// actor, so one that takes another key or is born again is told again. A host with no guest keeps the game's own way.
// Late join: every camera's word, then the lit key. MTA keeps an occupant's aim on the element with the seat checked
// and answers a refused change with the server's value:
// reference/mtasa-blue/Server/mods/deathmatch/logic/packets/CVehiclePuresyncPacket.cpp:107-115,653-665 and
// reference/mtasa-blue/Server/mods/deathmatch/logic/CGame.cpp:2777-2796.

#pragma once

#include "coop/session/disconnect_edge.h"

#include <cstdint>
#include <string>

namespace coop::net {
class Session;
struct LaptopCameraPayload;
}  // namespace coop::net

namespace coop::laptop_camera {

// Registers the watches and the camera index and world-change listeners, and keeps the session for the
// receive paths. Called every pump tick: each registration is latched, and a watch the gate refused stays refused for
// the process, said once. Game thread.
void Install(coop::net::Session* session);

// Both roles: says the refusals of the window and takes from the word queues what their pace allows, with or without
// the claim by then. Once per pump tick, BEFORE device_occupancy::Tick. Game thread.
void Tick(coop::net::Session& session);

// Host: a client's report from the wire, its length already checked by the dispatcher. Game thread.
void OnReport(coop::net::Session& session, const coop::net::LaptopCameraPayload& payload, uint8_t senderSlot);

// Client: the host's word from the wire, its length already checked by the dispatcher. Game thread.
void OnState(coop::net::Session& session, const coop::net::LaptopCameraPayload& payload, uint8_t senderSlot);

// Host: the joiner's seed. Picks the host made alone are applied to its cameras first. Game thread.
void QueueConnectBroadcastForSlot(int peerSlot);

// Host: the slot's player left; a later occupant inherits nothing of it. Game thread.
void OnPeerLeft(int slot);

// SessionEnd forgets everything. LastPeerLeft (a host whose last guest left, its session living on) keeps which camera
// is lit. Game thread.
void OnDisconnect(coop::subsystems::DisconnectEdge edge);

namespace dev {   // the laptop camera drill reads these; counted always
struct Reads {
    uint32_t judged = 0;   // HOST: reports judged
    uint32_t applied = 0;  // CLIENT: words of the host taken here
    uint32_t waiting = 0;  // words still under way: HOST, its own and the reports not judged; CLIENT, its reports not
                           // sent or not answered and the changes held for a key
};
Reads Read();
std::wstring LitKey();  // the key every indexed camera's light follows; empty for none
bool JoinWordApplied(const std::wstring& key);  // CLIENT: the join's word for this camera reached the camera here
uint32_t HeldForKey();  // CLIENT: picks and changes waiting for their camera's key
}  // namespace dev

}  // namespace coop::laptop_camera
