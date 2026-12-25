// coop/dev/pile_take_drill_pick.cpp -- what the host picks or makes for an arm to act on: a pile, a pair of piles, a brick
// stack, a brick. See coop/dev/pile_take_drill.h.

#include "pile_take_drill_detail.h"

#include "coop/player/players_registry.h"

#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/spawner_stamp.h"
#include "ue_wrap/actors/trash_pile.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <algorithm>
#include <string>
#include <vector>

namespace coop::dev::pile_take_drill::detail {
namespace {

namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;
namespace OI = ue_wrap::object_index;

constexpr float kPairCm = 150.f;

bool Where(void* actor, ue_wrap::FVector& out) { return actor && E::TryGetActorLocation(actor, out); }

void CollectStack(void* ctx, void* obj, int32_t) {
    if (obj && R::IsLive(obj) && !R::NameStartsWith(R::NameOf(obj), L"Default__"))
        static_cast<std::vector<void*>*>(ctx)->push_back(obj);
}

// A key the host minted for the second holder of a shared one (coop/props/prop_synth_key).
bool Rekeyed(void* pile) { return ue_wrap::prop::GetInteractableKeyString(pile).rfind(L"rk_", 0) == 0; }

// The piles and stacks no guest can be put beside with a clear line to them, each asked once: a pick that finds nothing is
// tried again every tick. Compared, never read through.
std::vector<void*> g_noStand;

// One behind a wall is no player's to press.
bool CanStandBy(void* thing, const ue_wrap::FVector& at) {
    if (std::find(g_noStand.begin(), g_noStand.end(), thing) != g_noStand.end()) return false;
    if (HasStand(coop::players::Registry::Get().Local(), at, thing)) return true;
    g_noStand.push_back(thing);
    return false;
}

// `stand`: only a pile a guest can be put beside.
void* Nearest(const ue_wrap::FVector& from, int least, void* skip, bool rekeyedOnly, bool stand) {
    void* best = nullptr;
    float bestCm = 0.f;
    for (void* pile : LivePiles()) {
        int total = 0;
        ue_wrap::FVector at{};
        if (pile == skip || !EidOf(pile) || !PileTotal(pile, total) || total < least || !Where(pile, at)) continue;
        const float d = Dist(from, at);
        if ((best && d >= bestCm) || (rekeyedOnly && !Rekeyed(pile)) || (stand && !CanStandBy(pile, at))) continue;
        best = pile;
        bestCm = d;
    }
    return best;
}

}  // namespace

bool PileTotal(void* pile, int& total) {
    int a = 0, b = 0;
    if (!pile || !ue_wrap::trash_pile::ReadAmounts(pile, a, b)) return false;
    total = a + b;
    return true;
}

std::string NoPick(const char* what) {
    return std::string(what) + " (" + std::to_string(g_noStand.size()) + " refused: no side a player sees them from)";
}

void PickReset() { g_noStand.clear(); }

void* NearestPile(const ue_wrap::FVector& from, int least, void* skip, bool stand) {
    return Nearest(from, least, skip, false, stand);
}

void* NearestRekeyedPile(const ue_wrap::FVector& from, int least) { return Nearest(from, least, nullptr, true, true); }

void* PickPair(const ue_wrap::FVector& from, void*& mate) {
    void* first = nullptr;
    float firstCm = 0.f;
    for (void* pile : LivePiles()) {
        ue_wrap::FVector at{}, other{};
        int total = 0;
        if (!EidOf(pile) || !PileTotal(pile, total) || total < 1 || !Where(pile, at)) continue;
        void* const second = Nearest(at, 1, pile, false, false);
        if (!Where(second, other) || Dist(at, other) > kPairCm) continue;
        const float d = Dist(from, at);
        if ((first && d >= firstCm) || !CanStandBy(pile, at)) continue;
        first = pile;
        firstCm = d;
        mate = second;
    }
    return first;
}

void* SpawnBrick(const ue_wrap::FVector& at) {
    void* const cls = ue_wrap::item_spawn::LoadedClass(L"prop_C");
    void* const a = cls ? E::BeginDeferredSpawn(cls, at, ue_wrap::FRotator{}) : nullptr;
    if (!a) return nullptr;
    ue_wrap::prop::WritePropName(a, ue_wrap::fname_utils::StringToFName(L"brick"));
    ue_wrap::spawner_stamp::Stamp(cls, a);
    return E::FinishDeferredSpawn(a, at, ue_wrap::FRotator{}) ? a : nullptr;
}

void* StackNear(const ue_wrap::FVector& from) {
    std::vector<void*> stacks;
    if (void* const cls = OI::ClassByName(L"prop_container_brickstack_C")) OI::ForEachInstance(cls, &CollectStack, &stacks);
    void* best = nullptr;
    float bestCm = 0.f;
    for (void* s : stacks) {
        int n = 0;
        ue_wrap::FVector at{};
        if (!ReadIntOf(s, L"bricks", n) || n < 2 || !Where(s, at)) continue;
        const float d = Dist(from, at);
        if ((best && d >= bestCm) || !CanStandBy(s, at)) continue;
        best = s;
        bestCm = d;
    }
    if (best) return best;
    void* const cls = ue_wrap::item_spawn::LoadedClass(L"prop_container_brickstack_C");
    const ue_wrap::FVector at{from.X + 200.f, from.Y, from.Z};
    void* const a = cls ? E::BeginDeferredSpawn(cls, at, ue_wrap::FRotator{}) : nullptr;
    return a && E::FinishDeferredSpawn(a, at, ue_wrap::FRotator{}) ? a : nullptr;
}

}  // namespace coop::dev::pile_take_drill::detail
