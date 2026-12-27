// coop/dev/two_hands_drill_detail.h -- what the two files of the two-hands drill share: the chat words and the slots.
// See coop/dev/two_hands_drill.h.

#pragma once

#include "ue_wrap/core/types.h"

#include <string>

namespace coop::net { class Session; }

namespace coop::dev::two_hands_drill::detail {

inline constexpr const char* kTag = "two-hands";   // the rig verdict's tag
inline constexpr int kMovingSlot = 1;
inline constexpr int kStillSlot = 2;               // the higher slot: its drive runs last on the host each tick
inline constexpr unsigned kPollTicks = 10;         // the chat history is read every this many ticks

// Queues the chat line "[two-hands] <rest>". The lines: ready (the moving hand's join is over), hold <lane key>,
// swung, verdict PASS|FAIL, invalid <who>: <why>, let go (the host, to the still hand).
void Say(const std::string& rest);

// A seen chat row holds "[two-hands] <rest>".
bool Heard(const char* rest);

// The text after "[two-hands] <rest>" of the last seen row that starts with it.
bool HeardRest(const char* rest, std::string* out);

// The host's judge (two_hands_drill_host.cpp).
void HostTick(coop::net::Session& session);
void HostReset();
void HostNotePose(int slot, const ue_wrap::FRotator& rot, void* actor);

}  // namespace coop::dev::two_hands_drill::detail
