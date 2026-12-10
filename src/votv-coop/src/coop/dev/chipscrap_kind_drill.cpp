// coop/dev/chipscrap_kind_drill.cpp -- see coop/dev/chipscrap_kind_drill.h.
// WHAT IT MEASURES. A fresh game's piles are the base class, so the host spawns each subclass itself and asks the lane's own
// place search (chip_scrap_sync::DebugResolvePlace, the function a client's ask without an element runs) for the pile at its
// spot. The spawn is read when the object index has announced the actor: a listener is added first, taken back on every path
// out of the check, and the spawn is drained to the index in the same game-thread step.

#include "coop/dev/chipscrap_kind_drill.h"

#include "coop/dev/dev_gate.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster.h"
#include "coop/props/chip_scrap_sync.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <windows.h>

#include <cstddef>
#include <cstdint>

namespace coop::dev::chipscrap_kind_drill {
namespace {

namespace E  = ue_wrap::engine;
namespace OI = ue_wrap::object_index;
namespace R  = ue_wrap::reflection;
using coop::rig_verdict::Outcome;

constexpr const char* kTag = "chipscrap-kind";
constexpr const wchar_t* kLeavesPath = L"/Game/objects/actorChipPile_leaves.actorChipPile_leaves_C";
constexpr const wchar_t* kEriePath = L"/Game/objects/actorChipPile_erie.actorChipPile_erie_C";
constexpr float kAheadCm = 400.f;
constexpr float kLiftCm = 100.f;
// The gate (a seeded index, no backlog, a host with a pawn) that never opens ends the arm as INVALID after this long: a bound
// that only ever says INVALID, never a verdict.
constexpr uint64_t kGateBoundMs = 240000;

bool     g_said = false;
uint64_t g_firstMs = 0;      // the first step of a host, for the gate's bound
void*    g_spawned = nullptr;   // game thread: the actor the listener waits for
bool     g_born = false;        // game thread: the index announced g_spawned

void OnCreated(void*, void* obj, void*, int32_t) {
    if (obj && obj == g_spawned) g_born = true;
}

// The listener lives from the construction to the end of the check, on every path out of it.
struct BirthWatch {
    OI::Listener listener{nullptr, &OnCreated, nullptr};
    BirthWatch() { OI::AddListener(listener); g_spawned = nullptr; g_born = false; }
    ~BirthWatch() { OI::RemoveListener(listener); g_spawned = nullptr; }
};

void Invalid(const char* why) {
    g_said = true;
    coop::rig_verdict::Say(kTag, Outcome::Invalid, "%s", why);
}

// Spawn one pile of `path` at `at`, read once the index has announced it, ask the lane's search for the pile at the pile's own
// place, and take the pile away. False (INVALID said) when the pile could not be spawned or read.
bool Ask(const wchar_t* path, const ue_wrap::FVector& at, void*& pile, void*& answer) {
    void* const cls = ue_wrap::asset_load::LoadObjectByPath(path);
    if (!cls) { Invalid("a pile class did not load"); return false; }
    if (OI::DrainAll() == SIZE_MAX) { Invalid("the object index could not be brought current"); return false; }
    BirthWatch watch;
    pile = E::SpawnActor(cls, at);
    if (!pile) { Invalid("a pile did not spawn"); return false; }
    g_spawned = pile;
    ue_wrap::FVector place{};
    const bool announced = OI::DrainAll() != SIZE_MAX && g_born;
    const bool placed = announced && E::TryGetActorLocation(pile, place);
    if (placed) answer = coop::chip_scrap_sync::DebugResolvePlace(place.X, place.Y, place.Z);
    if (R::IsLive(pile)) E::DestroyActor(pile);
    if (!announced) { Invalid("the object index did not announce the spawned pile"); return false; }
    if (!placed) { Invalid("the spawned pile's place did not read"); return false; }
    return true;
}

}  // namespace

void Tick(coop::net::Session* session, const char* arm) {
    if (g_said || !session || !coop::roster::LocalIsHost() || !coop::dev_gate::Allowed()) return;
    const uint64_t now = ::GetTickCount64();
    if (!g_firstMs) g_firstMs = now;
    ue_wrap::FVector at{};
    void* const local = coop::players::Registry::Get().Local();
    const bool gate = OI::IsSeeded() && OI::Backlog() == 0 && local && R::IsLive(local) && E::TryGetActorLocation(local, at);
    if (!gate) {
        if (now - g_firstMs > kGateBoundMs) Invalid("the index was not seeded, or the host had no pawn, within the bound");
        return;
    }

    const ue_wrap::FVector spot{at.X + kAheadCm, at.Y, at.Z + kLiftCm};
    void* leaves = nullptr;
    void* leavesAnswer = nullptr;
    if (!Ask(kLeavesPath, spot, leaves, leavesAnswer)) return;
    void* erie = nullptr;
    void* erieAnswer = nullptr;
    if (!Ask(kEriePath, spot, erie, erieAnswer)) return;

    const bool keptTaken = leavesAnswer == leaves;
    const bool excludedTaken = erieAnswer == erie;
    UE_LOGI("[CHIPSCRAP-KIND] %s: leaves pile %p answer %p (taken=%d); erie pile %p answer %p (taken=%d)", arm, leaves,
            leavesAnswer, keptTaken ? 1 : 0, erie, erieAnswer, excludedTaken ? 1 : 0);
    g_said = true;
    if (keptTaken && !excludedTaken)
        coop::rig_verdict::Say(kTag, Outcome::Pass, "the search takes the leaves pile and leaves the erie pile");
    else
        coop::rig_verdict::Say(kTag, Outcome::Fail, "the search %s the leaves pile and %s the erie pile",
                               keptTaken ? "takes" : "misses", excludedTaken ? "takes" : "leaves");
}

}  // namespace coop::dev::chipscrap_kind_drill
