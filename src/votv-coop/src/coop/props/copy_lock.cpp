// coop/props/copy_lock.cpp -- see coop/props/copy_lock.h.

#include "coop/props/copy_lock.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/props/named_child.h"  // IsNamedKey: a part of the base computer

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/body_lock.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_physics.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace coop::copy_lock {
namespace {

namespace E  = ue_wrap::engine;
namespace PR = ue_wrap::prop;

constexpr uint64_t kSayFromLocks = 1024;   // the counts are said at each doubling of the locks made, from here on

struct Held {
    ue_wrap::CachedObjRef actor;
    ue_wrap::CachedObjRef mesh;
    E::BodyLockSaved saved;
    ue_wrap::FVector at{};       // the pose the lock was made at
    ue_wrap::FRotator turn{};
    bool atRest = false;         // held after a resting End or a snapshot, not by a row
};
// The copies under a row and the parts at rest: a handful in play, several hundred while the zero gravity event floats them.
std::vector<Held> g_held;
std::unordered_map<void*, size_t> g_at;   // an actor's address -> its place in g_held, in step with it

// The farthest a body stood from its lock, and the most it was turned from it.
struct Slip { float cm = 0.f, deg = 0.f; };

// The session's counts, said at its end and on the way there.
uint64_t g_locks = 0;            // every lock made, a renewal too
uint64_t g_lockNs = 0;           // the time they took
uint64_t g_worstNs = 0;
size_t   g_mostHeld = 0;
std::chrono::steady_clock::time_point g_secondFrom{};   // the second the locks are being counted in
size_t   g_inSecond = 0;
size_t   g_mostInSecond = 0;
Slip     g_rowSlip;              // of the copies under a row
Slip     g_restSlip;             // of the parts held at rest

// The developer red arm: no copy takes a lock. Resolved once.
bool Off() {
    static const bool off = coop::config::ResolveFlag(::coop::config_registry::rows::copy_lock_off);
    return off;
}

void Say(const char* when) {
    size_t atRest = 0;
    for (const Held& h : g_held) atRest += h.atRest ? 1 : 0;
    UE_LOGI("copy_lock: %s -- %llu locks made, mean %.1f us, worst %.1f us, most %zu held at once, most %zu in one second, "
            "worst slip under a row %.2f cm %.2f deg, at rest %.2f cm %.2f deg, %zu held at rest", when,
            static_cast<unsigned long long>(g_locks), static_cast<double>(g_lockNs) / 1000.0 / static_cast<double>(g_locks),
            static_cast<double>(g_worstNs) / 1000.0, g_mostHeld, g_mostInSecond, static_cast<double>(g_rowSlip.cm),
            static_cast<double>(g_rowSlip.deg), static_cast<double>(g_restSlip.cm), static_cast<double>(g_restSlip.deg), atRest);
}

bool Make(void* mesh) {
    const auto from = std::chrono::steady_clock::now();
    const bool ok = E::LockBody(mesh);
    const auto ns = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - from).count());
    ++g_locks;
    g_lockNs += ns;
    g_worstNs = std::max(g_worstNs, ns);
    if (from - g_secondFrom >= std::chrono::seconds(1)) {
        g_secondFrom = from;
        g_inSecond = 0;
    }
    g_mostInSecond = std::max(g_mostInSecond, ++g_inSecond);
    if (g_locks >= kSayFromLocks && (g_locks & (g_locks - 1)) == 0) Say("so far");
    return ok;
}

// The address alone may be a dead actor's, used again: the reference is asked too.
Held* Find(void* actor) {
    const auto it = g_at.find(actor);
    return it != g_at.end() && g_held[it->second].actor.Is(actor) ? &g_held[it->second] : nullptr;
}

// The body gets its settings back. A body that is gone is not called.
void Release(const Held& h, const char* why) {
    void* const mesh = h.mesh.Get();
    if (mesh) E::UnlockBody(mesh, h.saved);
    if (h.atRest) UE_LOGI("copy_lock: %p is held at rest no longer (%s)", h.actor.Raw(), why);
}

void Erase(size_t i, const char* why) {
    Release(g_held[i], why);
    g_at.erase(g_held[i].actor.Raw());
    if (i + 1 != g_held.size()) {   // the last one takes its place
        g_held[i] = std::move(g_held.back());
        g_at[g_held[i].actor.Raw()] = i;
    }
    g_held.pop_back();
}

void Measure(const Held& h, void* actor, Slip& worst) {
    ue_wrap::FVector at{};
    ue_wrap::FRotator turn{};
    if (!E::TryGetRootPoseRaw(actor, at, turn)) return;
    worst.cm = std::max(worst.cm, std::hypot(std::hypot(at.X - h.at.X, at.Y - h.at.Y), at.Z - h.at.Z));
    worst.deg = std::max(worst.deg, E::RotatorAngleDeg(turn, h.turn));
}

}  // namespace

