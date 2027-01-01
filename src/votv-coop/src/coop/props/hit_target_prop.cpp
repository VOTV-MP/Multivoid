// coop/props/hit_target_prop.cpp -- see coop/props/hit_target_prop.h.

#include "coop/props/hit_target_prop.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/player/hit_intent.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/active_drive.h"
#include "coop/props/child_prop_break.h"
#include "coop/props/copy_lock.h"
#include "coop/props/prop_damage_gate.h"
#include "coop/props/prop_drive_host.h"
#include "coop/props/prop_drive_stream.h"   // IsParked: a row moves the copy
#include "coop/props/prop_syncer_host.h"
#include "coop/props/prop_throw.h"

#include "ue_wrap/actors/int_objects.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/prop_pry.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/obj_keyed_cache.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"

#include <cstdint>
#include <cstring>
#include <string>

namespace coop::hit_target_prop {
namespace {

namespace EL = coop::element;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
using ue_wrap::FVector;

// Each swing is said; a session's first kMaxSaid lines of each side are, the rest are not.
constexpr int kMaxSaid = 20;

int  g_sentSaid = 0;
int  g_electedSaid = 0;
int  g_convergedSaid = 0;
int  g_ownSaid = 0;
bool g_unboundSaid = false;
uint32_t g_converged = 0;

// Developer red arm: the host takes no prop as a target, so it elects no swinger and drives its own copy instead.
bool RefusesProps() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::hit_intent_refuse_prop);
    return s;
}

// Developer red arm: a client's swing at a level building's own prop asks the host nothing.
bool WithholdsChildAsk() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::child_prop_swing_ask_off);
    return s;
}

// [dev] the own-health drill's reds: "host" leaves the damage off the host's copy, "keep" lets a client's grunt die.
const std::string& OwnHealthOff() {
    static const std::string s = coop::config::ResolveEnum(::coop::config_registry::rows::own_health_off);
    return s;
}

// A prop whose health only its own addDamage lowers.
enum class OwnHealth : uint8_t { None, Fish, Grunt };
OwnHealth OwnHealthOf(void* prop) {
    static ue_wrap::ObjKeyedCache<OwnHealth, 24> s_kinds;
    void* const cls = prop ? R::ClassOf(prop) : nullptr;
    if (!cls) return OwnHealth::None;
    if (const OwnHealth* held = s_kinds.Find(cls)) return *held;
    OwnHealth kind = OwnHealth::None;
    for (void* k = cls; k && kind == OwnHealth::None; k = R::SuperStructOf(k)) {
        if (R::NameEquals(R::NameOf(k), L"prop_fish_C")) kind = OwnHealth::Fish;
        else if (R::NameEquals(R::NameOf(k), L"prop_grunt_C")) kind = OwnHealth::Grunt;
    }
    return s_kinds.Insert(cls, kind);
}

// HOST: the hits' damage on the host's copy, from the sender's puppet. How many ran.
int TakeOwnDamage(uint32_t eid, uint8_t slot, const coop::net::HitIntentPayload& judged, uint8_t hits) {
    if (OwnHealthOff() == "host") return 0;
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(slot);
    void* const body = rp && rp->valid() ? rp->GetActor() : nullptr;
    const FVector at{judged.hitLoc[0], judged.hitLoc[1], judged.hitLoc[2]};
    const FVector impact{judged.impact[0], judged.impact[1], judged.impact[2]};
    int ran = 0;
    for (uint8_t i = 0; i < hits; ++i) {
        void* const prop = HostTarget(eid);   // asked again: a hit may have ended it
        if (!prop || !ue_wrap::int_objects::InvokeAddDamage(prop, body, judged.damage, at, impact)) break;
        ++ran;
    }
    return ran;
}

// A parameter's storage in the call: the caller's, for an out or reference parameter, else the frame's own slot.
const uint8_t* ParamBytes(const sg::Call& c, int32_t offset) {
    if (offset < 0 || !c.locals) return nullptr;
    const uint8_t* const out = sg::OutParamPtr(c, offset);
    return out ? out : c.locals + offset;
}

// The live prop an element id names, whatever the developer red arm says.
void* LiveProp(uint32_t eid) {
    void* actor = EL::LivePropActor(static_cast<EL::ElementId>(eid));
    return actor && ue_wrap::prop::IsDescendantOfProp(actor) ? actor : nullptr;
}

}  // namespace

