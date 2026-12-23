// coop/creatures/kerfur_hold_sync.cpp -- see coop/creatures/kerfur_hold_sync.h.

#include "coop/creatures/kerfur_hold_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"

#include "ue_wrap/actors/kerfur.h"
#include "ue_wrap/actors/kerfur_hold.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_skel_physics.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cmath>
#include <unordered_map>
#include <vector>

namespace coop::kerfur_hold_sync {
namespace {

namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace K  = ue_wrap::kerfur;
namespace KH = ue_wrap::kerfur_hold;
namespace N  = coop::net;
namespace sg = ue_wrap::script_gate;
using Payload = N::KerfurHoldStatePayload;

// Each is declared on kerfurOmega_C alone, so one name watch matches every Omega skin.
UE_FACT_FN(kRowHold, "kerfur_hold_sync", L"kerfurOmega_C", L"holdObject_kerf", Declared);
UE_FACT_FN(kRowDrop, "kerfur_hold_sync", L"kerfurOmega_C", L"dropObject", Declared);
UE_FACT_FN(kRowDest, "kerfur_hold_sync", L"kerfurOmega_C", L"Dest", Declared);
constexpr int kTag = 0x4B484F01;   // 'KHO' 1

constexpr size_t   kMaxWaiting = 32;       // Omegas whose word waits for a copy; more are said and dropped
constexpr uint64_t kIdWaitMs   = 10000;    // a held prop with no element id by then has a birth nothing announced
constexpr float    kMaxOffset  = 1000.f;   // cm: a held prop sits at the Omega's hands

std::atomic<N::Session*> g_session{nullptr};
bool g_watched = false;

// HOST: an Omega whose hold changed, until its word went out.
struct Changed {
    ue_wrap::CachedObjRef omega;
    uint64_t sinceMs = 0;
};
std::vector<Changed> g_changed;

// CLIENT: the word of each Omega that could not be shown yet, and the copies that carry something here.
std::unordered_map<uint32_t, Payload> g_waiting;
std::unordered_map<uint32_t, ue_wrap::CachedObjRef> g_carrying;
bool g_retry = false;

N::Session* Live(N::Role role) {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() && s->role() == role ? s : nullptr;
}

// The hold drill's red arm: the host sends no word.
bool WordOff() {
    static const bool off = coop::config::ResolveEnum(coop::config_registry::rows::kerfur_hold_red) == "word";
    return off;
}

uint32_t EidOf(void* actor) {
    const EL::ElementId e = actor ? EL::Registry::Get().EidForActor(actor) : EL::kInvalidId;
    return e == EL::kInvalidId ? 0u : static_cast<uint32_t>(e);
}

// `omega`'s word as it stands. False while its own id, or its held prop's, is not minted yet.
bool Read(void* omega, Payload& p) {
    p = Payload{};
    p.elementId = EidOf(omega);
    void* held = nullptr;
    if (p.elementId == 0 || !KH::ReadHeld(omega, held)) return false;
    if (!held) return true;
    p.heldId = EidOf(held);
    if (p.heldId == 0) return false;
    ue_wrap::FVector loc{};
    ue_wrap::FRotator rot{};
    if (!E::GetComponentRelativeTransform(E::RootComponentOf(held), loc, rot)) return false;
    p.loc[0] = loc.X; p.loc[1] = loc.Y; p.loc[2] = loc.Z;
    p.rot[0] = rot.Pitch; p.rot[1] = rot.Yaw; p.rot[2] = rot.Roll;
    return true;
}

// The POST of a writer of `holdObject`. A held prop's id is minted by its birth's drain, so the tick sends the word.
void OnWriterPost(const sg::Call& c) {
    N::Session* const s = Live(N::Role::Host);
    if (!s || !s->connected() || !K::IsKerfurActor(c.object)) return;   // with no client, the join tells it
    for (const Changed& e : g_changed)
        if (e.omega.Is(c.object)) return;
    Changed e;
    e.omega.Set(c.object);
    e.sinceMs = N::NowMs();
    g_changed.push_back(e);
}

void TickHost(N::Session& s) {
    for (size_t i = 0; i < g_changed.size();) {
        void* const omega = g_changed[i].omega.Get();
        Payload p;
        if (omega && !Read(omega, p)) {
            if (N::NowMs() - g_changed[i].sinceMs < kIdWaitMs) { ++i; continue; }
            UE_LOGW("kerfur_hold: HOST Omega eid=%u holds something with no element id after %llu s -- no client is told",
                    p.elementId, static_cast<unsigned long long>(kIdWaitMs / 1000));
        } else if (omega && WordOff()) {
            UE_LOGW("kerfur_hold: kerfur_hold_red=word -- HOST's word of Omega eid=%u is not sent", p.elementId);
        } else if (omega && s.SendReliable(N::ReliableKind::KerfurHoldState, &p, sizeof(p))) {
            UE_LOGI("kerfur_hold: HOST Omega eid=%u holds eid=%u -- sent to every client", p.elementId, p.heldId);
        }
        g_changed.erase(g_changed.begin() + static_cast<std::ptrdiff_t>(i));
    }
}

// CLIENT: the word shown on this machine's copies. False while one of them is not here.
bool Apply(const Payload& p) {
    void* const omega = EL::LiveActorOfType(static_cast<EL::ElementId>(p.elementId), EL::ElementType::Npc);
    if (!omega || !K::IsKerfurActor(omega)) return false;
    if (p.heldId == 0) {
        if (g_carrying.erase(p.elementId) != 0) {
            KH::CallGrabAnimation(omega, false);
            UE_LOGI("kerfur_hold: CLIENT Omega eid=%u holds nothing", p.elementId);
        }
        return true;
    }
    void* const prop = EL::LivePropActor(static_cast<EL::ElementId>(p.heldId));
    void* const pivot = KH::GrabPivot(omega);
    void* const root = prop ? E::RootComponentOf(prop) : nullptr;
    if (!root || !pivot) return false;
    E::SetActorSimulatePhysics(prop, false);
    E::SetActorEnableCollision(prop, false);   // the game leaves it a query-only body in the Omega's hands: no player takes it there
    const bool hung = E::AttachComponentSnapToTarget(root, pivot) &&
                      E::SetComponentRelativeTransform(root, ue_wrap::FVector{p.loc[0], p.loc[1], p.loc[2]},
                                                       ue_wrap::FRotator{p.rot[0], p.rot[1], p.rot[2]});
    ue_wrap::CachedObjRef& carrying = g_carrying[p.elementId];
    if (!carrying.Is(omega)) KH::CallGrabAnimation(omega, true);
    carrying.Set(omega);
    UE_LOGI("kerfur_hold: CLIENT Omega eid=%u holds its prop eid=%u here (attached=%d)", p.elementId, p.heldId, hung ? 1 : 0);
    return true;
}

}  // namespace

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_watched) return;
    g_watched = true;
    const bool hold = sg::WatchName(kRowHold, kTag, nullptr, &OnWriterPost);
    const bool drop = sg::WatchName(kRowDrop, kTag, nullptr, &OnWriterPost);
    const bool dest = sg::WatchName(kRowDest, kTag, nullptr, &OnWriterPost);
    if (hold && drop && dest) UE_LOGI("kerfur_hold: the watches on what an Omega carries are registered");
    else UE_LOGE("kerfur_hold: a watch was refused (hold=%d drop=%d dest=%d) -- a client may not see what an Omega carries",
                 hold ? 1 : 0, drop ? 1 : 0, dest ? 1 : 0);
}

