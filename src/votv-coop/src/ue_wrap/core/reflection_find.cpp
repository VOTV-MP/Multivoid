// ue_wrap/core/reflection_find.cpp -- reflection's finders by name: an object, a class, a function, the
// instances of a class and its default object. A finder by name asks the object index where it can
// (reflection::ClassIndex) and walks the object array where it cannot; a class's default object is read
// from the class. Declared in reflection.h.
#include "ue_wrap/core/reflection.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/walk_census.h"

#include <intrin.h>  // _ReturnAddress: a walk names its caller

#include <algorithm>
#include <atomic>
#include <climits>
#include <cwchar>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace ue_wrap::reflection {
namespace {

namespace O = profile::off;

// The class-name to UClass cache for the by-class walkers. Primed on the first textual match
// during a normal walk; thereafter a walk compares ClassOf against one pointer, with no name
// render. Entries are revalidated once per walk: a blueprint class dies on world unload and
// its address can be recycled, so a cached class must still be live and still carry the
// expected name before a walk trusts it. Keyed by FNV-1a of the text with the full string
// stored for verification; a collision falls back to the slow path. Mutex-guarded, since
// nothing forbids net-thread lookups.
struct CachedClass {
    std::wstring name;
    // A slot-validated reference: the cache is read on any thread, Alive reads only array slots,
    // and the name deref in BeginClassWalk is reached only behind slot validation, so no SEH probe
    // of a possibly freed class and no first-chance fault for a co-resident handler.
    ue_wrap::CachedObjRef cls;
};
std::mutex g_classCacheMu;
std::unordered_map<uint64_t, CachedClass> g_classCache;

uint64_t Fnv1a(const wchar_t* s) {
    uint64_t h = 1469598103934665603ull;
    for (; *s; ++s) {
        h ^= static_cast<uint64_t>(*s);
        h *= 1099511628211ull;
    }
    return h;
}

// The revalidated cached UClass for the name, or null when unresolved, stale or a hash
// collision. Once per walk, not per object.
void* BeginClassWalk(const wchar_t* className, uint64_t& hashOut) {
    hashOut = Fnv1a(className);
    void* cls = nullptr;
    {
        std::lock_guard<std::mutex> lk(g_classCacheMu);
        auto it = g_classCache.find(hashOut);
        if (it == g_classCache.end()) return nullptr;
        if (::wcscmp(it->second.name.c_str(), className) != 0) return nullptr;  // collision
        cls = it->second.cls.Raw();
    }
    // Revalidated outside the lock, and the order is load-bearing: Alive true means the array slot
    // at the captured index still points at the class (a slot read, valid on any thread), and only
    // then is the unguarded name deref in NameEquals safe; the short-circuit is the guard.
    {
        ue_wrap::CachedObjRef ref;
        {
            std::lock_guard<std::mutex> lk(g_classCacheMu);
            auto it = g_classCache.find(hashOut);
            if (it != g_classCache.end()) ref = it->second.cls;
        }
        void* live = ref.Get();
        if (live && NameEquals(NameOf(live), className)) return live;
    }
    std::lock_guard<std::mutex> lk(g_classCacheMu);
    auto it = g_classCache.find(hashOut);
    if (it != g_classCache.end() && it->second.cls.Raw() == cls) it->second.cls.Reset();
    return nullptr;
}

void PrimeClassWalk(const wchar_t* className, uint64_t hash, void* cls) {
    std::lock_guard<std::mutex> lk(g_classCacheMu);
    auto& e = g_classCache[hash];
    if (e.name.empty()) e.name = className;
    else if (::wcscmp(e.name.c_str(), className) != 0) return;  // collision: leave the first owner
    e.cls.Set(cls);  // fresh from the caller's walk
}

// The per-object match for the walkers. Fast path: a pointer compare against the walk-cached
// class. Slow path: render-compare, and prime the cache on the first hit so the rest of this
// walk and every later walk take the fast path.
inline bool ObjClassMatches(void* obj, const wchar_t* className, uint64_t hash, void*& want) {
    void* cls = ClassOf(obj);
    if (!cls) return false;
    if (want) return cls == want;
    if (!NameEquals(NameOf(cls), className)) return false;
    want = cls;
    PrimeClassWalk(className, hash, cls);
    return true;
}

// The object index's table (SetClassIndex), and the table while it may be asked.
std::atomic<const ClassIndex*> g_index{nullptr};

const ClassIndex* UsableIndex() {
    const ClassIndex* const index = g_index.load(std::memory_order_acquire);
    return index && index->usable() ? index : nullptr;
}

using Visit = void (*)(void* ctx, void* obj, int32_t index);

// Visits, from the object index, every object of exactly the class named, default objects included, in no
// order; one may come twice. False: the index cannot tell now, and the caller walks. True with nothing
// visited: there is no class of the name, or it has no object.
bool EachOfClass(const wchar_t* className, Visit visit, void* ctx) {
    const ClassIndex* const index = UsableIndex();
    if (!index) return false;
    bool sure = false;
    // A class still being loaded counts: the walk hands out what it has of one.
    void* const cls = index->classByName(className, /*loadingToo=*/true, &sure);
    if (!cls) return sure;
    if (index->eachOf(cls, visit, ctx)) return true;
    // Inside a drain the index names the class and does not list its instances: the walk starts with it cached.
    PrimeClassWalk(className, Fnv1a(className), cls);
    return false;
}

// The lowest slot visited: with `name`, of the objects of that name; else of all but the default object.
struct Lowest {
    const wchar_t* name;
    int32_t        index = INT32_MAX;
    void*          obj = nullptr;
};

void TakeLowest(void* ctx, void* obj, int32_t index) {
    auto* const lowest = static_cast<Lowest*>(ctx);
    if (index >= lowest->index) return;
    if (lowest->name ? !NameEquals(NameOf(obj), lowest->name) : IsDefaultObject(obj)) return;
    lowest->index = index;
    lowest->obj = obj;
}

using Found = std::vector<std::pair<int32_t, void*>>;  // slot, object

void TakeInstance(void* ctx, void* obj, int32_t index) {
    if (!IsDefaultObject(obj)) static_cast<Found*>(ctx)->emplace_back(index, obj);
}

// The instances of the class named, each once, in slot order, from the object index. False as EachOfClass.
bool IndexedInstances(const wchar_t* className, std::vector<void*>& out) {
    Found found;
    if (!EachOfClass(className, &TakeInstance, &found)) return false;
    std::sort(found.begin(), found.end());
    found.erase(std::unique(found.begin(), found.end()), found.end());
    out.reserve(found.size());
    for (const auto& f : found) out.push_back(f.second);
    return true;
}

// `site` is the finder's caller, which a walk is counted against (walk_census).
void* WalkClass(const wchar_t* className, void* site) {
    // The cache the three sibling walkers have. Without it every call walked the whole object
    // array rendering a name per entry, and hundreds of call sites paid that; the load case was a
    // class resolved per inbound world-actor spawn while the game-thread pump drained dozens of
    // spawns in one frame. BeginClassWalk revalidates the slot and re-compares the name, so this
    // is the siblings' semantics exactly. A miss is deliberately not cached: a class can load
    // later.
    uint64_t hash = 0;
    // A class still being loaded is not handed out yet, nor walked for: its entry holds for when it is.
    if (void* cached = BeginClassWalk(className, hash))
        return (SlotFlags(InternalIndexOf(cached)) & slot_flags::NotYetReadable) ? nullptr : cached;
    const walk_census::ArrayWalk walk(site);
    const int32_t n = NumObjects();
    for (int32_t i = 0; i < n; ++i) {
        void* obj = ObjectAt(i);
        if (!obj) continue;
        if (!NameEquals(NameOf(obj), className)) continue;
        // A class still being loaded is not found yet: its function list and its properties are linked
        // as its load finishes, so a lookup through it now would miss what it will hold.
        if (SlotFlags(i) & slot_flags::NotYetReadable) continue;
        // The exact name match above already excludes instances, which carry numeric suffixes; only
        // the handful of name matches pay for the meta-class's string.
        if (IsClassObject(obj)) {
            PrimeClassWalk(className, hash, obj);
            return obj;
        }
    }
    return nullptr;
}

void* WalkObjectByClass(const wchar_t* className, void* site) {
    uint64_t hash = 0;
    void* want = BeginClassWalk(className, hash);
    const walk_census::ArrayWalk walk(site);
    const int32_t n = NumObjects();
    for (int32_t i = 0; i < n; ++i) {
        void* obj = ObjectAt(i);
        if (!obj) continue;
        if (!ObjClassMatches(obj, className, hash, want)) continue;
        if (IsDefaultObject(obj)) continue;
        return obj;
    }
    return nullptr;
}

std::vector<void*> WalkObjectsByClass(const wchar_t* className, void* site) {
    std::vector<void*> out;
    uint64_t hash = 0;
    void* want = BeginClassWalk(className, hash);
    const walk_census::ArrayWalk walk(site);
    const int32_t n = NumObjects();
    for (int32_t i = 0; i < n; ++i) {
        void* obj = ObjectAt(i);
        if (!obj) continue;
        if (!ObjClassMatches(obj, className, hash, want)) continue;
        if (IsDefaultObject(obj)) continue;
        out.push_back(obj);
    }
    return out;
}

}  // namespace

