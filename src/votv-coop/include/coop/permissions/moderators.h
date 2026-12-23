// coop/permissions/moderators.h -- who helps the host run the game: the players nobody but the host acts on, and
// the questions a crematorium trip asks on its way. Engine-free: no ue_wrap include, no logging.

#pragma once

#include "coop/permissions/resolution.h"

#include <cstdint>
#include <string_view>

namespace coop::permissions::moderators {

// Whether the player resolved as `his` is a moderator, `stranger` being what a player the host has said nothing
// about resolves to. He holds kick, ban, mute or cremate, and either a stranger does not, or the entry that
// answers is in his own file: a right the default group gives to all protects nobody, a group's entry beside it
// included, so the answer does not turn on group weights.
bool Moderates(const Resolved& his, const Resolved& stranger);

// What a crematorium trip is told when it asks again. CallerMayNot: who sent the target may no longer.
// TargetGuarded: the target is now a moderator, or cannot be told apart from one.
enum class TripStands : uint8_t { Yes, CallerMayNot, TargetGuarded };

// The order of the questions. The host's trip (a caller slot of 0 or below) answers Yes before anything about the
// target; then the caller's own right; then the target, where one with no proved id counts as guarded.
TripStands JudgeTrip(int callerSlot, bool callerMay, std::string_view targetId, bool targetGuarded);

}  // namespace coop::permissions::moderators
