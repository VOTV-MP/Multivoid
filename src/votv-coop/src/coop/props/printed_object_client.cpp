// coop/props/printed_object_client.cpp -- the printed objects a client holds. See coop/props/printer_sync.h.

#include "coop/props/printer_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/identity_create.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/printer_models.h"
#include "printer_internal.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/engine/engine_physics.h"
#include "ue_wrap/engine/engine_procmesh.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <unordered_map>

namespace coop::printer_sync {
using namespace detail;

namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace N  = coop::net;
namespace PM = coop::printer_models;
namespace sg = ue_wrap::script_gate;
using coop::element::ElementId;
using ue_wrap::FRotator;
using ue_wrap::FVector;

constexpr uint8_t kActionEat = 4, kActionLight = 5;

uint64_t g_spawned = 0, g_adopted = 0, g_unbuilt = 0;

// A client's E-menu on a printed object: its state before the body ran, to tell what the body did.
struct Before {
    uint8_t action;
    uint8_t light;
    int32_t bites;
};
std::unordered_map<void*, Before> g_before;

void* FindByKey(const std::wstring& key) {
    if (key.empty()) return nullptr;
    for (void* a : AllPrinted())
        if (EidOf(a) == coop::element::kInvalidId && KeyOf(a) == key) return a;
    return nullptr;
}

void* SpawnCopy(const N::PrintedStatePayload& p, const std::wstring& key, const std::wstring& name) {
    void* const cls = PrintedClass();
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

// The object of a model this player does not hold as the host does: a box of the host's bounds on its procedural mesh,
// physics on as the real one's, which `load` sets last. False when no box was made.
bool MakeStandIn(void* actor, const N::PrintedStatePayload& p) {
    void* const mesh = Get<void*>(actor, L"ProceduralMesh", nullptr);
    const FVector centre{static_cast<float>(p.centre[0]), static_cast<float>(p.centre[1]), static_cast<float>(p.centre[2])};
    const FVector half{static_cast<float>(p.half[0]), static_cast<float>(p.half[1]), static_cast<float>(p.half[2])};
    if (!mesh || !BuildStandIn(mesh, centre, half, true, ue_wrap::FLinearColor{0.35f, 0.35f, 0.35f, 1.f}, nullptr))
        return false;
    E::SetComponentSimulatePhysics(mesh, true);
    return true;
}

void ApplyState(const N::PrintedStatePayload& p) {
    const std::wstring key = TextOf(p.key, p.keyLen, N::kPrintKeyMax);
    const std::wstring name = TextOf(p.name, p.nameLen, N::kPrintNameMax);
    void* actor = ActorOf(p.eid);
    if (actor && R::ClassOf(actor) != PrintedClass()) {
        // The element this id names is not a printed object here: the state is not applied to it.
        UE_LOGW("printer_sync: printed eid=%u names an element that is not a printed object here -- ignored", p.eid);
        NoteProductSettled(p.eid, false);
        return;
    }
    bool fresh = false;
    if (!actor) {
        if ((actor = FindByKey(key))) {
            ++g_adopted;
        } else if ((actor = SpawnCopy(p, key, name))) {
            ++g_spawned;
            fresh = true;
        } else {
            UE_LOGW("printer_sync: could not make printed eid=%u ('%s')", p.eid, ue_wrap::log::Text(name).c_str());
            NoteProductSettled(p.eid, false);
            return;
        }
        coop::element::CreateOrAdoptPropMirror(static_cast<ElementId>(p.eid), actor, L"", R::ClassNameOf(actor), 0,
                                               false);
        NoteStanding(p.hash, name);
        const uint64_t mine = PM::ModelHash(name);
        bool same = mine && mine == p.hash;
        bool boxed = false;
        if (same) {
            // The game's own load, the object's one and only (its save load was cancelled): the host's hash is this
            // player's, so its model is the host's.
            if (!Get<uint8_t>(actor, L"loaded", 0)) {
                void* const fn = R::FindDispatchFunctionCached(R::ClassOf(actor), L"load");
                ue_wrap::ParamFrame f(fn);
                if (fn && f.valid()) { Ours ours; ue_wrap::Call(actor, f); }  // configInfo false: no printer widget is read
            }
            if (R::IsLive(actor) && !Get<uint8_t>(actor, L"loaded", 0)) {
                // The load built nothing though the hash is the host's (the game refused the model): this copy lacks it
                // as a player without it does, and gets the box.
                UE_LOGW("printer_sync: the game's load of printed eid=%u built nothing though its hash is the host's -- a box "
                        "stands in", p.eid);
                same = false;
            }
        }
        if (!same) {
            ++g_unbuilt;
            boxed = R::IsLive(actor) && MakeStandIn(actor, p);
        }
        UE_LOGI("printer_sync: printed eid=%u '%s' key '%s' %s here, %s (mine %016llx, host %016llx)", p.eid,
                ue_wrap::log::Text(name).c_str(), ue_wrap::log::Text(key).c_str(), fresh ? "spawned" : "adopted",
                same ? "built from this player's file" : (boxed ? "a box of the host's bounds" : "left unbuilt"),
                static_cast<unsigned long long>(mine), static_cast<unsigned long long>(p.hash));
        NoteProductSettled(p.eid, true);
    }
    if (!R::IsLive(actor)) return;
    Put<int32_t>(actor, L"bites", p.bites);
    if (Get<uint8_t>(actor, L"lightActive", 0) != p.light) {
        Put<uint8_t>(actor, L"lightActive", p.light);
        CallNoArgs(actor, L"updLight");
    }
    // Where the host's copy rests, unless this player holds this one.
    if (fresh) return;
    void* const me = coop::players::Registry::Get().Local();
    if (me && E::IsMainPlayerGrabbing(me, actor)) return;
    FVector at{};
    FRotator rot{};
    if (!E::TryGetActorLocation(actor, at) || !E::TryGetActorRotation(actor, rot)) return;
    const FVector to{p.loc[0], p.loc[1], p.loc[2]};
    const FRotator tr{p.rot[0], p.rot[1], p.rot[2]};
    const float dx = at.X - to.X, dy = at.Y - to.Y, dz = at.Z - to.Z;
    const float turn = std::fabs(ue_wrap::NormalizeAxis(rot.Pitch - tr.Pitch)) +
                       std::fabs(ue_wrap::NormalizeAxis(rot.Yaw - tr.Yaw)) +
                       std::fabs(ue_wrap::NormalizeAxis(rot.Roll - tr.Roll));
    if (dx * dx + dy * dy + dz * dz <= kMovedCm * kMovedCm && turn <= kTurnedDeg) return;
    E::SetActorLocation(actor, to);
    E::SetActorRotation(actor, tr);
    E::SetActorRootPhysicsVelocity(actor, FVector{}, FVector{});
}

}  // namespace

namespace detail {

// The game's load of a printed object, on a client for the whole session: never run by the game, so a save's printed
// object stays as built (no section, no physics, no collision: invisible and still) until the host's state names it. Its
// state then runs this lane's one load when the hash is the host's, else raises a box (ApplyState). Without the model
// here a load would destroy the object ("Error loading a model").
sg::Verdict OnLoadPre(const sg::Call& c) {
    if (!IsClient() || !c.object || g_ours) return sg::Verdict::Run;
    UE_LOGI("printer_sync: a printed object's own load is cancelled here (model '%s'): the host's state expresses it",
            ue_wrap::log::Text(Str(c.object, L"name")).c_str());
    return sg::Verdict::Cancel;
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
    static void* material = nullptr;
    if (!material || !R::IsLive(material))
        material = ue_wrap::asset_load::LoadObjectByPath(L"/Game/materials/unsorted/inst_3dPrint_pbr.inst_3dPrint_pbr");
    void* const instance = material ? E::CreateDynamicMaterialInstance(proceduralMesh, 0, material) : nullptr;
    if (instance) {
        E::SetVectorParameterValue(instance, L"inprint_color", colour);
        E::SetScalarParameterValue(instance, L"alpha", 300.f);
    } else {
        UE_LOGW("printer_sync: the print material did not load -- the box shows the engine's default");
    }
    if (mid) *mid = instance;
    return true;
}

// A client's E-menu on a printed object runs its body here, as the appliance lane's presses do: the light is the state
// the body left, told to the host, and a bite is one the body took, told to the host. The state before is kept per object.
sg::Verdict OnActionPre(const sg::Call& c) {
    if (!IsClient() || !c.object || g_ours) return sg::Verdict::Run;
    const int32_t off = c.locals ? R::FindParamOffset(c.function, L"action") : -1;
    if (off < 0) return sg::Verdict::Run;
    const uint8_t action = c.locals[off];
    if (action != kActionLight && action != kActionEat) return sg::Verdict::Run;
    if (EidOf(c.object) == coop::element::kInvalidId) return sg::Verdict::Run;
    g_before[c.object] = Before{action, Get<uint8_t>(c.object, L"lightActive", 0), Get<int32_t>(c.object, L"bites", 0)};
    return sg::Verdict::Run;
}

void OnActionPost(const sg::Call& c) {
    if (IsHost()) {
        NoteChanged(c.object);  // a body that ran on the host: its light or bites may have changed
        return;
    }
    auto it = c.object ? g_before.find(c.object) : g_before.end();
    if (it == g_before.end()) return;
    const Before before = it->second;
    g_before.erase(it);
    const ElementId eid = EidOf(c.object);
    if (eid == coop::element::kInvalidId) return;
    N::PrintedIntentPayload p{};
    p.eid = static_cast<uint32_t>(eid);
    if (before.action == kActionLight) {
        const uint8_t light = Get<uint8_t>(c.object, L"lightActive", before.light);
        if (!R::IsLive(c.object) || light == before.light) return;
        p.op = N::kPrintedLight;
        p.value = light ? 1 : 0;
    } else {
        const bool bitten = !R::IsLive(c.object) || Get<int32_t>(c.object, L"bites", before.bites) < before.bites;
        if (!bitten) return;
        p.op = N::kPrintedBite;
    }
    if (N::Session* s = Live()) s->SendReliable(N::ReliableKind::PrintedIntent, &p, sizeof(p));
}

// The game's load has built a printed object: on the host it is tracked from here.
void OnLoadPost(const sg::Call& c) { NoteLoaded(c.object); }

// The guest table's word on a model (coop/printer_model), logged as it stands: nothing builds from the host's file yet.
void NoteStanding(uint64_t hash, const std::wstring& name) {
    using Where = coop::printer_model::Standing::Where;
    const Where where = coop::printer_model::StandingOf(hash, name).where;
    UE_LOGI("printer_sync: model '%s' (hash %016llx) stands as %s", ue_wrap::log::Text(name).c_str(),
            static_cast<unsigned long long>(hash),
            where == Where::Own    ? "this player's own"
            : where == Where::Host ? "the host's file, written out"
                                   : "a box");
}

void ResetClientObjects() {
    UE_LOGI("printer_sync: client objects at session end (spawned %llu adopted %llu left unbuilt %llu)",
            static_cast<unsigned long long>(g_spawned), static_cast<unsigned long long>(g_adopted),
            static_cast<unsigned long long>(g_unbuilt));
    g_before.clear();
    g_spawned = g_adopted = g_unbuilt = 0;
}

}  // namespace detail

void OnState(const coop::net::PrintedStatePayload& p) {
    if (!IsClient()) return;
    if (p.op == N::kPrintedGone) {
        void* const a = ActorOf(p.eid);
        if (a && R::ClassOf(a) == PrintedClass()) E::DestroyActor(a);
        return;
    }
    ApplyState(p);
}

}  // namespace coop::printer_sync
