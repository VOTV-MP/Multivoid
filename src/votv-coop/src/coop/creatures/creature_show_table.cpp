// coop/creatures/creature_show_table.cpp -- see coop/creatures/creature_show_table.h.

#include "coop/creatures/creature_show_table.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/object_path.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"

#include <algorithm>
#include <memory>

namespace coop::creature_show_table {
namespace {

namespace R = ue_wrap::reflection;

constexpr int kMaxChain = 32;  // a super chain that loops cannot hold the caller

struct Cached {
    ue_wrap::CachedObjRef cls;
    Lists lists;
};
std::vector<std::unique_ptr<Cached>> g_cached;

// The engine classes the lists sort by; asked again while one does not resolve.
struct Bases {
    void* sound = nullptr;
    void* effect = nullptr;
    void* montage = nullptr;
    void* component = nullptr;
};

const Bases& EngineBases() {
    static Bases s_bases;
    if (!s_bases.sound) s_bases.sound = R::FindClass(L"SoundBase");
    if (!s_bases.effect) s_bases.effect = R::FindClass(L"ParticleSystem");
    if (!s_bases.montage) s_bases.montage = R::FindClass(L"AnimMontage");
    if (!s_bases.component) s_bases.component = R::FindClass(L"ActorComponent");
    return s_bases;
}

bool Is(void* cls, void* base) { return base && R::IsDescendantOfAny(cls, &base, 1, kMaxChain); }

void Build(void* cls, Lists& out) {
    std::vector<void*> chain;
    for (void* c = cls; c && static_cast<int>(chain.size()) < kMaxChain; c = R::SuperStructOf(c)) chain.push_back(c);

    std::vector<void*> functions, referenced;
    for (void* c : chain) R::ClassFunctions(c, functions);
    out.functions = static_cast<int>(functions.size());
    for (void* f : functions)
        if (!R::ScriptObjectReferences(f, referenced)) ++out.unread;
    std::sort(referenced.begin(), referenced.end());
    referenced.erase(std::unique(referenced.begin(), referenced.end()), referenced.end());
    for (void* o : referenced) {
        const AssetKind kind = KindOf(o);
        if (kind != AssetKind::None) out.assets.push_back({o, ue_wrap::object_path::Of(o), kind});
    }
    std::sort(out.assets.begin(), out.assets.end(), [](const Asset& a, const Asset& b) { return a.path < b.path; });

    void* const component = EngineBases().component;
    for (auto c = chain.rbegin(); c != chain.rend(); ++c)
        for (const R::ObjectPropertyInfo& p : R::ObjectProperties(*c))
            if (Is(p.propertyClass, component)) out.components.push_back({p.name, p.offset, p.propertyClass});
}

}  // namespace

AssetKind KindOf(void* asset) {
    if (!asset) return AssetKind::None;
    const Bases& bases = EngineBases();
    void* const cls = R::ClassOf(asset);
    if (Is(cls, bases.sound)) return AssetKind::Sound;
    if (Is(cls, bases.effect)) return AssetKind::Effect;
    if (Is(cls, bases.montage)) return AssetKind::Montage;
    return AssetKind::None;
}

const Lists* Of(void* cls) {
    UE_ASSERT_GAME_THREAD("creature_show_table::Of");
    if (!cls) return nullptr;
    for (const std::unique_ptr<Cached>& c : g_cached)
        if (c->cls.Is(cls)) return &c->lists;
    // A class object that died leaves its entry: the address may come back as another class.
    g_cached.erase(std::remove_if(g_cached.begin(), g_cached.end(),
                                  [](const std::unique_ptr<Cached>& c) { return !c->cls.Alive(); }),
                   g_cached.end());
    auto built = std::make_unique<Cached>();
    built->cls.Set(cls);
    Build(cls, built->lists);
    g_cached.push_back(std::move(built));
    return &g_cached.back()->lists;
}

int AssetIndex(const Lists& lists, void* asset) {
    for (size_t i = 0; i < lists.assets.size(); ++i)
        if (lists.assets[i].object == asset) return static_cast<int>(i);
    return -1;
}

int ComponentIndex(const Lists& lists, void* actor, void* component) {
    if (!actor || !component) return -1;
    for (size_t i = 0; i < lists.components.size(); ++i)
        if (*reinterpret_cast<void**>(static_cast<uint8_t*>(actor) + lists.components[i].offset) == component)
            return static_cast<int>(i);
    return -1;
}

}  // namespace coop::creature_show_table
