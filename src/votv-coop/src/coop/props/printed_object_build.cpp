// coop/props/printed_object_build.cpp -- what a client builds for the printer lane: its copy of a printed object, and the
// box of the host's bounds that stands in for a model on a copy or on a printer. See coop/props/printer_sync.h.

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "printer_internal.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/devices/printed_model.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_procmesh.h"

#include <algorithm>
#include <string>

namespace coop::printer_sync {
using namespace detail;

namespace {

namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;
namespace N = coop::net;
using ue_wrap::FRotator;
using ue_wrap::FVector;

}  // namespace

namespace detail {

void* SpawnCopy(const N::PrintedStatePayload& p, const std::wstring& key, const std::wstring& name) {
    void* const cls = ue_wrap::printed_model::LoadedClass();
    if (!cls) return nullptr;
    const FVector at{p.loc[0], p.loc[1], p.loc[2]};
    const FRotator rot{p.rot[0], p.rot[1], p.rot[2]};
    void* const a = E::BeginDeferredSpawn(cls, at, rot);
    if (!a) return nullptr;
    const int32_t nameOff = Off(a, L"name");
    if (nameOff >= 0) ue_wrap::field_io::WriteFStringField(a, nameOff, name);
    if (!key.empty()) Put<R::FName>(a, L"key", ue_wrap::fname_utils::StringToFName(key));
    if (!E::FinishDeferredSpawn(a, at, rot)) return nullptr;
    return a;
}

bool BuildStandIn(void* proceduralMesh, const FVector& centre, const FVector& half, bool collision,
                  const ue_wrap::FLinearColor& colour, void** mid) {
    namespace PX = ue_wrap::engine::procmesh;
    if (mid) *mid = nullptr;
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::printer_standin_off);
    if (off || !proceduralMesh) return false;
    if (half.X <= 0.f && half.Y <= 0.f && half.Z <= 0.f) {
        UE_LOGW("printer_sync: the host sent no bounds for this model -- no box is built");
        return false;
    }
    // The host sends whole centimetres, so a thin print (a plate) arrives with a half extent of 0 on its thin axis: a box
    // of no volume has a planar hull no physics body can cook, and would hang with no collision. Each axis is at least 1 cm.
    const FVector solid{std::max(half.X, 1.f), std::max(half.Y, 1.f), std::max(half.Z, 1.f)};
    PX::Clear(proceduralMesh);
    if (!PX::BuildBox(proceduralMesh, 0, centre, solid, collision)) {
        UE_LOGW("printer_sync: a box of the host's bounds could not be built");
        return false;
    }
    // The material the game's own print draws a model with, which a section made at run time has no parent for.
    static ue_wrap::CachedObjRef material;
    if (!material.Alive())
        material.Set(ue_wrap::asset_load::LoadObjectByPath(L"/Game/materials/unsorted/inst_3dPrint_pbr.inst_3dPrint_pbr"));
    void* const base = material.Get();
    void* const instance = base ? E::CreateDynamicMaterialInstance(proceduralMesh, 0, base) : nullptr;
    if (instance) {
        E::SetVectorParameterValue(instance, L"inprint_color", colour);
        E::SetScalarParameterValue(instance, L"alpha", 300.f);
    } else {
        UE_LOGW("printer_sync: the print material did not load -- the box shows the engine's default");
    }
    if (mid) *mid = instance;
    return true;
}

}  // namespace detail

}  // namespace coop::printer_sync
