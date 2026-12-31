// coop/props/hit_target_prop.cpp -- see coop/props/hit_target_prop.h.

#include "coop/props/hit_target_prop.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/player/hit_intent.h"
#include "coop/props/active_drive.h"
#include "coop/props/child_prop_break.h"
#include "coop/props/copy_lock.h"
#include "coop/props/prop_damage_gate.h"
#include "coop/props/prop_drive_host.h"
#include "coop/props/prop_drive_stream.h"   // IsParked: a row moves the copy
#include "coop/props/prop_syncer_host.h"
#include "coop/props/prop_throw.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/prop_pry.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"

#include <cstdint>
#include <string>

namespace coop::hit_target_prop {
namespace {

namespace EL = coop::element;
namespace sg = ue_wrap::script_gate;
using ue_wrap::FVector;

// Each swing is said; a session's first kMaxSaid lines of each side are, the rest are not.
constexpr int kMaxSaid = 20;

int  g_sentSaid = 0;
int  g_electedSaid = 0;
int  g_convergedSaid = 0;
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

// A prop whose hits the host alone runs: the log that gives a present for every fifty, six a day, and the gray boars, whose
// health is the host's (coop/world/spawn_authority).
bool CountsHits(void* prop) {
    namespace R = ue_wrap::reflection;
    const R::FName& cls = R::NameOf(R::ClassOf(prop));
    return R::NameEquals(cls, L"prop_shitlog_C") || R::NameEquals(cls, L"grayboar_C") || R::NameEquals(cls, L"grayboar_overcharged_C");
}

// CLIENT: the thud the present log makes at a hit, which its own refused body would have played.
void PlayThud(void* prop) {
    const int32_t off = ue_wrap::reflection::FindPropertyOffset(ue_wrap::reflection::ClassOf(prop), L"shitlog");
    void* const audio = off >= 0 ? *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(prop) + off) : nullptr;
    if (!audio || !ue_wrap::reflection::IsLive(audio)) return;
    ue_wrap::ParamFrame f(ue_wrap::reflection::FindDispatchFunctionCached(ue_wrap::reflection::ClassOf(audio), L"Play"));
    if (f.valid() && f.Set<float>(L"StartTime", 0.f)) ue_wrap::Call(audio, f);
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
    if (coop::props::prop_damage_gate::AuthoredHere(c.object)) return EL::kInvalidId;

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
    if (CountsHits(c.object)) {   // nothing moves here: no lock, no sequence
        PlayThud(c.object);
        return static_cast<uint32_t>(eid);
    }
    // The hit's own call runs next, on a free body. Under a row that moves the copy a hit moves nothing, as with a parked
    // copy, and the row keeps its lock.
    if (!coop::prop_drive_stream::IsParked(c.object)) coop::copy_lock::Unlock(c.object, "a hit of this player's");
    swing.seq = coop::prop_throw::MintFor(c.object, /*swing=*/true);
    return static_cast<uint32_t>(eid);
}

void NoteSent(uint32_t eid, float damage, uint16_t seq) {
    if (g_sentSaid >= kMaxSaid) return;
    ++g_sentSaid;
    UE_LOGI("hit_target_prop: sent eid=%u seq=%u dmg=%.1f", static_cast<unsigned>(eid), static_cast<unsigned>(seq),
            static_cast<double>(damage));
}

bool HostRuns(void* actor) { return actor && CountsHits(actor); }

void NoteUnsent(void* actor) { coop::prop_throw::Abandon(actor); }

void* HostTarget(uint32_t eid) {
    return LiveProp(eid);
}

bool HostApply(uint32_t eid, uint8_t slot, const coop::net::HitIntentPayload& judged, const char*& why) {
    why = kWhyNoElection;
    void* prop = HostTarget(eid);
    if (!prop) return false;
    // The dev red refuses at the election, where a real refusal lands, so its host row (OnRefused) runs too.
    if (RefusesProps()) {
        why = "the dev row refuses every prop's election";
        return false;
    }
    // The swing is a player moving a prop, as a throw is: the swinger becomes the prop's syncer, and the syncer's
    // copy, its shove and its break stand. The host applies no damage of its own. The judge has passed the struck
    // point's reach from the eye; this passes its distance from the prop, a prop's size and not a body's.
    FVector at{};
    if (!ue_wrap::engine::TryGetActorLocation(prop, at)) return false;
    const float dx = judged.hitLoc[0] - at.X, dy = judged.hitLoc[1] - at.Y, dz = judged.hitLoc[2] - at.Z;
    if (!(dx * dx + dy * dy + dz * dz <= kPropTargetRadiusCm * kPropTargetRadiusCm)) {   // false for a NaN too
        why = "the struck point is off the prop";
        return false;
    }
    if (CountsHits(prop)) {
        ue_wrap::ParamFrame f(ue_wrap::reflection::FindDispatchFunctionCached(ue_wrap::reflection::ClassOf(prop), L"addDamage"));
        why = "the host's copy took no hit";
        return f.valid() && f.Set<float>(L"damage", judged.damage) && ue_wrap::Call(prop, f);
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
    // The copy starts from the host's own place for the prop, as a throw's mark does, never from a point the client named.
    const float loc[3] = {at.X, at.Y, at.Z};
    if (!coop::prop_syncer_host::ElectSyncer(prop, slot, judged.seq, loc, coop::active_drive::NowMs(),
                                             /*reachJudged=*/true)) return false;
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
    g_converged = 0;
    g_unboundSaid = false;
}

}  // namespace coop::hit_target_prop
