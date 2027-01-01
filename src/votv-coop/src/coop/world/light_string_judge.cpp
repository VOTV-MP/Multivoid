// coop/world/light_string_judge.cpp -- the rules a guest's string passes before the host hangs it. See
// coop/world/light_string_sync.h.
//
// MTA's server checks a client's request to act before it changes anything and refuses the attempt when a check fails
// (Packet_Vehicle_InOut, CGame.cpp:3018). Here the request is the points and whether the string has no light; the host
// builds the string itself from the checked values.

#include "coop/world/light_string_rules.h"  // Refusal

#include "light_string_internal.h"

#include "coop/element/intent_authority.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/hand_spend.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_key_index.h"

#include "ue_wrap/actors/light_string.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/keyed_objects.h"

#include <algorithm>

namespace coop::light_string_sync::detail {
namespace {

namespace E  = ue_wrap::engine;
namespace LS = ue_wrap::light_string;
namespace KI = coop::prop_key_index;

constexpr float kMaxStepCm = 520.f;    // the item's maxLength is 500 between clicks; a point stands 5 off its wall
constexpr float kLayReachCm = 3000.f;  // the last click may be far behind: a string is ended from anywhere

float DistSq(const FVector& a, const FVector& b) {
    return (a.X - b.X) * (a.X - b.X) + (a.Y - b.Y) * (a.Y - b.Y) + (a.Z - b.Z) * (a.Z - b.Z);
}

size_t Standing() {
    std::vector<void*> all;
    ListNow(all);
    return static_cast<size_t>(std::count_if(all.begin(), all.end(), [](void* o) { return LS::IsFinished(o); }));
}

}  // namespace

bool InReach(coop::net::Session& s, int slot, const std::vector<FVector>& points, float reachCm) {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(slot));
    FVector body{};
    if (points.empty() || !rp || !rp->valid() || !E::TryGetActorLocation(rp->GetActor(), body)) return false;
    const FVector* near = nullptr;
    for (const FVector& p : points)
        if (!near || DistSq(p, body) < DistSq(*near, body)) near = &p;
    return static_cast<bool>(
        coop::element::IntentTarget::ForClientIntent(s, static_cast<uint8_t>(slot), reachCm).AuthorizeSegment(*near, *near));
}

Refusal JudgeLay(coop::net::Session& s, int slot, const String& in, const std::string& maker, size_t standing) {
    for (size_t i = 1; i < in.points.size() && !dev::RedIs(dev::Red::Step); ++i)
        if (DistSq(in.points[i - 1], in.points[i]) > kMaxStepCm * kMaxStepCm) return Refusal::Step;
    // The hold the ask was sent from is ahead of it on the one ordered lane, and may still wait for its pacing. One hold
    // hangs one string.
    const auto sender = static_cast<uint8_t>(slot);
    coop::hand_item::ApplyOwedNow(s, sender);
    if (!dev::RedIs(dev::Red::Held) && !coop::hand_spend::Spend(sender, in.noLight ? kNoLightClass : kLitClass, 1))
        return Refusal::NotHeld;
    if (!dev::RedIs(dev::Red::Reach) && !InReach(s, slot, in.points, kLayReachCm)) return Refusal::Reach;
    if (maker.empty()) return Refusal::NoIdentity;
    if (!dev::RedIs(dev::Red::Share) && standing >= kMaxShare) return Refusal::Share;
    if (Standing() >= kMaxStrings) return Refusal::Full;
    if (dev::RedIs(dev::Red::Key)) return Refusal::kCount;
    // The game keeps one registry of keys: a string may not take another thing's, and a registry that cannot say is a no.
    if (!ue_wrap::keyed_objects::Available()) return Refusal::KeyUnread;
    if (ue_wrap::keyed_objects::Resolve(in.key.c_str())) return Refusal::KeyTaken;
    const KI::Read held = KI::AnotherHolder(in.key, nullptr);
    if (held == KI::Read::Pending) return Refusal::KeyUnread;
    if (held != KI::Read::Miss) return Refusal::KeyTaken;
    return Refusal::kCount;
}

}  // namespace coop::light_string_sync::detail

namespace coop::light_string_sync {

const char* RefusalName(Refusal why) {
    switch (why) {
        case Refusal::Budget: return "past the sender's budget";
        case Refusal::TooMany: return "more points than the host takes from a guest";
        case Refusal::Step: return "two points are too far apart";
        case Refusal::NotHeld: return "no unspent string of lights of that kind in the sender's hand";
        case Refusal::Reach: return "out of the sender's reach";
        case Refusal::NoIdentity: return "the sender has no identity here";
        case Refusal::Share: return "its player has hung the most strings";
        case Refusal::Full: return "too many strings hang";
        case Refusal::KeyTaken: return "its key is another thing's";
        case Refusal::KeyUnread: return "the game's keys could not be asked";
        case Refusal::NotMade: return "the host could not make it";
        case Refusal::NotEnded: return "the host could not end it";
        case Refusal::Malformed: return "a malformed ask";
        case Refusal::kCount: break;
    }
    return "?";
}

}  // namespace coop::light_string_sync
