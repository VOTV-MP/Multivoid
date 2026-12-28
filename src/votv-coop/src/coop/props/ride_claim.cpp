// coop/props/ride_claim.cpp -- see coop/props/ride_claim.h.

#include "coop/props/ride_claim.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/protocol.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_syncer.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine_mainplayer.h"

#include <initializer_list>
#include <string>

namespace coop::ride_claim {
namespace {

namespace R = ue_wrap::reflection;

// The game's three physguns, by name: a host that has none loaded cannot walk a client's class up to the first.
constexpr const wchar_t* kGuns[] = {L"prop_physgun_C", L"prop_physgun_soft_C", L"prop_physgun_s_C"};

bool Red(const char* arm) {
    static const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::ride_red);
    return v == arm;
}

bool IsOneOf(void* actor, std::initializer_list<const wchar_t*> names) {
    for (void* c = R::ClassOf(actor); c; c = R::SuperStructOf(c))
        for (const wchar_t* n : names)
            if (R::NameEquals(R::NameOf(c), n)) return true;
    return false;
}

// The prop this player sits on and drives: by the seat's own keys, or by the paddle in its hand, which pushes whatever its
// player sits on.
void* Ridden(void* me, void* hand) {
    void* seat = nullptr;
    if (!ue_wrap::engine::ReadMainPlayerSittingOn(me, seat) || !seat || !R::IsLive(seat)) return nullptr;
    if (!ue_wrap::prop::IsDescendantOfProp(seat)) return nullptr;
    if (IsOneOf(seat, {L"prop_sled_C", L"prop_seat_C", L"prop_sitSwingSeat_C"})) return seat;
    return hand && IsOneOf(hand, {L"prop_paddle_C"}) ? seat : nullptr;
}

void* BeamHeld(void* hand) {
    if (!hand || !IsOneOf(hand, {kGuns[0]})) return nullptr;
    static R::InstanceOffset sPickup{L"objectPickup"};
    const int32_t off = sPickup.Of(hand);
    void* const held = off >= 0 ? *reinterpret_cast<void**>(static_cast<uint8_t*>(hand) + off) : nullptr;
    return held && R::IsLive(held) && ue_wrap::prop::IsDescendantOfProp(held) ? held : nullptr;
}

}  // namespace

void Tick() {
    void* const me = coop::players::Registry::Get().Local();
    if (!me) return;
    void* const hand = coop::hand_item::LocalHandActor();
    if (void* const seat = Ridden(me, hand); seat && !Red("ride")) coop::prop_syncer::Claim(seat, coop::net::PropSyncReason::Ride);
    if (void* const held = BeamHeld(hand); held && !Red("tool")) coop::prop_syncer::Claim(held, coop::net::PropSyncReason::Tool);
}

bool HandHasBeam(uint8_t slot) {
    if (Red("reach")) return false;
    for (const wchar_t* gun : kGuns)
        if (coop::hand_item::HeldClassIs(slot, gun)) return true;
    return false;
}

}  // namespace coop::ride_claim
