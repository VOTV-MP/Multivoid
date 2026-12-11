// coop/dev/shots_drill_hosted.cpp -- see coop/dev/shots_drill.h. The hosted arms' own pieces (coop/shots/shot_hosted.h): the
// item's hand row, the sonic gun's and the Erie hold's use, what the reds let through on the shooter, the sonic arm's box and
// the host's count of what it made. The arms: kavotia, igetis, doohickey (a fun gun whose body is cancelled), sonic (the
// sonic gun's blast, a box staged ahead of the shooter) and erie (the evil Erie hold's drag-off): the host must make each
// judged shot. hosted_forged reports the Erie hold's row from an empty hand: refused as no item held, and nothing made.

#include "shots_drill_detail.h"  // co-located private header (src tree, not include/)

#include "explosion_drill_source.h"  // ReadInt, WriteInt, CallHandVerb, Count (co-located private header)

#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/shots/shot_counters.h"
#include "coop/shots/shot_rows.h"

#include "ue_wrap/actors/spawner_stamp.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/component_template.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/hit_result.h"
#include "ue_wrap/world/votv_lib.h"
#include "ue_wrap/world/world_singleton.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace coop::dev::shots_drill::detail {

namespace XD = coop::dev::explosion_drill::detail;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
using Vec = ue_wrap::FVector;

namespace {

unsigned long long U(uint64_t v) { return static_cast<unsigned long long>(v); }

// The Erie hold drags off at its 100th hit (its count reaching 100): the arm sets it one short.
constexpr int kBonksBefore = 99;

// The sonic arm's box: 2 m ahead of the shooter's puppet at its height, inside the gun's own radius.
constexpr float kBoxAheadCm = 200.f;
constexpr const wchar_t* kBoxPath = L"/Game/objects/prop_box.prop_box_C";

// The target the host staged for the arm (an effect arm's box or raw food, the sonic arm's box), by its slot's serial.
ue_wrap::CachedObjRef g_target;

// Where the target was staged, and the prop elements that stood then: a cook's product is a prop born near that place.
Vec                                  g_stagedAt{};
std::vector<coop::element::ElementId> g_propsBefore;
constexpr float kCookedNearCm = 150.f;
std::wstring                          g_cookedClass;   // the class the staged raw food's cook makes

// The class `cookItem` makes of the raw food `raw` (prop_cookingFood.cpp:246-): its own `cookedClass` when set, else the class of its
// `cookedProp` row through the game's own prop table (lib_C::Prop To Object, as the dev spawn tools read a row), or, for a food row
// with no class, the prop_food_C the Blueprint spawns itself (its Label_1184 branch). Null when it resolves, else the reason.
const char* CookedClassOf(void* raw, std::wstring& out) {
    out.clear();
    void* const   rawCls = R::ClassOf(raw);
    const int32_t clsOff = R::FindPropertyOffset(rawCls, L"cookedClass");
    void*         cls    = clsOff >= 0 ? *reinterpret_cast<void**>(static_cast<uint8_t*>(raw) + clsOff) : nullptr;
    if (!cls) {
        const int32_t propOff = R::FindPropertyOffset(rawCls, L"cookedProp");
        void* const   gamemode = ue_wrap::world_singleton::Gamemode();
        if (propOff < 0 || !gamemode) return "the raw food's cookedProp or the gamemode could not be read";
        ue_wrap::votv_lib::PropObject obj;
        const R::FName row = *reinterpret_cast<const R::FName*>(static_cast<uint8_t*>(raw) + propOff);
        if (!ue_wrap::votv_lib::PropToObject(row, gamemode, obj)) return "the prop table's lookup of the cookedProp row did not run";
        cls = obj.objectClass;
        if (!cls && obj.isFood) {
            out = L"prop_food_C";
            return nullptr;
        }
    }
    if (!cls) return "neither cookedClass nor the cookedProp row names a class";
    out = R::ToString(R::NameOf(cls));
    return out.empty() ? "the cooked class has no name" : nullptr;
}

}  // namespace

