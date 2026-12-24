// coop/props/printed_object_host.cpp -- the printed objects the host holds and sends. See coop/props/printer_sync.h.

#include "coop/props/printer_sync.h"

#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/props/printer_models.h"
#include "coop/props/prop_element_tracker.h"
#include "printer_internal.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/engine/engine_procmesh.h"

#include <windows.h>

#include <cmath>
#include <map>
#include <string>

namespace coop::printer_sync {
using namespace detail;

namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace N  = coop::net;
namespace PM = coop::printer_models;
namespace PT = coop::prop_element_tracker;
namespace PX = ue_wrap::engine::procmesh;
using coop::element::ElementId;
using ue_wrap::FRotator;
using ue_wrap::FVector;

constexpr uint64_t kRestReadMs = 500;  // the least time between two reads of one object's rest

uint64_t Now() { return ::GetTickCount64(); }

struct Tracked {
    void* actor = nullptr;
    int32_t idx = -1;
    std::wstring key, name;
    TakenHash hash;
    FVector loc{};
    FRotator rot{};
    uint8_t light = 0;
    int32_t bites = 0;
    int16_t half[3] = {}, centre[3] = {};  // the model's bounds, whole cm, for a client with no model of its own
    uint64_t nextAt = 0;                   // when its rest is read next
};
std::map<uint32_t, Tracked> g_tracked;  // by element id, in order: the rest reads go round it
uint32_t g_cursor = 0;                  // the element whose rest was read last

// A printed object is over: every peer is told, and its record goes.
void EndTracked(std::map<uint32_t, Tracked>::iterator it) {
    N::PrintedStatePayload p{};
    p.eid = it->first;
    p.op = N::kPrintedGone;
    if (N::Session* s = Live()) s->SendReliable(N::ReliableKind::PrintedState, &p, sizeof(p));
    UE_LOGI("printer_sync: printed eid=%u is gone on the host", it->first);
    g_tracked.erase(it);
}

void MakeState(uint32_t eid, const Tracked& t, N::PrintedStatePayload& p) {
    p = N::PrintedStatePayload{};
    p.eid = eid;
    p.op = N::kPrintedBorn;
    p.light = t.light;
    p.bites = t.bites;
    p.hash = t.hash.value;
    for (int i = 0; i < 3; ++i) {
        p.half[i] = t.half[i];
        p.centre[i] = t.centre[i];
    }
    p.loc[0] = t.loc.X; p.loc[1] = t.loc.Y; p.loc[2] = t.loc.Z;
    p.rot[0] = t.rot.Pitch; p.rot[1] = t.rot.Yaw; p.rot[2] = t.rot.Roll;
    p.keyLen = PutText(p.key, PM::ToUtf8(t.key));
    p.nameLen = PutText(p.name, PM::ToUtf8(t.name));
}

void SendState(int slot, uint32_t eid, Tracked& t) {
    N::Session* const s = Live();
    if (!s) return;
    t.hash.Carried(t.name);
    N::PrintedStatePayload p{};
    MakeState(eid, t, p);
    if (slot < 0) s->SendReliable(N::ReliableKind::PrintedState, &p, sizeof(p));
    else s->SendReliableToSlot(slot, N::ReliableKind::PrintedState, &p, sizeof(p));
}

// The record of one printed object: its save key minted as the game's own save would (lib_C's assignKey), its element
// (the one it already has, else a keyless prop element), its model and its pose; `job` is the hash its print took, null
// for one no job made. kInvalidId when it has no model yet, or no element could be made.
ElementId Track(void* actor, const TakenHash* job) {
    const std::wstring name = Str(actor, L"name");
    if (name.empty()) return coop::element::kInvalidId;  // its print has not handed it its model yet
    std::wstring key;
    if (void* const fn = R::FindDispatchFunctionCached(R::ClassOf(actor), L"GetKey")) {
        ue_wrap::ParamFrame f(fn);
        if (f.valid() && ue_wrap::Call(actor, f)) {
            const R::FName k = f.Get<R::FName>(L"key");
            if (k.ComparisonIndex) key = R::ToString(k);
        }
    }
    // A host element it already holds (a session before this one, or its mint at its spawn) is kept.
    ElementId eid = EidOf(actor);
    if (eid == coop::element::kInvalidId) {
        PT::MarkPropElement(actor, L"", R::ClassNameOf(actor), PT::EnrollSource::kExpressSeam);
        eid = PT::GetPropElementIdForActor(actor);
    }
    if (eid == coop::element::kInvalidId) {
        UE_LOGW("printer_sync: no element for printed '%ls' -- it stays the host's alone", name.c_str());
        return eid;
    }
    Tracked t;
    t.actor = actor;
    t.idx = R::InternalIndexOf(actor);
    t.key = key;
    t.name = name;
    if (job) t.hash = *job;
    t.light = Get<uint8_t>(actor, L"lightActive", 0);
    t.bites = Get<int32_t>(actor, L"bites", 0);
    FVector centre{}, half{};
    if (PX::LocalBounds(Get<void*>(actor, L"ProceduralMesh", nullptr), centre, half)) {
        for (int i = 0; i < 3; ++i) {
            t.half[i] = Cm16((&half.X)[i]);
            t.centre[i] = Cm16((&centre.X)[i]);
        }
    }
    E::TryGetActorLocation(actor, t.loc);
    E::TryGetActorRotation(actor, t.rot);
    auto& slot = g_tracked[static_cast<uint32_t>(eid)] = t;
    SendState(-1, static_cast<uint32_t>(eid), slot);
    UE_LOGI("printer_sync: printed '%ls' key '%ls' is eid=%u (hash %016llx), sent to every peer", name.c_str(),
            key.c_str(), static_cast<unsigned>(eid), static_cast<unsigned long long>(slot.hash.value));
    return eid;
}

}  // namespace

