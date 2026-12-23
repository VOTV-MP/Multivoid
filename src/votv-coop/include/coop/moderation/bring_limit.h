// coop/moderation/bring_limit.h -- how often the guests may bring one player: once in kGapSeconds, counted by the
// target over all of them, so two friends cannot take turns. The host has no limit and its brings are not counted.
// Engine-free: time is a parameter. Game thread.

#pragma once

#include <string_view>

namespace coop::moderation::bring_limit {

inline constexpr long long kGapSeconds = 30;

// The seconds since a guest last brought `targetId` when that is under kGapSeconds, or -1 when a guest may bring
// them now.
long long TooSoon(std::string_view targetId, long long now);

// A guest's bring of `targetId` that happened.
void Note(std::string_view targetId, long long now);

// The session's end, or its last peer gone: nobody is remembered.
void OnDisconnect();

}  // namespace coop::moderation::bring_limit