const wchar_t* HandRowOf(const Spec& sp) {
    if (sp.handRow) return sp.handRow;
    static std::wstring s_row;
    static const Spec*  s_of = nullptr;
    if (s_of == &sp) return s_row.empty() ? nullptr : s_row.c_str();
    s_of = &sp;
    s_row.clear();
    void* cdo = sp.cls ? R::FindClassDefaultObject(sp.cls) : nullptr;
    static R::InstanceOffset s_name(L"name");
    const int32_t off = cdo ? s_name.Of(cdo) : -1;
    if (off >= 0) s_row = R::ToString(*reinterpret_cast<const R::FName*>(static_cast<const char*>(cdo) + off));
    if (s_row == L"None") s_row.clear();
    Info("hand row of %ls: '%ls'", sp.cls ? sp.cls : L"?", s_row.c_str());
    return s_row.empty() ? nullptr : s_row.c_str();
}

bool UseItem(const Spec& sp, void* player, void* held) {
    if (sp.use == Use::Hand) return XD::CallHandVerb(held, player, L"playerHandUse_LMB");
    if (sp.use == Use::Throw) return XD::CallHandVerb(held, player, L"playerHandUse_RMB");
    // The hold's own hit verb, at its own player, as a swing that lands on him calls it.
    if (!XD::WriteInt(held, L"bonks", kBonksBefore)) return false;
    void* fn = R::FindDispatchFunctionCached(R::ClassOf(held), L"playerHitWith");
    ue_wrap::ParamFrame f(fn);
    Vec at{};
    E::TryGetActorLocation(player, at);
    return fn && f.valid() && ue_wrap::hit_result::Write(f, L"hit", player, E::RootComponentOf(player), at) &&
           f.Set<void*>(L"player", player) && ue_wrap::Call(held, f);
}

const char* HostedShooterFault(const Spec& sp, const coop::shots::LaneCounters& now, const coop::shots::LaneCounters& base, char* text,
                               size_t n) {
    // A shot the shooter fires with its READY off plays here: that it was made here is the arm.
    if (!sp.localOnly && now.hostedOwnMade > base.hostedOwnMade) {
        std::snprintf(text, n, "a hosted shot was made on this client (%llu)", U(now.hostedOwnMade - base.hostedOwnMade));
        return text;
    }
    if (now.hostedDissolvedEarly > base.hostedDissolvedEarly) {
        std::snprintf(text, n, "a shot's local body was dissolved before the host's cue (%llu)",
                      U(now.hostedDissolvedEarly - base.hostedDissolvedEarly));
        return text;
    }
    if (now.hostedOwnRan > base.hostedOwnRan) {
        std::snprintf(text, n, "a hosted body ran on this client (%llu)", U(now.hostedOwnRan - base.hostedOwnRan));
        return text;
    }
    if (now.hostedReachRan > base.hostedReachRan) {
        std::snprintf(text, n, "the blast's overlap ran on this client (%llu)", U(now.hostedReachRan - base.hostedReachRan));
        return text;
    }
    // An effect row's own effect, refused here by what the call means: the red lets it run, and the counter says so.
    if (now.effectRefuseRan > base.effectRefuseRan) {
        std::snprintf(text, n, "the item's own effect ran on this client (%llu refused effect(s) let through)",
                      U(now.effectRefuseRan - base.effectRefuseRan));
        return text;
    }
    return nullptr;
}

Held HeldCheck(const Spec& sp, const coop::shots::LaneCounters& now, const coop::shots::LaneCounters& base, char* text, size_t n) {
    const coop::shots::Row* row = coop::shots::FindRow(sp.rowId);
    if (!row || row->hosted != coop::shots::HostedMode::Dissolve || sp.shots <= 0 || sp.refuses || sp.localOnly) return Held::Ok;
    const uint64_t held = now.hostedHeld - base.hostedHeld;
    const uint64_t prepared = now.hostedHeldPrepared - base.hostedHeldPrepared;
    if (prepared < held) return Held::Pending;   // the body's post is a few lines on
    const uint64_t hidden = now.hostedHeldHidden - base.hostedHeldHidden;
    const uint64_t off    = now.hostedHeldTickOff - base.hostedHeldTickOff;
    if (hidden < held || off < held) {
        std::snprintf(text, n, "%llu of %llu held bodies were hidden and %llu tickless", U(hidden), U(held), U(off));
        return Held::Fail;
    }
    if (now.hostedHeldTicked > base.hostedHeldTicked) {
        std::snprintf(text, n, "a held body's own tick ran (%llu, refused)", U(now.hostedHeldTicked - base.hostedHeldTicked));
        return Held::Fail;
    }
    // The body ends by the host's confirm: one that ended at its row's lifetime bound was never confirmed, an honest judged shot's
    // confirm having failed to arrive or to match its seq.
    const uint64_t expired = now.hostedHeldExpired - base.hostedHeldExpired;
    if (expired) {
        std::snprintf(text, n, "a held body expired for want of the host's confirm (%llu)", U(expired));
        return Held::Fail;
    }
    return now.hostedDissolved - base.hostedDissolved >= held ? Held::Ok : Held::Pending;
}

