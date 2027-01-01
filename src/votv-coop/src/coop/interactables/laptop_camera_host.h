// coop/interactables/laptop_camera_host.h -- the host's side of the laptop cameras: it judges what the player at the PC
// says, from a queue per sender at a bounded pace, answers it, tells its own picks and changes and each camera the index
// newly holds, and seeds a joiner. Private to the lane's own files. Game thread.

#pragma once

#include "laptop_camera_words.h"

#include "coop/session/disconnect_edge.h"

#include <cstdint>

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::laptop_camera::host {

// A client's report: admitted or not as it arrives, and queued for its sender.
void OnReport(coop::net::Session& s, const words::Payload& p, uint8_t sender);

// The host as the player at the PC: it picked `cam`, or changed its aim or name (`bit`). Changed is true when the word
// went into the queue.
void Pick(coop::net::Session& s, void* cam);
bool Changed(coop::net::Session& s, void* cam, uint8_t bit);
void OnCursedTick(coop::net::Session& s, void* cam);

void Tick(coop::net::Session& s);
void OnIndexed(coop::net::Session& s);  // both camera channels have taken the pass

void QueueConnectBroadcastForSlot(coop::net::Session& s, int slot);
void OnPeerLeft(int slot);
void OnWorldChange();
void OnDisconnect(coop::subsystems::DisconnectEdge edge);

uint32_t Judged();   // [dev] reports judged
uint32_t Waiting();  // [dev] the host's own words and the reports not judged

}  // namespace coop::laptop_camera::host
