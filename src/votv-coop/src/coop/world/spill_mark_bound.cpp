// coop/world/spill_mark_bound.cpp -- see coop/world/spill_mark_bound.h.

#include "coop/world/spill_mark_bound.h"

#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <cstdint>
#include <vector>

namespace coop::spill_sync {
namespace {

namespace OI = ue_wrap::object_index;
namespace R = ue_wrap::reflection;

constexpr float kPooReachCm = 400.f;   // a splat of a step lies where the player stood, a few metres from the poo it stepped on

void* g_pooCls = nullptr;       // prop_poo_C as the object index listed it
uint64_t g_pooListing = 0;      // that listing's identity: a class unloaded and loaded again is another
std::vector<void*> g_pooKinds;  // the classes at or below prop_poo_C that have an instance, as of g_kindsVersion
uint64_t g_kindsVersion = ~0ull;
void* g_kindsRoot = nullptr;

void* PooClass() {
    if (g_pooCls && OI::ClassListingId(g_pooCls) == g_pooListing) return g_pooCls;
    g_pooCls = OI::ClassByName(L"prop_poo_C");
    g_pooListing = g_pooCls ? OI::ClassListingId(g_pooCls) : 0;
    return g_pooCls;
}

struct KindCtx {
    void* root;
    std::vector<void*>* out;
};

// The class set only moves when a class gains its first instance or loses its last, which is when this list changes.
void RefreshKinds(void* root) {
    const uint64_t v = OI::ClassSetVersion();
    if (v == g_kindsVersion && root == g_kindsRoot) return;
    g_kindsVersion = v;
    g_kindsRoot = root;
    g_pooKinds.clear();
    KindCtx ctx{root, &g_pooKinds};
    OI::ForEachClass([](void* c, void* cls, void*) {
        auto& k = *static_cast<KindCtx*>(c);
        if (R::IsDescendantOfAny(cls, &k.root, 1)) k.out->push_back(cls);
    }, &ctx);
}

struct NearCtx {
    ue_wrap::FVector at;
    float cm2;
    bool found;
};

}  // namespace

bool PooNear(const ue_wrap::FVector& at) {
    void* const root = PooClass();
    if (!root) return false;
    RefreshKinds(root);
    NearCtx ctx{at, kPooReachCm * kPooReachCm, false};
    for (void* cls : g_pooKinds) {
        OI::ForEachInstance(cls, [](void* c, void* obj, int32_t) {
            auto& n = *static_cast<NearCtx*>(c);
            ue_wrap::FVector l{};
            if (n.found || !obj || !R::IsLive(obj) || R::NameStartsWith(R::NameOf(obj), L"Default__") ||
                !ue_wrap::engine::TryGetActorLocation(obj, l))
                return;
            const float dx = l.X - n.at.X, dy = l.Y - n.at.Y, dz = l.Z - n.at.Z;
            n.found = dx * dx + dy * dy + dz * dz <= n.cm2;
        }, &ctx);
        if (ctx.found) return true;
    }
    return false;
}

bool IsPoo(void* actor) {
    void* base = PooClass();
    return base && actor && R::IsDescendantOfAny(R::ClassOf(actor), &base, 1);
}

}  // namespace coop::spill_sync
