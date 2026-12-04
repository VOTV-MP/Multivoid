// coop/shots/shot_classes.cpp -- see coop/shots/shot_rows.h. The classes a shot is made of, each resolved once to its UClass.
//
// A class is looked up by name in the object index (one hash lookup, no engine name render) until it is found, then held;
// the held pointers are dropped whenever the index unlists a class, as ue_wrap/world/explosion's table is
// (ClassIdOf compares the resolved classes by pointer). A class the index does not list yet answers null and is looked up
// again at the next ask: the class finishing its load moves no number the index could be latched on.

#include "coop/shots/shot_rows.h"

#include "ue_wrap/core/object_index.h"

#include <cstddef>
#include <cstdint>
#include <cwchar>

namespace coop::shots {
namespace {

namespace OI = ue_wrap::object_index;

// One class name the rows name, in the order first met. The table holds every distinct shotClass and shotClassAlt of kRows.
constexpr size_t kMaxClasses = 8;

struct Slot {
    const wchar_t* name = nullptr;   // a row's literal: static storage
    void*          cls  = nullptr;
    bool           show = false;     // a watcher shows a shot of it by a copy (kShowCopyClasses)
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
    for (size_t i = 0; i < g_n; ++i) g_slots[i].cls = nullptr;
}

void* Resolved(Slot& s) {
    if (!s.cls) s.cls = OI::ClassByName(s.name);
    return s.cls;
}

void* ClassPtr(const wchar_t* name) {
    if (!name) return nullptr;
    Sync();
    Slot* s = Find(name);
    return s ? Resolved(*s) : nullptr;
}

}  // namespace

bool ShotClassMatches(const Row& row, void* cls) {
    if (!cls || !row.shotClass) return false;
    if (cls == ClassPtr(row.shotClass)) return true;
    return row.shotClassAlt && cls == ClassPtr(row.shotClassAlt);
}

bool ShotClassIsAlt(const Row& row, void* cls) {
    return cls && row.shotClassAlt && cls == ClassPtr(row.shotClassAlt);
}

bool IsShotActorClass(void* cls) {
    if (!cls) return false;
    Sync();
    for (size_t i = 0; i < g_n; ++i)
        if (cls == Resolved(g_slots[i])) return true;
    return false;
}

bool HasShowCopy(void* cls) {
    if (!cls) return false;
    Sync();
    for (size_t i = 0; i < g_n; ++i)
        if (g_slots[i].show && cls == Resolved(g_slots[i])) return true;
    return false;
}

}  // namespace coop::shots
