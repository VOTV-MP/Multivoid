// coop/interactables/washer_reach.h -- how far from its holder a pressure washer cleans, for every judge of its asks, and
// whose a drop is, for every watch of a wash.
//
// The washer (prop_waterShooter_C) throws its drops from its holder's camera at 5000 uu/s with a random 100 more
// (prop_waterShooter dump: GetForwardVector * 5000, RandomUnitVector * 100), each drop living 10 s under gravity 980. The
// farthest a drop lands on level ground is v * v / g = 5100 * 5100 / 980 = 26540 uu, well inside that life. A judge adds
// its own allowances (the target's size, the sender's pose age) on top.

#pragma once

#include "coop/element/registry.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"

namespace coop::washer_reach {

inline constexpr float kDropReachCm = 26540.f;

// CLIENT: the wash `call` runs was made by the host's copy of a drop. A washer's drop and a bucket's pour blob are sponges that
// wash what they hit; this machine's own are bound to no element, the host's copies are. The host's drop has washed the
// host's world and the result comes from there, so a watch cancels the wash here: it is not this player's. Game thread.
inline bool IsHostsDrop(const ue_wrap::script_gate::Call& call) {
    namespace R = ue_wrap::reflection;
    static R::ParamOffset s_sponge(L"sponge");
    const int32_t off = call.function && call.locals ? s_sponge.Of(call.function) : -1;
    void* const cause = off >= 0 ? *reinterpret_cast<void* const*>(call.locals + off) : nullptr;
    if (!cause || !R::IsLive(cause)) return false;
    const R::FName cls = R::NameOf(R::ClassOf(cause));
    return (R::NameEquals(cls, L"prop_sponge_p_C") || R::NameEquals(cls, L"prop_sponge_bucketPour_C")) &&
           coop::element::Registry::Get().EidForActor(cause) != coop::element::kInvalidId;
}

}  // namespace coop::washer_reach