void SetClassIndex(const ClassIndex* index) { g_index.store(index, std::memory_order_release); }

bool IsClassObject(void* obj) {
    // A class object's own class is Class or comes from it (BlueprintGeneratedClass and the rest). The
    // name's ending does not tell: a SoundClass is an asset. A meta-class's default object is no class.
    if (!obj || IsDefaultObject(obj)) return false;
    void* meta = ClassOf(obj);
    for (int hops = 0; hops < 16 && meta; ++hops, meta = SuperStructOf(meta))
        if (NameEquals(NameOf(meta), L"Class")) return true;
    return false;
}

bool IsDefaultObject(void* obj) {
    if (!obj) return false;
    const int32_t flags = *reinterpret_cast<const int32_t*>(static_cast<const uint8_t*>(obj) + O::UObject_ObjectFlags);
    return (flags & O::RF_ClassDefaultObject) != 0;
}

void* DefaultObjectOf(void* cls) {
    if (!cls) return nullptr;
    void* const def = *reinterpret_cast<void**>(static_cast<uint8_t*>(cls) + O::UClass_ClassDefaultObject);
    // The class's own pointer; the slot and the class are still asked, so one being torn down is not handed out.
    return def && IsLive(def) && ClassOf(def) == cls ? def : nullptr;
}