bool StageTarget(const Spec& sp) {
    coop::RemotePlayer* rp     = coop::players::Registry::Get().Puppet(kShooterSlot);
    void*               puppet = rp ? rp->GetActor() : nullptr;
    Vec                 at{};
    ue_wrap::FRotator   facing{};
    // An effect arm's target is made as the ported families' drill makes its props (a class row's stamp), so the prop lanes give it
    // an element id and the shooter finds its mirror; the sonic arm's box is a plain spawn, no mirror of it is looked for.
    namespace CR = ue_wrap::class_resolve;
    const CR::Resolved effectCls = sp.targetClass ? CR::ResolveClass(sp.targetClass, CR::AnyFamily(), CR::Load::Immediate) : CR::Resolved{};
    void* cls = sp.targetClass ? effectCls.cls : ue_wrap::asset_load::LoadObjectByPath(kBoxPath);
    if (!cls || !puppet || !E::TryGetActorLocation(puppet, at) || !E::TryGetActorRotation(puppet, facing)) {
        Invalid("host", sp, "the target's class or the shooter's puppet pose could not be read");
        return false;
    }
    const float yaw = facing.Yaw * 0.01745329252f;
    at.X += std::cos(yaw) * kBoxAheadCm;
    at.Y += std::sin(yaw) * kBoxAheadCm;
    void* made = nullptr;
    if (sp.targetClass) {
        made = E::BeginDeferredSpawn(cls, at, ue_wrap::FRotator{});
        if (made) {
            ue_wrap::spawner_stamp::Stamp(cls, made);
            if (!E::FinishDeferredSpawn(made, at, ue_wrap::FRotator{})) made = nullptr;
        }
    } else {
        made = E::SpawnActor(cls, at);
    }
    if (!made) {
        Invalid("host", sp, "the target was not made");
        return false;
    }
    g_target.Set(made);
    g_stagedAt = at;
    if (sp.arm == Arm::HostedCook) {
        if (const char* why = CookedClassOf(made, g_cookedClass)) {
            Invalid("host", sp, "%s", why);
            return false;
        }
        Info("host: the raw food's cook makes a %ls", g_cookedClass.c_str());
    }
    // A cook's product is told from what stood before it: the prop elements of the host now.
    g_propsBefore.clear();
    static std::vector<coop::element::Registry::ActorIdPair> props;
    coop::element::Registry::Get().SnapshotActorsByType(coop::element::ElementType::Prop, props);
    for (const auto& p : props) g_propsBefore.push_back(p.id);
    Info("host staged the arm's target at (%.0f,%.0f,%.0f)", at.X, at.Y, at.Z);
    return true;
}

const char* EffectWorldFault(const Spec& sp, char* text, size_t n) {
    const coop::shots::Row* row = coop::shots::FindRow(sp.rowId);
    if (!row || row->hosted != coop::shots::HostedMode::Effect || !row->effect || sp.refuses) return nullptr;
    void* const target = g_target.Get();
    if (row->effect->kind == coop::shots::EffectKind::Cook) {
        if (target) {
            std::snprintf(text, n, "the raw food still stands after the host's cook");
            return text;
        }
        return nullptr;
    }
    // The disintegrator's component ends its owner at about 2 s: a target gone has done its work, one standing must carry it.
    if (!target) return nullptr;
    if (ue_wrap::component_template::Has(target, row->effect->componentClass) != ue_wrap::component_template::Presence::Present) {
        std::snprintf(text, n, "the host's target carries no %ls after the shot's effect", row->effect->componentClass);
        return text;
    }
    return nullptr;
}

