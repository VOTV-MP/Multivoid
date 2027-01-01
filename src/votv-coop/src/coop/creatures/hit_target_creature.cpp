// coop/creatures/hit_target_creature.cpp -- see coop/creatures/hit_target_creature.h.

#include "coop/creatures/hit_target_creature.h"

#include "coop/creatures/creature_show_host.h"  // ScopedSwing
#include "coop/creatures/family_prop.h"         // HostActorOf
#include "coop/creatures/npc_mirror_brain.h"
#include "coop/dev/erie_red.h"
#include "coop/dev/murderfur_red.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/player/hit_intent.h"
#include "coop/dev/hexpillar_red.h"  // [dev] the drill's red arms
#include "coop/world/hexpillar_sync.h"         // a basalt pillar is struck as a creature is

#include "ue_wrap/actors/int_objects.h"
#include "ue_wrap/actors/zombie.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/world/hexpillar.h"

#include <cstdint>
#include <cwchar>

namespace coop::hit_target_creature {
namespace {

namespace R  = ue_wrap::reflection;
namespace EL = coop::element;
namespace P  = ue_wrap::profile;
namespace sg = ue_wrap::script_gate;
using ue_wrap::FVector;

// The functions the zombie family's prediction played, said once each per session.
constexpr int kMaxPredicted = 4;
const wchar_t* g_predicted[kMaxPredicted] = {};
int            g_predictedCount = 0;

void SayPredicted(const wchar_t* function) {
    for (int i = 0; i < g_predictedCount; ++i)
        if (std::wcscmp(g_predicted[i], function) == 0) return;
    if (g_predictedCount < kMaxPredicted) g_predicted[g_predictedCount++] = function;
    UE_LOGI("creature_hit_intent: predicted %ls", function);
}

// The creatures whose feedback a swinger's machine plays at once: the zombie family. The fossilhound's single hit sound
// sits in a refused resume.
bool FeedbackPredicted(void* creature) {
    void* zombie = ue_wrap::object_index::ClassByName(P::name::NpcClass_Zombie);
    return zombie && R::IsDescendantOfAny(R::ClassOf(creature), &zombie, 1);
}

// The cosmetic half of a hit: the family's feedback at once, so the swing does not wait on the host.
// Source plays a melee swing's impact effect on both sides and its damage on the server alone
// (reference/source-sdk-2013/src/game/shared/hl2mp/weapon_hl2mpbasebasebludgeon.cpp:149-172), and withholds the
// server's copy of the shooter's own sounds from the shooter (reference/source-sdk-2013/src/game/shared/
// basecombatweapon_shared.cpp:1925-1930). Both halves are taken, for a swing and for a gun's hit: the striker's
// feedback is local, health and death are the host's, and the host's copy of that feedback goes to every other guest
// (creature_show_host::ScopedSwing). A hit the host refuses has already shown its feedback.
void Predict(void* mirror, const FVector& hitLoc) {
    if (!FeedbackPredicted(mirror)) return;
    if (const wchar_t* played = ue_wrap::zombie::PlayHitFeedback(mirror, hitLoc)) SayPredicted(played);
}

ActOfSwing g_actOfSwing = nullptr;

// [dev] The Erie drill's red: the claim passes a living Erie by.
bool PassedByRed(void* creature) {
    if (!coop::dev::erie_red::Is(coop::dev::erie_red::Red::NoClaim)) return false;
    void* erie = ue_wrap::object_index::ClassByName(P::name::NpcClass_ErieLive);
    return erie && R::IsDescendantOfAny(R::ClassOf(creature), &erie, 1);
}

// What the intent names: a live host Npc element of a parked family, a basalt pillar or a parked family's own prop, else
// null.
void* CreatureOf(uint32_t eid) {
    const auto id = static_cast<EL::ElementId>(eid);
    void* actor = EL::LiveActorOfType(id, EL::ElementType::Npc);
    if (!actor) {
        if (void* const pillar = coop::hexpillar_sync::HostPillar(eid)) return pillar;
        if (coop::dev::murderfur_red::Is(coop::dev::murderfur_red::Red::Claim)) return nullptr;  // [dev] red claim
        return coop::family_prop::HostActorOf(id);
    }
    return coop::npc_mirror_brain::IsParkedClass(R::ClassOf(actor)) ? actor : nullptr;
}

}  // namespace

uint32_t ClientClaim(const sg::Call& c, coop::hit_intent::Swing& swing, bool swung) {
    const bool pillar = coop::hexpillar_sync::IsMirror(c.object) && !coop::dev::hexpillar_red::Is("claim");
    if (!pillar && (!c.object || !coop::npc_mirror_brain::IsMarkedMirror(c.object) ||
                    !coop::npc_mirror_brain::IsParkedClass(R::ClassOf(c.object)) || PassedByRed(c.object)))
        return EL::kInvalidId;

    if (!coop::hit_intent::ReadLocalSwing(c, swing)) return EL::kInvalidId;
    if (swung && g_actOfSwing && g_actOfSwing(c.object)) return coop::hit_intent::kClaimedUnsent;

    const EL::ElementId eid = EL::Registry::Get().EidForActor(c.object);
    if (eid == EL::kInvalidId) return EL::kInvalidId;

    Predict(c.object, swing.hitLoc);
    return static_cast<uint32_t>(eid);
}

void SetActOfSwing(ActOfSwing act) { g_actOfSwing = act; }

void* HostTarget(uint32_t eid) { return CreatureOf(eid); }

bool JudgedByBody(void* target) {
    // [dev] red foot: the pillar is judged by its origin again, as a creature.
    return target && ue_wrap::hexpillar::IsClass(R::ClassOf(target)) && !coop::dev::hexpillar_red::Is("foot");
}

bool HostApply(uint32_t eid, const coop::net::HitIntentPayload& judged, int swinger) {
    void* creature = CreatureOf(eid);
    if (!creature) return false;
    const FVector hitLoc{judged.hitLoc[0], judged.hitLoc[1], judged.hitLoc[2]};
    const FVector impact{judged.impact[0], judged.impact[1], judged.impact[2]};
    const coop::creature_show_host::ScopedSwing swing(creature, hitLoc,
                                                      FeedbackPredicted(creature) ? swinger : -1);
    return ue_wrap::int_objects::InvokeAddDamage(creature, nullptr, judged.damage, hitLoc, impact);
}

void OnDisconnect() { g_predictedCount = 0; }

}  // namespace coop::hit_target_creature
