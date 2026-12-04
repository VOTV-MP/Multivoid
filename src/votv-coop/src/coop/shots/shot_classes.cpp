// coop/shots/shot_classes.cpp -- see coop/shots/shot_rows.h. The classes a shot is made of, each resolved once to its UClass.
//
// A class is looked up by name in the object index (one hash lookup, no engine name render) until it is found, then held;
// the held pointers are dropped whenever the index unlists a class, as ue_wrap/world/explosion's table is
// (ClassIdOf compares the resolved classes by pointer). A class the index does not list yet is looked up again at most once a
// second, and until it is found a class is compared with the slot's name instead: the answer never turns false only because
// the class is not indexed yet (a shot of it would be taken for no shot's, which is the unsafe side).

#include "coop/shots/shot_rows.h"

#include "coop/net/net_clock.h"

#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"

#include <cstddef>
#include <cstdint>
#include <cwchar>

namespace coop::shots {
namespace {

namespace OI = ue_wrap::object_index;
namespace R  = ue_wrap::reflection;

// One class name the rows name, in the order first met. The table holds every distinct shotClass and shotClassAlt of kRows.
constexpr size_t kMaxClasses = 16;

// An unresolved class is looked up again after this long.
constexpr uint64_t kRetryMs = 1000;

struct Slot {
    const wchar_t* name = nullptr;   // a row's literal: static storage
    void*          cls  = nullptr;
    bool           show = false;     // a watcher shows a shot of it by a copy (kShowCopyClasses)
    uint64_t       retryAtMs = 0;    // the next lookup of an unresolved class
};
Slot     g_slots[kMaxClasses];
size_t   g_n       = 0;
uint64_t g_version = ~0ull;

bool IsShowName(const wchar_t* name) {
    for (const wchar_t* shown : kShowCopyClasses)
        if (std::wcscmp(name, shown) == 0) return true;
    return false;
}

Slot* Find(const wchar_t* name) {
    for (size_t i = 0; i < g_n; ++i)
        if (std::wcscmp(g_slots[i].name, name) == 0) return &g_slots[i];
    return nullptr;
}

void Add(const wchar_t* name) {
    if (!name || Find(name) || g_n == kMaxClasses) return;
    g_slots[g_n].name = name;
    g_slots[g_n].show = IsShowName(name);
    ++g_n;
}

// The table of the rows' class names, built on first use; the held pointers dropped when the index unlisted a class.
void Sync() {
    if (g_n == 0)
        for (const Row& row : kRows) {
            Add(row.shotClass);
            Add(row.shotClassAlt);
        }
    const uint64_t version = OI::ClassUnlistVersion();
    if (version == g_version) return;
    g_version = version;
    for (size_t i = 0; i < g_n; ++i) {
        g_slots[i].cls       = nullptr;
        g_slots[i].retryAtMs = 0;
    }
}

// The slot's class once the index lists it, held from then on; null while it does not, looked up again at most once a second.
void* Resolved(Slot& s) {
    if (s.cls) return s.cls;
    const uint64_t now = coop::net::NowMs();
    if (now < s.retryAtMs) return nullptr;
    s.cls = OI::ClassByName(s.name);
    if (!s.cls) s.retryAtMs = now + kRetryMs;
    return s.cls;
}

// Whether `cls` is the slot's class: by pointer once the slot resolved, by name until then.
bool IsClassOf(Slot& s, void* cls) {
    if (void* held = Resolved(s)) return cls == held;
    return R::NameEquals(R::NameOf(cls), s.name);
}

bool IsClassNamed(const wchar_t* name, void* cls) {
    if (!name) return false;
    Sync();
    Slot* s = Find(name);
    return s && IsClassOf(*s, cls);
}

}  // namespace

bool ShotClassMatches(const Row& row, void* cls) {
    if (!cls || !row.shotClass) return false;
    return IsClassNamed(row.shotClass, cls) || IsClassNamed(row.shotClassAlt, cls);
}

bool ShotClassIsAlt(const Row& row, void* cls) { return cls && IsClassNamed(row.shotClassAlt, cls); }

bool IsShotActorClass(void* cls) {
    if (!cls) return false;
    Sync();
    for (size_t i = 0; i < g_n; ++i)
        if (IsClassOf(g_slots[i], cls)) return true;
    return false;
}

bool HasShowCopy(void* cls) {
    if (!cls) return false;
    Sync();
    for (size_t i = 0; i < g_n; ++i)
        if (g_slots[i].show && IsClassOf(g_slots[i], cls)) return true;
    return false;
}

}  // namespace coop::shots