void* FindObject(const wchar_t* name, const wchar_t* className) {
    if (!name) return nullptr;
    if (className) {
        Lowest named{name};
        if (EachOfClass(className, &TakeLowest, &named)) return named.obj;
    }
    const walk_census::ArrayWalk walk(_ReturnAddress());
    const int32_t n = NumObjects();
    for (int32_t i = 0; i < n; ++i) {
        void* obj = ObjectAt(i);
        if (!obj) continue;
        if (!NameEquals(NameOf(obj), name)) continue;
        if (className) {
            void* cls = ClassOf(obj);
            if (!cls || !NameEquals(NameOf(cls), className)) continue;
        }
        return obj;
    }
    return nullptr;
}

void* FindClass(const wchar_t* className) {
    if (!className) return nullptr;
    if (const ClassIndex* const index = UsableIndex()) {
        bool sure = false;
        void* const cls = index->classByName(className, /*loadingToo=*/false, &sure);
        if (cls || sure) return cls;
    }
    return WalkClass(className, _ReturnAddress());
}

void* FindFunction(void* owningClass, const wchar_t* funcName) {
    if (!owningClass || !funcName) return nullptr;
    uint64_t fnHash = 0;
    void* fnCls = BeginClassWalk(L"Function", fnHash);
    // The class's own functions are its Children list, at most several hundred entries (672 on
    // KismetMathLibrary, the longest), where the object array holds a quarter of a million; RE-UE4SS
    // reads the same list (reference/RE-UE4SS/UE4SS/src/LuaType/LuaUStruct.cpp:70). Bounded, so a link
    // that loops cannot hold the caller.
    constexpr int32_t kMaxChildren = 65536;
    void* f = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(owningClass) + O::UStruct_Children);
    for (int32_t hops = 0; f && hops < kMaxChildren; ++hops) {
        if (ObjClassMatches(f, L"Function", fnHash, fnCls) && NameEquals(NameOf(f), funcName)) return f;
        f = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(f) + O::UField_Next);
    }
    return nullptr;
}

void* FindObjectByClass(const wchar_t* className) {
    if (!className) return nullptr;
    Lowest instance{nullptr};
    if (EachOfClass(className, &TakeLowest, &instance)) return instance.obj;
    return WalkObjectByClass(className, _ReturnAddress());
}

void* FindClassDefaultObject(const wchar_t* className) {
    if (!className) return nullptr;
    if (const ClassIndex* const index = UsableIndex()) {
        bool sure = false;
        void* const cls = index->classByName(className, /*loadingToo=*/true, &sure);
        if (cls || sure) return DefaultObjectOf(cls);
    }
    // Off the game thread, before the seed, inside a drain: WalkClass passes over a class still loading, whose
    // default object is then not found here; a finder is asked again.
    return DefaultObjectOf(WalkClass(className, _ReturnAddress()));
}

int32_t CountObjectsByClass(const wchar_t* className) {
    if (!className) return 0;
    std::vector<void*> ofClass;
    if (IndexedInstances(className, ofClass)) return static_cast<int32_t>(ofClass.size());
    int32_t count = 0;
    uint64_t hash = 0;
    void* want = BeginClassWalk(className, hash);
    const walk_census::ArrayWalk walk(_ReturnAddress());
    const int32_t n = NumObjects();
    for (int32_t i = 0; i < n; ++i) {
        void* obj = ObjectAt(i);
        if (!obj) continue;
        if (!ObjClassMatches(obj, className, hash, want)) continue;
        if (IsDefaultObject(obj)) continue;
        ++count;
    }
    return count;
}

std::vector<void*> FindObjectsByClass(const wchar_t* className) {
    std::vector<void*> out;
    if (!className) return out;
    if (!IndexedInstances(className, out)) return WalkObjectsByClass(className, _ReturnAddress());
    return out;
}

}  // namespace ue_wrap::reflection