bool Holdable(void* actor, void* mesh) {
    UE_ASSERT_GAME_THREAD("copy_lock::Holdable");
    if (Off() || !actor || !mesh) return false;
    if (E::RootComponentOf(actor) != mesh || !E::IsComponentSimulatingPhysics(mesh)) return false;
    void* parent = nullptr;
    if (!E::GetAttachParentActor(actor, parent) || parent) return false;
    E::AttachedCharacter rider{};
    return E::AttachedCharactersOf(actor, &rider, 1) == 0;
}

bool Lock(void* actor, void* mesh) {
    UE_ASSERT_GAME_THREAD("copy_lock::Lock");
    ue_wrap::FVector at{};
    ue_wrap::FRotator turn{};
    if (!actor || !mesh || !E::TryGetRootPoseRaw(actor, at, turn)) return false;
    if (Held* h = Find(actor)) {
        const bool same = at.X == h->at.X && at.Y == h->at.Y && at.Z == h->at.Z &&
                          turn.Pitch == h->turn.Pitch && turn.Yaw == h->turn.Yaw && turn.Roll == h->turn.Roll;
        h->atRest = false;
        h->at = at;
        h->turn = turn;
        return same || Make(mesh);
    }
    Held h;
    if (!E::ReadBodyLock(mesh, h.saved)) return false;
    if (!Make(mesh)) {
        E::UnlockBody(mesh, h.saved);   // the six flags were written ahead of the call that did not run
        return false;
    }
    h.actor.Set(actor);
    h.mesh.Set(mesh);
    h.at = at;
    h.turn = turn;
    if (const auto gone = g_at.find(actor); gone != g_at.end()) Erase(gone->second, "it is gone");   // its address, used again
    g_held.push_back(std::move(h));
    g_at[actor] = g_held.size() - 1;
    g_mostHeld = std::max(g_mostHeld, g_held.size());
    return true;
}

void Unlock(void* actor, const char* why) {
    if (g_held.empty()) return;
    UE_ASSERT_GAME_THREAD("copy_lock::Unlock");
    if (Find(actor)) Erase(g_at[actor], why);
}

void HoldAtRest(void* actor) {
    UE_ASSERT_GAME_THREAD("copy_lock::HoldAtRest");
    if (!actor || !PR::IsDescendantOfProp(actor) || !coop::named_child::IsNamedKey(PR::GetInteractableKeyString(actor)))
        return;
    void* const mesh = PR::GetStaticMesh(actor);
    if (!Holdable(actor, mesh)) {
        Unlock(actor, "it takes no lock at rest");
        return;
    }
    const Held* const before = Find(actor);
    const bool wasAtRest = before && before->atRest;
    if (!Lock(actor, mesh)) return;
    Held* const h = Find(actor);
    h->atRest = true;
    if (!wasAtRest)
        UE_LOGI("copy_lock: %p '%ls' is held at rest at (%.1f,%.1f,%.1f)", actor,
                PR::GetInteractableKeyString(actor).c_str(), h->at.X, h->at.Y, h->at.Z);
}

bool HeldAtRest(void* actor) {
    UE_ASSERT_GAME_THREAD("copy_lock::HeldAtRest");
    const Held* const h = Find(actor);
    return h && h->atRest && h->actor.Get() == actor;
}

size_t HeldAtRestCount() {
    UE_ASSERT_GAME_THREAD("copy_lock::HeldAtRestCount");
    size_t n = 0;
    for (const Held& h : g_held) n += h.atRest && h.actor.Get() ? 1 : 0;
    return n;
}

void MeasureSlip(void* actor) {
    if (g_held.empty()) return;
    UE_ASSERT_GAME_THREAD("copy_lock::MeasureSlip");
    const Held* const h = Find(actor);
    if (h) Measure(*h, actor, g_rowSlip);
}

void Tick(bool (*inAHand)(void* actor)) {
    if (g_held.empty()) return;
    UE_ASSERT_GAME_THREAD("copy_lock::Tick");
    for (size_t i = 0; i < g_held.size();) {
        const Held& h = g_held[i];
        void* const actor = h.actor.Get();
        if (!actor || inAHand(actor)) {
            Erase(i, actor ? "a hand took it" : "it is gone");
            continue;
        }
        // A copy under a row is measured by its drive, ahead of the drive's write (MeasureSlip).
        if (h.atRest) Measure(h, actor, g_restSlip);
        ++i;
    }
}

void OnDisconnect() {
    if (g_locks) Say("session end");
    for (const Held& h : g_held) Release(h, "the session ended");
    g_held.clear();
    g_at.clear();
    g_locks = g_lockNs = g_worstNs = 0;
    g_mostHeld = g_inSecond = g_mostInSecond = 0;
    g_secondFrom = {};
    g_rowSlip = g_restSlip = Slip{};
}

}  // namespace coop::copy_lock
