// coop/permissions/permissions_cases_moderators.cpp -- the checks of coop/permissions/moderators.h: who counts as
// a moderator over a user's own entry, a group, a wildcard and the default group, and the order a crematorium
// trip's questions are asked in.

#include "coop/permissions/moderators.h"
#include "coop/permissions/permissions_selftest.h"

#include <cstdint>
#include <initializer_list>
#include <string>
#include <utility>

namespace coop::permissions {
namespace {

namespace M = moderators;

constexpr int64_t kNow = 1'000'000;

std::string Id(char c) { return std::string(32, c); }

void Set(Model& m, HolderKind kind, const std::string& who, const char* key, bool value = true, int64_t expiry = 0) {
    Node n;
    n.key = key;
    n.value = value;
    n.expiry = expiry;
    m.SetNode(kind, who, n);
}

// Whether the player `id` of `m` is a moderator, as the host asks it.
bool Is(const Model& m, const std::string& id) {
    Checker c(m);
    const auto his = c.Get(id, ContextSet(), kNow);
    const auto stranger = c.Get(std::string(), ContextSet(), kNow);
    return M::Moderates(*his, *stranger);
}

void OwnCases(CheckSink& sink) {
    Model m;
    sink.Check(!Is(m, Id('1')), "moderators: a player the host said nothing about is none");
    Set(m, HolderKind::User, Id('1'), "multivoid.kick");
    Set(m, HolderKind::User, Id('2'), "multivoid.cremate");
    Set(m, HolderKind::User, Id('3'), "multivoid.tphere");
    Set(m, HolderKind::User, Id('4'), "multivoid.*");
    Set(m, HolderKind::User, Id('5'), "multivoid.mute", true, kNow - 1);
    sink.Check(Is(m, Id('1')) && Is(m, Id('2')), "moderators: an own kick or cremate makes one");
    sink.Check(!Is(m, Id('3')), "moderators: bring alone makes nobody one");
    sink.Check(Is(m, Id('4')), "moderators: a wildcard in his own file counts");
    sink.Check(!Is(m, Id('5')), "moderators: an expired yes makes nobody one");
}

void GroupCases(CheckSink& sink) {
    Model m;
    m.CreateGroup("mods");
    Set(m, HolderKind::Group, "mods", "multivoid.ban");
    Set(m, HolderKind::User, Id('1'), "group.mods");
    sink.Check(Is(m, Id('1')), "moderators: a group beside default makes one");
    Set(m, HolderKind::User, Id('2'), "group.mods");
    Set(m, HolderKind::User, Id('2'), "multivoid.ban", false);
    sink.Check(!Is(m, Id('2')), "moderators: a No over a group's yes makes him none");
}

void DefaultCases(CheckSink& sink) {
    Model m;
    Set(m, HolderKind::Group, "default", "multivoid.mute");
    sink.Check(!Is(m, Id('1')), "moderators: a right the default group gives to all protects nobody");
    m.CreateGroup("mods");
    Set(m, HolderKind::Group, "mods", "multivoid.mute");
    Set(m, HolderKind::Group, "mods", "weight.100");
    Set(m, HolderKind::User, Id('2'), "group.mods");
    sink.Check(!Is(m, Id('2')), "moderators: nor does a group that gives the same, whatever its weight");
    Set(m, HolderKind::User, Id('3'), "multivoid.mute");
    sink.Check(Is(m, Id('3')), "moderators: the same right in his own file does");

    // A right default has through a parent group is default's as much.
    Model inherited;
    inherited.CreateGroup("base");
    Set(inherited, HolderKind::Group, "base", "multivoid.kick");
    Set(inherited, HolderKind::Group, "default", "group.base");
    inherited.CreateGroup("mods");
    Set(inherited, HolderKind::Group, "mods", "multivoid.kick");
    Set(inherited, HolderKind::User, Id('1'), "group.mods");
    sink.Check(!Is(inherited, Id('1')) && !Is(inherited, Id('2')),
               "moderators: a right default inherits from a parent protects nobody either");
}

void TripCases(CheckSink& sink) {
    using M::TripStands;
    const std::string id = Id('1');
    sink.Check(M::JudgeTrip(0, false, id, true) == TripStands::Yes &&
                   M::JudgeTrip(-1, false, std::string(), true) == TripStands::Yes,
               "trip: the host's trip stands before anything about the target");
    sink.Check(M::JudgeTrip(2, false, id, true) == TripStands::CallerMayNot,
               "trip: a guest who may no longer is asked about first");
    sink.Check(M::JudgeTrip(2, true, id, true) == TripStands::TargetGuarded,
               "trip: a guest's trip of a moderator does not stand");
    sink.Check(M::JudgeTrip(2, true, std::string(), false) == TripStands::TargetGuarded,
               "trip: a guest's trip of a target with no proved id does not stand");
    sink.Check(M::JudgeTrip(2, true, id, false) == TripStands::Yes, "trip: a guest's trip of another player stands");
}

}  // namespace

void RunModeratorCases(CheckSink& sink) {
    OwnCases(sink);
    GroupCases(sink);
    DefaultCases(sink);
    TripCases(sink);
}

}  // namespace coop::permissions
