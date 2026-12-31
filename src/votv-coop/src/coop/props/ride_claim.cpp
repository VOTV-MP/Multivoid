// coop/props/ride_claim.cpp -- see coop/props/ride_claim.h.

#include "coop/props/ride_claim.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/config/list_knob.h"
#include "coop/net/protocol.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/cached_obj_ref.h"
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
    static const std::string v = coop::config::ResolveString(::coop::config_registry::rows::ride_red);
    return coop::config::ListHas(v, arm);
}

// Whether the last class asked about is, or derives from, one of the names: the walk up the class chain runs when that
// class changes, not every tick. Held by pointer and name, so a dead class whose address another took is asked again.
struct LastClass {
    void* cls = nullptr;
    R::FName name{};
    bool yes = false;

    bool IsOneOf(void* actor, std::initializer_list<const wchar_t*> names) {
        void* const now = R::ClassOf(actor);
        if (!now) return false;
        const R::FName n = R::NameOf(now);
        if (now == cls && n.ComparisonIndex == name.ComparisonIndex && n.Number == name.Number) return yes;
        cls = now;
        name = n;
        yes = false;
        for (void* c = now; c && !yes; c = R::SuperStructOf(c))
            for (const wchar_t* want : names)
                if (R::NameEquals(R::NameOf(c), want)) yes = true;
        return yes;
    }
};

// The prop this player sits on and drives: by the seat's own keys, or by the paddle in its hand, which pushes whatever its
// player sits on.
void* Ridden(void* me, void* hand) {
    void* seat = nullptr;
    if (!ue_wrap::engine::ReadMainPlayerSittingOn(me, seat) || !seat || !R::IsLive(seat)) return nullptr;
    if (!ue_wrap::prop::IsDescendantOfProp(seat)) return nullptr;
    static LastClass sSeat, sPaddle;
    if (sSeat.IsOneOf(seat, {L"prop_sled_C", L"prop_seat_C", L"prop_sitSwingSeat_C"})) return seat;
    return hand && sPaddle.IsOneOf(hand, {L"prop_paddle_C"}) ? seat : nullptr;
}

// What this player's seat and beam claimed at the last tick.
struct Hold {
    ue_wrap::CachedObjRef prop;
    bool ours = false;   // HOST: no verb held its row before this player rode or held it
};
Hold g_ridden, g_beamed;
uint32_t g_passes = 0;   // [dev] Passes()

// Lets go of the prop `was` holds when neither of this tick's claims is on it: a prop sat on and held at once stays
// claimed while either lasts.
void LetGoOf(const Hold& was, void* ride, void* beam, const HostRow* host) {
    void* const prop = was.prop.Get();
    if (prop && prop != ride && prop != beam && host && was.ours && !Red("keep")) host->letGo(prop);
}

// `hold` takes `prop`, ahead of its claim. A prop that goes from the beam to the seat, or back, keeps whose row it was.
void Take(Hold& hold, const Hold& otherWas, void* prop, const HostRow* host) {
    if (hold.prop.Get() == prop) return;
    hold.prop.Set(prop);
    hold.ours = prop && host && (prop == otherWas.prop.Get() ? otherWas.ours : !host->claimed(prop));
}

}  // namespace

void* BeamHeld(void* hand) {
    static LastClass sGun;
    if (!hand || !sGun.IsOneOf(hand, {kGuns[0]})) return nullptr;
    static R::InstanceOffset sPickup{L"objectPickup"};
    const int32_t off = sPickup.Of(hand);
    void* const held = off >= 0 ? *reinterpret_cast<void**>(static_cast<uint8_t*>(hand) + off) : nullptr;
    return held && R::IsLive(held) && ue_wrap::prop::IsDescendantOfProp(held) ? held : nullptr;
}

void Tick(ClaimFn claim, const HostRow* host) {
    void* const me = coop::players::Registry::Get().Local();
    void* const hand = me ? coop::hand_item::LocalHandActor() : nullptr;
    void* const ride = me && !Red("ride") ? Ridden(me, hand) : nullptr;
    void* const beam = me && !Red("tool") ? BeamHeld(hand) : nullptr;
    LetGoOf(g_ridden, ride, beam, host);
    LetGoOf(g_beamed, ride, beam, host);
    const Hold rode = g_ridden, beamed = g_beamed;
    Take(g_ridden, beamed, ride, host);
    Take(g_beamed, rode, beam, host);
    if (ride) claim(ride, coop::net::PropSyncReason::Ride);
    if (beam) claim(beam, coop::net::PropSyncReason::Tool);
    if (me) ++g_passes;
}

uint32_t Passes() { return g_passes; }

void OnDisconnect() {
    g_ridden = Hold{};
    g_beamed = Hold{};
}

bool HandHasBeam(uint8_t slot) {
    if (Red("reach")) return false;
    for (const wchar_t* gun : kGuns)
        if (coop::hand_item::HeldClassIs(slot, gun)) return true;
    return false;
}

}  // namespace coop::ride_claim