uint32_t ClientClaim(const sg::Call& c, coop::hit_intent::Swing& swing, bool swung) {
    if (!c.object || !ue_wrap::prop::IsDescendantOfProp(c.object)) return EL::kInvalidId;

    if (!coop::hit_intent::ReadLocalSwing(c, swing)) return EL::kInvalidId;
    const bool authored = coop::props::prop_damage_gate::AuthoredHere(c.object);
    if (authored && (OwnHealthOf(c.object) == OwnHealth::None || OwnHealthOff() == "host")) return EL::kInvalidId;

    // The element the actor is bound to, O(1): a host element is the claim, a client's own row is refused by the host's
    // type check.
    const EL::ElementId eid = EL::Registry::Get().EidForActor(c.object);
    if (eid == EL::kInvalidId) {
        // A level building's own prop has no element on any machine: a swing at one is asked of the host by its class and
        // portable key. A shot's call is not: the host judges the ask as a swing of the held item.
        if (swung && !WithholdsChildAsk() && coop::child_prop_break::AskHit(c.object, swing.damage, swing.hitLoc))
            return coop::hit_intent::kClaimedUnsent;
        if (!g_unboundSaid) {
            g_unboundSaid = true;
            UE_LOGI("hit_target_prop: a swing at a prop not yet bound to the host's is lost");
        }
        return coop::hit_intent::kClaimedUnsent;
    }
    // A copy this client authors already moves as its own: the host is told the damage, and elects nobody.
    if (authored) {
        swing.seq = 0;
        return static_cast<uint32_t>(eid);
    }
    // The hit's own call runs next, on a free body. Under a row that moves the copy a hit moves nothing, as with a parked
    // copy, and the row keeps its lock.
    if (!coop::prop_drive_stream::IsParked(c.object)) coop::copy_lock::Unlock(c.object, "a hit of this player's");
    swing.seq = coop::prop_throw::MintFor(c.object, /*swing=*/true);
    return static_cast<uint32_t>(eid);
}

void SpareCopy(const sg::Call& c) {
    if (OwnHealthOf(c.object) != OwnHealth::Grunt || OwnHealthOff() != "0") return;
    if (EL::Registry::Get().EidForActor(c.object) == EL::kInvalidId) return;
    static R::ParamOffset s_actor(L"actor");
    static R::ParamOffset s_damage(L"damage");
    static R::InstanceOffset s_health(L"health");
    const uint8_t* const actorAt = ParamBytes(c, s_actor.Of(c.function));
    const uint8_t* const damageAt = ParamBytes(c, s_damage.Of(c.function));
    const int32_t off = s_health.Of(c.object);
    if (!actorAt || !damageAt || off < 0) return;   // each offset says its own miss
    void* actor = nullptr;
    float damage = 0.f;
    std::memcpy(&actor, actorAt, sizeof(actor));
    std::memcpy(&damage, damageAt, sizeof(damage));
    if (!coop::players::Registry::Get().IsLocal(actor) && coop::props::prop_damage_gate::AuthoredHere(c.object)) return;
    // The call takes it off again: the copy keeps the health it had, so neither the blow nor a light bump after it ends it.
    if (damage > 0.f) *reinterpret_cast<float*>(static_cast<char*>(c.object) + off) += damage;
}

void NoteSent(uint32_t eid, float damage, uint16_t seq) {
    if (g_sentSaid >= kMaxSaid) return;
    ++g_sentSaid;
    UE_LOGI("hit_target_prop: sent eid=%u seq=%u dmg=%.1f", static_cast<unsigned>(eid), static_cast<unsigned>(seq),
            static_cast<double>(damage));
}

void NoteUnsent(void* actor) { coop::prop_throw::Abandon(actor); }

void* HostTarget(uint32_t eid) {
    return LiveProp(eid);
}