void Tick() {
    if (!g_changed.empty()) {
        if (N::Session* const s = Live(N::Role::Host)) TickHost(*s);
        else g_changed.clear();
    }
    for (auto& e : g_carrying)
        if (void* const omega = e.second.Get()) KH::FollowHands(omega);
    if (!g_retry) return;
    g_retry = false;
    for (auto it = g_waiting.begin(); it != g_waiting.end();) it = Apply(it->second) ? g_waiting.erase(it) : std::next(it);
}

void SendJoin(int slot) {
    N::Session* const s = Live(N::Role::Host);
    if (!s || WordOff()) return;
    for (void* const omega : K::AllKerfurs()) {
        Payload p;
        if (!Read(omega, p) || p.heldId == 0) continue;
        if (s->SendReliableToSlot(slot, N::ReliableKind::KerfurHoldState, &p, sizeof(p)))
            UE_LOGI("kerfur_hold: HOST Omega eid=%u holds eid=%u -- sent to the joiner in slot %d", p.elementId, p.heldId, slot);
    }
}

bool WellFormed(const Payload& p) {
    if (!EL::Registry::IsAllowedHostAllocatedEid(static_cast<EL::ElementId>(p.elementId))) return false;
    if (p.heldId != 0 && !EL::Registry::IsAllowedHostAllocatedEid(static_cast<EL::ElementId>(p.heldId))) return false;
    for (int i = 0; i < 3; ++i)
        if (!std::isfinite(p.loc[i]) || std::fabs(p.loc[i]) > kMaxOffset || !std::isfinite(p.rot[i]) ||
            std::fabs(p.rot[i]) > 360.f)
            return false;
    return true;
}

void OnState(const Payload& p) {
    if (!Live(N::Role::Client)) return;
    g_waiting.erase(p.elementId);   // the newest word wins
    if (Apply(p)) return;
    if (g_waiting.size() >= kMaxWaiting) {
        UE_LOGW("kerfur_hold: CLIENT %zu Omegas' words wait already -- the word for eid=%u is dropped", g_waiting.size(),
                p.elementId);
        return;
    }
    g_waiting[p.elementId] = p;
    UE_LOGI("kerfur_hold: CLIENT Omega eid=%u or its prop eid=%u has no copy here yet -- the word waits", p.elementId, p.heldId);
}

void OnPropBound(uint32_t /*eid*/) { g_retry = g_retry || !g_waiting.empty(); }
void OnMirrorBound(uint32_t eid) { g_retry = g_retry || g_waiting.count(eid) != 0; }

void OnMirrorEnded(uint32_t eid) {
    g_waiting.erase(eid);
    g_carrying.erase(eid);
}

void OnDisconnect() {
    g_changed.clear();
    g_waiting.clear();
    g_carrying.clear();
    g_retry = false;
}

}  // namespace coop::kerfur_hold_sync
