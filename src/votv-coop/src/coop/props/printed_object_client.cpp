// coop/props/printed_object_client.cpp -- the printed objects a client holds. See coop/props/printer_sync.h.

#include "coop/props/printer_sync.h"

#include "coop/creatures/kerfur_held.h"  // OnPropBound: a kerfur copy waits for the prop it holds
#include "coop/element/identity_create.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/copy_lock.h"   // Unlock: a row's copy is freed ahead of the write
#include "printer_internal.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/devices/printed_model.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/engine/engine_physics.h"

#include <cmath>
#include <string>
#include <unordered_map>

namespace coop::printer_sync {
using namespace detail;

namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace N  = coop::net;
namespace sg = ue_wrap::script_gate;
using coop::element::ElementId;
using ue_wrap::FRotator;
using ue_wrap::FVector;

constexpr uint8_t kActionEat = 4, kActionLight = 5;

uint64_t g_spawned = 0, g_adopted = 0;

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

void ApplyState(const N::PrintedStatePayload& p) {
    const std::wstring key = TextOf(p.key, p.keyLen, N::kPrintKeyMax);
    const std::wstring name = TextOf(p.name, p.nameLen, N::kPrintNameMax);
    void* actor = ActorOf(p.eid);
    if (actor && R::ClassOf(actor) != ue_wrap::printed_model::LoadedClass()) {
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
        UE_LOGI("printer_sync: printed eid=%u '%s' key '%s' %s here", p.eid, ue_wrap::log::Text(name).c_str(),
                ue_wrap::log::Text(key).c_str(), fresh ? "spawned" : "adopted");
        // Its one load was cancelled on a save's copy; what it shows is decided here, a model at once when it is written.
        actor = ShowCopy(actor, p, name);
        NoteProductSettled(p.eid, true);
        if (!actor) return;
        coop::kerfur_held::OnPropBound(p.eid, actor);  // this bind does not pass the mirror funnel
    } else {
        KeepCopyState(p, name);
    }
    if (!R::IsLive(actor)) return;
    Put<int32_t>(actor, L"bites", p.bites);
    if (Get<uint8_t>(actor, L"lightActive", 0) != p.light) {
        Put<uint8_t>(actor, L"lightActive", p.light);
        if (Get<uint8_t>(actor, L"loaded", 0)) CallNoArgs(actor, L"updLight");  // a box has no light to update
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
    coop::copy_lock::Unlock(actor, "the host's place for a printed object");
    E::SetActorLocation(actor, to);
    E::SetActorRotation(actor, tr);
    E::SetActorRootPhysicsVelocity(actor, FVector{}, FVector{});
}

}  // namespace

namespace detail {

// The game's load of a printed object, on a client for the whole session: never run by the game, so a save's printed
// object stays as built (no section, no physics, no collision: invisible and still) until the host's state names it. Its
// state then runs this lane's one load or raises a box (printed_object_swap). Without the model here a load would
// destroy the object ("Error loading a model").
sg::Verdict OnLoadPre(const sg::Call& c) {
    if (!IsClient() || !c.object || g_ours) return sg::Verdict::Run;
    UE_LOGI("printer_sync: a printed object's own load is cancelled here (model '%s'): the host's state expresses it",
            ue_wrap::log::Text(Str(c.object, L"name")).c_str());
    return sg::Verdict::Cancel;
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

void ResetClientObjects() {
    UE_LOGI("printer_sync: client objects at session end (spawned %llu adopted %llu)",
            static_cast<unsigned long long>(g_spawned), static_cast<unsigned long long>(g_adopted));
    g_before.clear();
    g_spawned = g_adopted = 0;
}

}  // namespace detail

void OnState(const coop::net::PrintedStatePayload& p) {
    if (!IsClient()) return;
    if (p.op == N::kPrintedGone) {
        void* const a = ActorOf(p.eid);
        if (a && R::ClassOf(a) == ue_wrap::printed_model::LoadedClass()) E::DestroyActor(a);
        ForgetCopy(p.eid);
        return;
    }
    ApplyState(p);
}

}  // namespace coop::printer_sync
