// coop/props/printed_object_client.cpp -- the printed objects a client holds. See coop/props/printer_sync.h.

#include "coop/props/printer_sync.h"

#include "coop/element/identity_create.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/printer_models.h"
#include "printer_internal.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_pawn.h"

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

// A client's E-menu on a printed object: the bites taken before the call, to tell whether it ate.
std::unordered_map<void*, int32_t> g_bitesBefore;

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

void ApplyState(const N::PrintedStatePayload& p) {
    const std::wstring key = TextOf(p.key, p.keyLen, N::kPrintKeyMax);
    const std::wstring name = TextOf(p.name, p.nameLen, N::kPrintNameMax);
    void* actor = ActorOf(p.eid);
    bool fresh = false;
    if (!actor) {
        if ((actor = FindByKey(key))) {
            ++g_adopted;
        } else if ((actor = SpawnCopy(p, key, name))) {
            ++g_spawned;
            fresh = true;
        } else {
            UE_LOGW("printer_sync: could not make printed eid=%u ('%ls')", p.eid, name.c_str());
            return;
        }
        coop::element::CreateOrAdoptPropMirror(static_cast<ElementId>(p.eid), actor, L"", R::ClassNameOf(actor), 0,
                                               false);
        const uint64_t mine = PM::ModelHash(name);
        const bool same = mine && mine == p.hash;
        if (same) {
            if (!Get<uint8_t>(actor, L"loaded", 0)) {
                void* const fn = R::FindDispatchFunctionCached(R::ClassOf(actor), L"load");
                ue_wrap::ParamFrame f(fn);
                if (fn && f.valid()) { Ours ours; ue_wrap::Call(actor, f); }  // configInfo false: no printer widget is read
            }
        } else {
            ++g_unbuilt;  // this player's file is not the host's: the object is left as spawned, with no model
        }
        UE_LOGI("printer_sync: printed eid=%u '%ls' key '%ls' %s here, %s (mine %016llx, host %016llx)", p.eid,
                name.c_str(), key.c_str(), fresh ? "spawned" : "adopted",
                same ? "built from this player's file" : "left unbuilt", static_cast<unsigned long long>(mine),
                static_cast<unsigned long long>(p.hash));
        NoteProductBound(p.eid);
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

// The game's load of a printed object, from the save a joiner loaded: without the model here it would destroy the object
// ("Error loading a model"), so it is cancelled until the host's state names it.
sg::Verdict OnLoadPre(const sg::Call& c) {
    if (!IsClient() || !c.object || g_ours) return sg::Verdict::Run;
    if (PM::ModelHash(Str(c.object, L"name"))) return sg::Verdict::Run;
    UE_LOGI("printer_sync: a loaded printed object's model '%ls' is not on this machine -- its load is cancelled",
            Str(c.object, L"name").c_str());
    return sg::Verdict::Cancel;
}

// A client's E-menu on a printed object: its light is asked of the host; its bite is its own player's, told to the host.
sg::Verdict OnActionPre(const sg::Call& c) {
    if (!IsClient() || !c.object || g_ours) return sg::Verdict::Run;
    const int32_t off = c.locals ? R::FindParamOffset(c.function, L"action") : -1;
    if (off < 0) return sg::Verdict::Run;
    const uint8_t action = c.locals[off];
    const ElementId eid = EidOf(c.object);
    if (eid == coop::element::kInvalidId) return sg::Verdict::Run;
    if (action == kActionLight) {
        N::PrintedIntentPayload p{};
        p.eid = static_cast<uint32_t>(eid);
        p.op = N::kPrintedLight;
        if (N::Session* s = Live()) s->SendReliable(N::ReliableKind::PrintedIntent, &p, sizeof(p));
        return sg::Verdict::Cancel;
    }
    if (action == kActionEat) g_bitesBefore[c.object] = Get<int32_t>(c.object, L"bites", 0);
    return sg::Verdict::Run;
}

void OnActionPost(const sg::Call& c) {
    auto it = c.object ? g_bitesBefore.find(c.object) : g_bitesBefore.end();
    if (it == g_bitesBefore.end()) return;
    const int32_t before = it->second;
    g_bitesBefore.erase(it);
    const ElementId eid = EidOf(c.object);
    const bool bitten = !R::IsLive(c.object) || Get<int32_t>(c.object, L"bites", before) < before;
    if (!bitten || eid == coop::element::kInvalidId) return;
    N::PrintedIntentPayload p{};
    p.eid = static_cast<uint32_t>(eid);
    p.op = N::kPrintedBite;
    if (N::Session* s = Live()) s->SendReliable(N::ReliableKind::PrintedIntent, &p, sizeof(p));
}

void ResetClientObjects() {
    UE_LOGI("printer_sync: client objects at session end (spawned %llu adopted %llu left unbuilt %llu)",
            static_cast<unsigned long long>(g_spawned), static_cast<unsigned long long>(g_adopted),
            static_cast<unsigned long long>(g_unbuilt));
    g_bitesBefore.clear();
    g_spawned = g_adopted = g_unbuilt = 0;
}

}  // namespace detail

void OnState(const coop::net::PrintedStatePayload& p) {
    if (!IsClient()) return;
    if (p.op == N::kPrintedGone) {
        if (void* const a = ActorOf(p.eid)) E::DestroyActor(a);
        return;
    }
    ApplyState(p);
}

}  // namespace coop::printer_sync