namespace detail {

void MintProduct(void* product) {
    if (!product || EidOf(product) != coop::element::kInvalidId) return;
    PT::MarkPropElement(product, L"", R::ClassNameOf(product), PT::EnrollSource::kExpressSeam);
}

ElementId AnnounceProduct(void* product, const TakenHash& job) {
    if (!product) return coop::element::kInvalidId;
    const ElementId eid = EidOf(product);
    if (eid != coop::element::kInvalidId && g_tracked.count(static_cast<uint32_t>(eid))) return eid;
    return Track(product, &job);
}

// A printed object the game's own load has just built (a save's, on the host): tracked from here, with its model and key.
void NoteLoaded(void* actor) {
    if (!actor || !IsHost() || !Get<uint8_t>(actor, L"loaded", 0)) return;
    const ElementId e = EidOf(actor);
    if (e == coop::element::kInvalidId || !g_tracked.count(static_cast<uint32_t>(e))) Track(actor, nullptr);
}

// A printed object's light or bites may have changed in a body that has just run on the host (its own player's press).
void NoteChanged(void* actor) {
    if (!actor || !R::IsLive(actor) || !IsHost()) return;
    const auto it = g_tracked.find(static_cast<uint32_t>(EidOf(actor)));
    if (it == g_tracked.end()) return;
    Tracked& t = it->second;
    const uint8_t light = Get<uint8_t>(actor, L"lightActive", 0);
    const int32_t bites = Get<int32_t>(actor, L"bites", 0);
    if (light == t.light && bites == t.bites) return;
    t.light = light;
    t.bites = bites;
    SendState(-1, it->first, t);
}

// A printed object ended its play: every peer is told, and its record goes.
void OnPrintedEnd(const coop::element::death_seam::ActorEnd& end) {
    if (!IsHost()) return;
    for (auto it = g_tracked.begin(); it != g_tracked.end(); ++it) {
        if (it->second.actor != end.actor || it->second.idx != end.actorIndex) continue;
        EndTracked(it);
        return;
    }
}

// Where each rests. A body at rest announces nothing the engine lets this lane observe (UPrimitiveComponent::OnComponentSleep
// is a multicast no seam of ours sees, as prop_syncer_client notes), so this one read stays a poll; the light, the bites and
// the births and deaths are events. It reads ONE object per pump tick, round-robin, each at least kRestReadMs after its last
// read, so the six reflected reads of an object never pile up with those of the others in one frame. An object whose
// actor is gone with no death seam word (a destroy the seam drained late) is dropped here, and its peers told.
void HostObjectsTick() {
    if (g_tracked.empty()) return;
    const uint64_t now = Now();
    auto it = g_tracked.upper_bound(g_cursor);
    if (it == g_tracked.end()) it = g_tracked.begin();
    Tracked& t = it->second;
    if (now < t.nextAt) return;
    g_cursor = it->first;
    t.nextAt = now + kRestReadMs;
    if (!R::IsLiveByIndex(t.actor, t.idx)) {
        EndTracked(it);
        return;
    }
    // Where it rests: sent once it is at rest and moved, since each peer's own physics carries it in between
    // (and, not measured, the held-prop stream while a player holds it).
    FVector at{};
    FRotator rot{};
    if (!E::TryGetActorLocation(t.actor, at) || !E::TryGetActorRotation(t.actor, rot) ||
        !E::IsActorRootSimulatingPhysics(t.actor) || !E::IsActorRootBodyAtRest(t.actor))
        return;
    const float dx = at.X - t.loc.X, dy = at.Y - t.loc.Y, dz = at.Z - t.loc.Z;
    const float turn = std::fabs(ue_wrap::NormalizeAxis(rot.Pitch - t.rot.Pitch)) +
                       std::fabs(ue_wrap::NormalizeAxis(rot.Yaw - t.rot.Yaw)) +
                       std::fabs(ue_wrap::NormalizeAxis(rot.Roll - t.rot.Roll));
    if (dx * dx + dy * dy + dz * dz <= kMovedCm * kMovedCm && turn <= kTurnedDeg) return;
    t.loc = at;
    t.rot = rot;
    SendState(-1, it->first, t);
}

// Every printed object the host holds, to a joiner: one with no record yet is tracked first. It is known by its built
// mesh, since the game sets `loaded` only in a save's load and never on what a printer made.
void SendObjects(int slot) {
    for (void* a : AllPrinted()) {
        const ElementId e = EidOf(a);
        if (e != coop::element::kInvalidId && g_tracked.count(static_cast<uint32_t>(e))) continue;
        FVector centre{}, half{};
        if (PX::LocalBounds(Get<void*>(a, L"ProceduralMesh", nullptr), centre, half) && half.X + half.Y + half.Z > 0.f)
            Track(a, nullptr);
    }
    int sent = 0;
    for (auto& [eid, t] : g_tracked) {
        if (!R::IsLiveByIndex(t.actor, t.idx)) continue;
        SendState(slot, eid, t);
        ++sent;
    }
    if (sent) UE_LOGI("printer_sync: %d printed object(s) sent to joiner slot %d", sent, slot);
}

void ResetHostObjects() {
    g_tracked.clear();
    g_cursor = 0;
}

}  // namespace detail

