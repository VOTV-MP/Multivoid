// coop/dev/furfur_drill_eyes.cpp -- what any peer of the Furfur drill does with its own player, and reads of its world.

#include "furfur_drill_detail.h"

#include "coop/dev/director/director.h"
#include "coop/player/players_registry.h"

#include "ue_wrap/actors/furfur.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"

namespace coop::dev::furfur_drill::detail {
namespace {

namespace F = ue_wrap::furfur;
namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;

bool Default(void* obj) { return R::NameStartsWith(R::NameOf(obj), L"Default__"); }

bool AimAt(void* furfur, ue_wrap::FRotator& out) {
    ue_wrap::FVector at{};
    if (!F::IsFurfur(furfur) || !F::ViewPoint(furfur, at)) return false;
    out = coop::director::LookAt(E::GetCameraLocation(), at);
    return true;
}

void Turn(const ue_wrap::FRotator& rot) {
    void* const me = coop::players::Registry::Get().Local();
    if (void* const pc = me ? E::GetController(me) : nullptr) E::SetControlRotation(pc, rot);
}

}  // namespace

void* FindShown() {
    for (void* f : R::FindObjectsByClass(L"wendussy_C"))
        if (f && R::IsLive(f) && !Default(f) && !F::IsHidden(f)) return f;
    return nullptr;
}

bool Reach(void* furfur, float nearCm, float farCm) {
    ue_wrap::FVector radius{};
    if (!F::Radius(furfur, radius)) return false;
    radius.X = nearCm;
    radius.Y = farCm;
    return F::SetRadius(furfur, radius);
}

void Face(void* furfur) {
    ue_wrap::FRotator rot{};
    if (AimAt(furfur, rot)) Turn(rot);
}

void TurnAway(void* furfur) {
    ue_wrap::FRotator rot{};
    if (!AimAt(furfur, rot)) return;
    rot.Yaw += 180.f;
    rot.Pitch = 0.f;
    Turn(rot);
}

bool Rendered(void* furfur) { return F::IsFurfur(furfur) && F::WasSeen(furfur); }

int CountDreamers() {
    int n = 0;
    for (void* d : R::FindObjectsByClass(L"wendigoDreamer_C"))
        if (d && R::IsLive(d) && !Default(d)) ++n;
    return n;
}

int CountBones() {
    int n = 0;
    for (void* p : R::FindObjectsByClass(L"prop_C")) {
        if (!p || !R::IsLive(p) || Default(p)) continue;
        const std::wstring name = ue_wrap::prop::GetPropNameString(p);
        if (name == L"g_bone_0" || name == L"g_bone_2") ++n;
    }
    return n;
}

void* FirstToilet() {
    for (void* t : R::FindObjectsByClass(L"toilet_C"))
        if (t && R::IsLive(t) && !Default(t)) return t;
    return nullptr;
}

void ToiletWatch::Look() {
    for (void* f : R::FindObjectsByClass(L"wendussy_C")) {
        if (!f || !R::IsLive(f) || Default(f) || F::IsHidden(f)) continue;
        ue_wrap::FVector where{};
        if (!E::TryGetActorLocation(f, where)) continue;
        const float dx = where.X - at.X, dy = where.Y - at.Y, dz = where.Z - at.Z;
        if (dx * dx + dy * dy + dz * dz > 300.f * 300.f) continue;
        bool known = false;
        for (int i = 0; i < count && i < 4; ++i) known = known || seen[i].Is(f);
        if (known) continue;
        if (count < 4) seen[count].Set(f);
        ++count;
    }
}

std::shared_ptr<coop::director::BackgroundWalk> WalkNear(void* furfur) {
    ue_wrap::FVector at{};
    if (!F::IsFurfur(furfur) || !E::TryGetActorLocation(furfur, at)) return nullptr;
    return coop::director::StartBackgroundWalk(at, 500.f, 60);
}

}  // namespace coop::dev::furfur_drill::detail