bool CookedProp(uint32_t& eid) {
    static std::vector<coop::element::Registry::ActorIdPair> props;
    coop::element::Registry::Get().SnapshotActorsByType(coop::element::ElementType::Prop, props);
    for (const auto& p : props) {
        Vec at{};
        if (p.mirror || !p.actor || !R::IsLiveByIndex(p.actor, p.internalIdx)) continue;
        if (std::find(g_propsBefore.begin(), g_propsBefore.end(), p.id) != g_propsBefore.end()) continue;
        if (R::ClassNameOf(p.actor) != g_cookedClass || !E::TryGetActorLocation(p.actor, at)) continue;
        const float dx = at.X - g_stagedAt.X, dy = at.Y - g_stagedAt.Y, dz = at.Z - g_stagedAt.Z;
        const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (dist > kCookedNearCm) continue;
        eid = static_cast<uint32_t>(p.id);
        Info("host: the cook's product %ls eid=%u stands %.0f cm from where the raw food stood", R::ClassNameOf(p.actor).c_str(),
             static_cast<unsigned>(eid), dist);
        return true;
    }
    return false;
}

uint32_t StagedTargetEid() {
    void* const target = g_target.Get();
    const coop::element::ElementId eid = target ? coop::element::Registry::Get().EidForActor(target) : coop::element::kInvalidId;
    return eid == coop::element::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}

bool TargetPose(Vec& at) {
    void* const target = g_target.Get();
    return target && E::TryGetActorLocation(target, at);
}

const char* HostedHostFault(const Spec& sp, const coop::shots::LaneCounters& now, const coop::shots::LaneCounters& base,
                            uint64_t judged, char* text, size_t n) {
    const uint64_t made = now.hostedMade - base.hostedMade;
    // An effect row: each judged shot found a target the row's gate took and the effect was made, counted under the row. The red that
    // makes none leaves the count short, and what the shot did instead is counted apart so the text names which. Read first, since
    // the generic count below would say only that nothing was made.
    const coop::shots::Row* effectRow = coop::shots::FindRow(sp.rowId);
    if (effectRow && effectRow->hosted == coop::shots::HostedMode::Effect && !sp.refuses && sp.rowId < coop::shots::kRowIdSpace) {
        const uint64_t applied = now.effectAppliedBy[sp.rowId] - base.effectAppliedBy[sp.rowId];
        if (applied != judged) {
            std::snprintf(text, n,
                          "judged %llu effect shot(s) and made %llu (hit nothing %llu, gate refused %llu, gate unanswered %llu, apply off %llu)",
                          U(judged), U(applied), U(now.effectNoTarget - base.effectNoTarget), U(now.effectGated - base.effectGated),
                          U(now.effectUnknown - base.effectUnknown), U(now.effectApplyOff - base.effectApplyOff));
            return text;
        }
    }
    if (made != judged) {
        std::snprintf(text, n, "judged %llu hosted shot(s) and made %llu", U(judged), U(made));
        return text;
    }
    // A shot that leaves a world actor: the world-actor lane holds each one the host made, or no mirror reaches a watcher.
    const uint64_t enrolled = now.hostedEnrolled - base.hostedEnrolled;
    if (sp.show == Show::Made && sp.copyClass && enrolled != made) {
        std::snprintf(text, n, "made %llu hosted shot(s) and enrolled %llu on the world-actor lane", U(made), U(enrolled));
        return text;
    }
    if (sp.arm == Arm::Sonic && now.hostedPushed == base.hostedPushed) {
        std::snprintf(text, n, "the sonic blast pushed no prop");
        return text;
    }
    return nullptr;
}

// Only the world's own: an element (a prop or a world actor, the host's or its mirror), never a hand mirror of the class.
int MadeHere(const Spec& sp) {
    if (!sp.copyClass) return 0;
    std::vector<void*> found;
    XD::Count(sp.copyClass, false, &found);
    int n = 0;
    for (void* a : found) n += coop::element::Registry::Get().EidForActor(a) != coop::element::kInvalidId;
    return n;
}

}  // namespace coop::dev::shots_drill::detail
