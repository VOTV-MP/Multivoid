// coop/interactables/laptop_camera_client.h -- a client's side of the laptop cameras: its reports and their numbers,
// the changes kept for a camera without a key, the host's words and their apply. Private to the lane's own files. Game
// thread.

#pragma once

#include "laptop_camera_words.h"

#include <cstdint>
#include <string>

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::laptop_camera::client {

// The host's word from the wire.
void OnState(const words::Payload& p);

// This client as the player at the PC: it picked `cam`, or changed its aim or name (`bit`). Changed is true when the
// change was reported, or kept until the camera has a key.
void Pick(coop::net::Session& s, void* cam);
bool Changed(coop::net::Session& s, void* cam, uint8_t bit);
void OnLoadData(void* cam);  // the game's load wrote the save's aim and name over the host's word

void Tick(coop::net::Session& s);
void OnIndexed(coop::net::Session& s);  // both camera channels have taken the pass

void OnWorldChange();
void OnDisconnect();  // the session ended

// [dev]
uint32_t Applied();     // words of the host taken here
uint32_t HeldForKey();  // picks and changes waiting for their camera's key
uint32_t Waiting();     // those, the reports not sent and the ones not answered
bool JoinWordApplied(const std::wstring& key);

}  // namespace coop::laptop_camera::client
