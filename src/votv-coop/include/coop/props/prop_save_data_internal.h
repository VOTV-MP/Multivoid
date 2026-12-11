// coop/props/prop_save_data_internal.h -- what the record lane's two files give each other: prop_save_data.cpp (the codec, the
// park, the apply, the retry register) and prop_save_data_lane.cpp (the send half: the per-slot routing through the feeder, the
// lane's operations for it, and the bulk sink). Not an API: only those files include it. Game thread unless said.

#pragma once

#include "coop/props/record_feeder.h"

#include <cstdint>
#include <string>
#include <vector>

namespace coop::net { class Session; }

namespace coop::prop_save_data::internal {

// The record lane's capture, split from its send: the actor's own getData, built into the lane's body. False when it fails.
bool CaptureBody(void* actor, const std::wstring& key, std::vector<uint8_t>& body);

// The next assembly id of this sender's blobs.
uint32_t NextBlobSeq();

// The key a body names, read off its head without parsing the record; empty when the head is ill-formed.
std::wstring HeadKey(const std::vector<uint8_t>& b);

// A refused send goes on the retry register under (key, slot): -1 is a refused broadcast.
void NoteRefused(const std::wstring& key, int peerSlot);

// Sends the body to every ready peer (peerSlot < 0) or to one slot, small or through the feeder (`kept`: a body to send as it is, not
// rebuilt from the live prop). False when the transport refused
// a send (it is on the retry register then) or the body is over the lane's bound.
bool SendBody(coop::net::Session* s, int peerSlot, const std::wstring& key, const std::vector<uint8_t>& body,
              const coop::props::record_feeder::Kept* kept = nullptr);

// The session ended: the over-bound keys said once start again.
void ResetSaid();

// True when every slot a publish of this key would reach already holds it in its feeder (it is marked dirty again there): the
// caller need not capture it.
bool AllHeld(coop::net::Session* s, int peerSlot, const std::wstring& key);

}  // namespace coop::prop_save_data::internal