bool HostApply(uint32_t eid, uint8_t slot, const coop::net::HitIntentPayload& judged, const char*& why, uint8_t hits) {
    why = kWhyNoElection;
    void* prop = HostTarget(eid);
    if (!prop) return false;
    // The dev red refuses at the election, where a real refusal lands, so its host row (OnRefused) runs too.
    if (RefusesProps()) {
        why = "the dev row refuses every prop's election";
        return false;
    }
    // The swing is a player moving a prop, as a throw is: the swinger becomes the prop's syncer, and the syncer's
    // copy, its shove and its break stand. The host applies no damage of its own but below. The judge has passed the struck
    // point's reach from the eye; this passes its distance from the prop, a prop's size and not a body's.
    FVector at{};
    if (!ue_wrap::engine::TryGetActorLocation(prop, at)) return false;
    const float dx = judged.hitLoc[0] - at.X, dy = judged.hitLoc[1] - at.Y, dz = judged.hitLoc[2] - at.Z;
    if (!(dx * dx + dy * dy + dz * dz <= kPropTargetRadiusCm * kPropTargetRadiusCm)) {   // false for a NaN too
        why = "the struck point is off the prop";
        return false;
    }
    // A fixture piece still static (the secret wall) breaks by its health: the swing's damage runs on the host's copy,
    // whose break reaches every copy as its joints (coop/props/prop_pry_sync), and no copy is elected. Only that one:
    // doDamage does nothing for a piece already loose, and a radiator or a security TV override it with an empty body,
    // so a swing at any of those moves the prop like any other and takes the election below.
    // [dev] the jointed damage drill's reds: 1 leaves the branch out, forced puts every jointed prop in it.
    static const std::string red = coop::config::ResolveEnum(coop::config_registry::rows::jointed_damage_off);
    const ue_wrap::prop_pry::Kind kind = ue_wrap::prop_pry::KindOf(prop);
    const bool fixture = kind == ue_wrap::prop_pry::Kind::Fixture && ue_wrap::prop::IsStatic(prop);
    if (red != "1" && (fixture || (red == "forced" && ue_wrap::prop_pry::HasJoints(kind)))) {
        const bool ran = ue_wrap::prop_pry::CallDoDamage(prop, judged.damage);
        UE_LOGI("hit_target_prop: slot %u's swing at jointed eid=%u: %.1f damage on the host's copy (ran=%d)",
                static_cast<unsigned>(slot), static_cast<unsigned>(eid), judged.damage, ran ? 1 : 0);
        why = kWhyNoDamage;
        return ran;
    }
    const bool own = OwnHealthOf(prop) != OwnHealth::None;
    if (own) {
        const int ran = TakeOwnDamage(eid, slot, judged, hits);
        if (g_ownSaid < kMaxSaid) {
            ++g_ownSaid;
            UE_LOGI("hit_target_prop: slot %u's hit at eid=%u: %d of %u x %.1f damage ran on the host's copy",
                    static_cast<unsigned>(slot), static_cast<unsigned>(eid), ran, static_cast<unsigned>(hits),
                    static_cast<double>(judged.damage));
        }
        if (ran == 0) {
            why = kWhyNoDamage;
            return false;
        }
        // No sequence: the sender authors its copy already. Gone: there is nothing left to move.
        if (judged.seq == 0 || HostTarget(eid) != prop) return true;
    }
    // The copy starts from the host's own place for the prop, as a throw's mark does, never from a point the client named.
    const float loc[3] = {at.X, at.Y, at.Z};
    if (!coop::prop_syncer_host::ElectSyncer(prop, slot, judged.seq, loc, coop::active_drive::NowMs(),
                                             /*reachJudged=*/true)) {
        if (!own) return false;
        OnRefused(eid);   // the damage stands; only the shove is the host's to bring back
        return true;
    }
    if (g_electedSaid < kMaxSaid) {
        ++g_electedSaid;
        UE_LOGI("hit_target_prop: elected slot %u for eid=%u seq=%u", static_cast<unsigned>(slot),
                static_cast<unsigned>(eid), static_cast<unsigned>(judged.seq));
    }
    return true;
}

void OnRefused(uint32_t eid) {
    void* prop = LiveProp(eid);
    if (!prop) return;
    // A prop a row already streams (a host verb's, or another client's election) is converged by that row.
    if (coop::prop_drive_host::ContextOf(prop, eid).open) return;
    // The host's own copy, driven from where it rests: the swinger's shoved copy parks to the stream and is released at
    // its End. An unclaimed row ends at rest, which a claimed one would not.
    coop::prop_drive_host::Coast(prop, "a refused swing");
    // Coast opens nothing for a prop in a hand, a class the wire does not express or an actor with no element id.
    if (!coop::prop_drive_host::ContextOf(prop, eid).open) return;
    ++g_converged;
    if (g_convergedSaid < kMaxSaid) {
        ++g_convergedSaid;
        UE_LOGI("hit_target_prop: a refused swing at eid=%u -- the host streams the prop's own pose (#%u)",
                static_cast<unsigned>(eid), g_converged);
    }
}

void OnDisconnect() {
    g_sentSaid = 0;
    g_electedSaid = 0;
    g_convergedSaid = 0;
    g_ownSaid = 0;
    g_converged = 0;
    g_unboundSaid = false;
}

}  // namespace coop::hit_target_prop
