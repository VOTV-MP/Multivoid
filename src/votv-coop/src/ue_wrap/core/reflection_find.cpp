// ue_wrap/core/reflection_find.cpp -- reflection's finders by name: an object, a class, a function, the
// instances of a class and its default object, with the class cache the walks share. Declared in
// reflection.h.
#include "ue_wrap/core/reflection.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/walk_census.h"

#include <intrin.h>  // _ReturnAddress: a walk names its caller

#include <cwchar>
#include <mutex>
#include <string>
#include <unordered_map>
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
}  // namespace

void* FindObject(const wchar_t* name, const wchar_t* className) {
    if (!name) return nullptr;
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
    const walk_census::ArrayWalk walk(_ReturnAddress());
    const int32_t n = NumObjects();
    for (int32_t i = 0; i < n; ++i) {
        void* obj = ObjectAt(i);
        if (!obj) continue;
        if (!NameEquals(NameOf(obj), className)) continue;
        // A class still being loaded is not found yet: its function list and its properties are linked
        // as its load finishes, so a lookup through it now would miss what it will hold.
        if (SlotFlags(i) & slot_flags::NotYetReadable) continue;
        // Its meta-class identifies it as a class object: every UClass-derived meta-type ends in
        // "Class" (BlueprintGeneratedClass, WidgetBlueprintGeneratedClass, DynamicClass and the
        // rest), so the suffix match resolves blueprint-generated classes too, and the exact name
        // match above already excludes instances, which carry numeric suffixes. Only the handful of
        // name matches pay for the string.
        const std::wstring meta = ClassNameOf(obj);
        if (meta.size() >= 5 && meta.compare(meta.size() - 5, 5, L"Class") == 0) {
            PrimeClassWalk(className, hash, obj);
            return obj;
        }
    }
    return nullptr;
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
    uint64_t hash = 0;
    void* want = BeginClassWalk(className, hash);
    const walk_census::ArrayWalk walk(_ReturnAddress());
    const int32_t n = NumObjects();
    for (int32_t i = 0; i < n; ++i) {
        void* obj = ObjectAt(i);
        if (!obj) continue;
        if (!ObjClassMatches(obj, className, hash, want)) continue;
        // Skip the class default object, named Default__<Class>.
        if (NameStartsWith(NameOf(obj), L"Default__")) continue;
        return obj;
    }
    return nullptr;
}

void* FindClassDefaultObject(const wchar_t* className) {
    if (!className) return nullptr;
    std::wstring defName = L"Default__";
    defName += className;
    return FindObject(defName.c_str());
}

int32_t CountObjectsByClass(const wchar_t* className) {
    if (!className) return 0;
    int32_t count = 0;
    uint64_t hash = 0;
    void* want = BeginClassWalk(className, hash);
    const walk_census::ArrayWalk walk(_ReturnAddress());
    const int32_t n = NumObjects();
    for (int32_t i = 0; i < n; ++i) {
        void* obj = ObjectAt(i);
        if (!obj) continue;
        if (!ObjClassMatches(obj, className, hash, want)) continue;
        if (NameStartsWith(NameOf(obj), L"Default__")) continue;  // skip CDO
        ++count;
    }
    return count;
}

std::vector<void*> FindObjectsByClass(const wchar_t* className) {
    std::vector<void*> out;
    if (!className) return out;
    uint64_t hash = 0;
    void* want = BeginClassWalk(className, hash);
    const walk_census::ArrayWalk walk(_ReturnAddress());
    const int32_t n = NumObjects();
    for (int32_t i = 0; i < n; ++i) {
        void* obj = ObjectAt(i);
        if (!obj) continue;
        if (!ObjClassMatches(obj, className, hash, want)) continue;
        if (NameStartsWith(NameOf(obj), L"Default__")) continue;  // skip CDO
        out.push_back(obj);
    }
    return out;
}

}  // namespace ue_wrap::reflection
