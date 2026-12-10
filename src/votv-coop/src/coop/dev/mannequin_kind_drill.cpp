// coop/dev/mannequin_kind_drill.cpp -- see coop/dev/mannequin_kind_drill.h.
// WHAT IT MEASURES. A fresh game holds no prop_wAlien_C (the spawner places prop_wMannequin_C only), so the host spawns one
// and asks the walker lane's own lister and recogniser about it. Before the lane listed subclasses the answer was "not a
// walker": its sync, its hunt and its hit path all passed the actor by. The object index's birth event is the readiness: a
// listener is registered first, the spawn is drained to the index in the same game-thread step, and the verdict is said only
// when the listener has heard the actor.

#include "coop/dev/mannequin_kind_drill.h"

#include "coop/dev/dev_gate.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/actors/ambient_creature.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <windows.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace coop::dev::mannequin_kind_drill {
namespace {

namespace AC = ue_wrap::ambient_creature;
namespace E  = ue_wrap::engine;
namespace OI = ue_wrap::object_index;
namespace R  = ue_wrap::reflection;
using coop::rig_verdict::Outcome;

constexpr const char* kTag = "mannequin-kind";
constexpr const wchar_t* kAlienPath = L"/Game/objects/prop_wAlien.prop_wAlien_C";
constexpr float kAheadCm = 300.f;
constexpr float kLiftCm = 150.f;

// The gate (a seeded index, no backlog, a host with a pawn) that never opens ends the arm as INVALID after this long: a bound
// that only ever says INVALID, never a verdict.
constexpr uint64_t kGateBoundMs = 240000;

bool     g_said = false;        // the verdict is said: the arm does nothing more
uint64_t g_firstMs = 0;         // the first step of a host, for the gate's bound
void*    g_spawned = nullptr;   // game thread: the actor the listener waits for
bool     g_born = false;        // game thread: the index announced g_spawned

void OnCreated(void*, void* obj, void*, int32_t) {
    if (obj && obj == g_spawned) g_born = true;
}

// The listener lives from the construction to the end of the step, on every path out of it.
struct BirthWatch {
    OI::Listener listener{nullptr, &OnCreated, nullptr};
    BirthWatch() { OI::AddListener(listener); g_spawned = nullptr; g_born = false; }
    ~BirthWatch() { OI::RemoveListener(listener); g_spawned = nullptr; }
};

void Invalid(const char* why) {
    AC::DebugWalkerExactOnly(false);
    g_said = true;
    coop::rig_verdict::Say(kTag, Outcome::Invalid, "%s", why);
}

bool Contains(const std::vector<void*>& v, void* actor) { return std::find(v.begin(), v.end(), actor) != v.end(); }

}  // namespace

void Tick(coop::net::Session* session, bool exact) {
    if (g_said || !session || !coop::roster::LocalIsHost() || !coop::dev_gate::Allowed()) return;
    const uint64_t now = ::GetTickCount64();
    if (!g_firstMs) g_firstMs = now;
    void* const local = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    const bool gate = OI::IsSeeded() && OI::Backlog() == 0 && local && R::IsLive(local) && E::TryGetActorLocation(local, at);
    if (!gate) {
        if (now - g_firstMs > kGateBoundMs) Invalid("the index was not seeded, or the host had no pawn, within the bound");
        return;
    }

    // The walker class may be listed only once its subclass has loaded (a fresh game has no mannequin yet), so the subclass
    // loads first and the index takes the class loads before the base is asked for.
    void* const cls = ue_wrap::asset_load::LoadObjectByPath(kAlienPath);
    if (!cls) return Invalid("prop_wAlien_C did not load");
    if (OI::DrainAll() == SIZE_MAX) return Invalid("the object index could not be brought current");
    void* const base = AC::WalkerClass();
    if (!base) return Invalid("prop_wMannequin_C is not listed after prop_wAlien_C loaded");
    if (cls == base || !R::IsDescendantOfAny(cls, &base, 1, 8)) return Invalid("prop_wAlien_C is not a subclass of the walker");

    if (exact) AC::DebugWalkerExactOnly(true);
    BirthWatch watch;
    void* const actor = E::SpawnActor(cls, ue_wrap::FVector{at.X + kAheadCm, at.Y, at.Z + kLiftCm});
    if (!actor) return Invalid("prop_wAlien_C did not spawn");
    g_spawned = actor;
    if (OI::DrainAll() == SIZE_MAX || !g_born) {
        E::DestroyActor(actor);
        return Invalid("the object index did not announce the spawned actor");
    }

    std::vector<void*> listed;
    AC::ListWalkers(listed);
    const bool inList = Contains(listed, actor);
    const bool recognised = AC::IsWalker(actor);
    UE_LOGI("[MANNEQUIN-KIND] %s: prop_wAlien_C %p born; ListWalkers=%zu holds it=%d, IsWalker=%d", exact ? "red (exact)" : "green",
            actor, listed.size(), inList ? 1 : 0, recognised ? 1 : 0);
    E::DestroyActor(actor);
    if (exact) AC::DebugWalkerExactOnly(false);
    g_said = true;
    if (inList && recognised) coop::rig_verdict::Say(kTag, Outcome::Pass, "the lane lists and recognises a subclass of the walker");
    else
        coop::rig_verdict::Say(kTag, Outcome::Fail, "the lane %s a subclass of the walker (listed=%d recognised=%d)",
                               inList || recognised ? "half takes" : "misses", inList ? 1 : 0, recognised ? 1 : 0);
}

}  // namespace coop::dev::mannequin_kind_drill