// A client's light or bite on a printed object, judged by reach. The light is the state its own player's body left (the
// body runs on the pressing peer, and the lane sends the bool); a bite takes one from the host's count.
void OnIntent(int senderSlot, const coop::net::PrintedIntentPayload& p) {
    if (!IsHost()) return;
    auto it = g_tracked.find(p.eid);
    if (it == g_tracked.end() || !R::IsLiveByIndex(it->second.actor, it->second.idx)) return;
    Tracked& t = it->second;
    if (!InReach(senderSlot, t.actor)) return;
    if (p.op == N::kPrintedLight) {
        Put<uint8_t>(t.actor, L"lightActive", p.value);
        CallNoArgs(t.actor, L"updLight");
        t.light = Get<uint8_t>(t.actor, L"lightActive", 0);
        SendState(-1, p.eid, t);
    } else if (p.op == N::kPrintedBite) {
        // The game's own eat refuses an object that is not edible, or whose bites are spent: so does this judge, so a
        // press of the intent is never more than a body's own bite.
        const int32_t left = Get<int32_t>(t.actor, L"bites", 0);
        if (!Get<uint8_t>(t.actor, L"edible", 0) || left <= 0) return;
        const int32_t bites = left - 1;
        Put<int32_t>(t.actor, L"bites", bites);
        if (bites <= 0) {
            E::DestroyActor(t.actor);  // the death seam sends its end
        } else {
            t.bites = bites;
            SendState(-1, p.eid, t);
        }
    }
}

}  // namespace coop::printer_sync
