// coop/permissions/moderators.cpp -- see coop/permissions/moderators.h.

#include "coop/permissions/moderators.h"

namespace coop::permissions::moderators {
namespace {

// The acts on a person whose holder the host trusts with running the game. Bring and the co-op rules alone make
// nobody a moderator: a friend who may only bring people and turns bad stays within a moderator's reach.
constexpr const char* kActs[] = {"multivoid.kick", "multivoid.ban", "multivoid.mute", "multivoid.cremate"};

}  // namespace

bool Moderates(const Resolved& his, const Resolved& stranger) {
    for (const char* act : kActs) {
        const Decision mine = Evaluate(his, act, false);
        if (mine.value != Tristate::True) continue;
        if (Evaluate(stranger, act, false).value != Tristate::True) return true;
        if (mine.holder.rfind("user:", 0) == 0) return true;
    }
    return false;
}

TripStands JudgeTrip(int callerSlot, bool callerMay, std::string_view targetId, bool targetGuarded) {
    if (callerSlot <= 0) return TripStands::Yes;
    if (!callerMay) return TripStands::CallerMayNot;
    if (targetId.empty() || targetGuarded) return TripStands::TargetGuarded;
    return TripStands::Yes;
}

}  // namespace coop::permissions::moderators
