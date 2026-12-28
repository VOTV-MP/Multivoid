// coop/world/spill_decal_class.cpp -- see coop/world/spill_decal_class.h.

#include "coop/world/spill_decal_class.h"

#include "coop/world/spill_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"

#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/gc_pin.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"

#include <cstddef>
#include <cstdint>
#include <cwchar>

namespace coop::spill_sync {
namespace {

// The decal classes the lane receives, each with the /Game path of its Blueprint (the game's own package of the class:
// /Game/objects/<class>.<class>_C). Every decal class a sender of the lane carries is a row: the four liquids a grime
// projectile leaves (grime_coffee_C, grime_beer_C, grime_wine_C, grime_gasoline_C), the wind's fallen leaves, the blood the
// blood master and the monsters' and bodies' own graphs leave (grime_blood2_C and its drip), a poo's splat
// and the oil prank's stain.
struct DecalRow {
    const wchar_t* name;
    const wchar_t* path;
};
constexpr DecalRow kDecalClasses[] = {
    {L"grime_coffee_C", L"/Game/objects/grime_coffee.grime_coffee_C"},
    {L"grime_beer_C", L"/Game/objects/grime_beer.grime_beer_C"},
    {L"grime_wine_C", L"/Game/objects/grime_wine.grime_wine_C"},
    {L"grime_gasoline_C", L"/Game/objects/grime_gasoline.grime_gasoline_C"},
    {L"grime_fallenLeaves_C", L"/Game/objects/grime_fallenLeaves.grime_fallenLeaves_C"},
    {L"grime_blood2_C", L"/Game/objects/grime_blood2.grime_blood2_C"},
    {L"grime_blood2_drip_C", L"/Game/objects/grime_blood2_drip.grime_blood2_drip_C"},
    {L"grime_poo_C", L"/Game/objects/grime_poo.grime_poo_C"},
    {L"grime_oil_C", L"/Game/objects/grime_oil.grime_oil_C"},
};
constexpr int kDecalClassCount = static_cast<int>(sizeof(kDecalClasses) / sizeof(kDecalClasses[0]));
ue_wrap::GcPin g_decalPins[kDecalClassCount];
bool g_decalLoadFailed[kDecalClassCount] = {};   // a load that found nothing, or a class it could not pin: not tried again
bool g_decalCounted[kDecalClassCount] = {};      // the class stood after a load of the table's: counted once
uint32_t g_classesLoaded = 0;

// The spill drill's class-load red arm: a decal class this process has not met is not loaded from the lane's table.
bool ClassLoadOff() {
    static const bool off = ::coop::config::ResolveFlag(::coop::config_registry::rows::spill_class_load_off);
    return off;
}

// Names compare without case, as the object index compares a class name.
int RowOf(const std::wstring& name) {
    for (int i = 0; i < kDecalClassCount; ++i)
        if (_wcsicmp(name.c_str(), kDecalClasses[i].name) == 0) return i;
    return -1;
}

}  // namespace

bool IsLaneClass(const std::wstring& name) { return RowOf(name) >= 0; }

void* DecalClassOf(const std::wstring& name) {
    const int row = RowOf(name);
    if (row < 0) return nullptr;   // an allow-list: a name outside the table is never resolved, loaded or not
    namespace OI = ue_wrap::object_index;
    const DecalRow& r = kDecalClasses[row];
    // The index answers null until it has applied the engine's announcements, so a class the game has loaded but the index
    // has not heard of yet is asked for after a drain, before anything is loaded.
    void* found = OI::ClassByName(r.name);
    if (!found && OI::DrainAll() != SIZE_MAX) found = OI::ClassByName(r.name);
    if (found) {
        if (g_decalPins[row].Held() && !g_decalCounted[row]) {   // the class this lane loaded stands in the index now: counted once
            g_decalCounted[row] = true;
            ++g_classesLoaded;
        }
        return found;
    }
    // A row whose class this lane loaded and pinned is only waiting for the index: the drain above is its retry, and nothing
    // is loaded, pinned or logged again.
    if (ClassLoadOff() || g_decalLoadFailed[row] || g_decalPins[row].Held()) return nullptr;
    void* loaded = ue_wrap::asset_load::LoadObjectByPath(r.path);
    UE_LOGI("spill: the %ls class was not loaded here; loading %ls by its table path %s", r.name, r.path,
            loaded ? "found it" : "did not find it");
    if (!loaded || !g_decalPins[row].Pin(loaded)) {
        if (loaded) UE_LOGE("spill: the %ls class loaded but could not be pinned -- not used", r.name);
        g_decalLoadFailed[row] = true;
        return nullptr;
    }
    // The load announced the class; it stands in the index after a drain. A class not there yet is asked for again at the
    // next word, by the drain above, and this line is said once per row, as the load is.
    const bool drained = OI::DrainAll() != SIZE_MAX;
    void* cls = OI::ClassByName(r.name);
    if (!cls) {
        UE_LOGW("spill: the %ls class is loaded and pinned but not visible in the object index yet (drain %s)", r.name,
                drained ? "ran" : "could not run");
        return nullptr;
    }
    g_decalCounted[row] = true;
    ++g_classesLoaded;
    return cls;
}

size_t DecalClassCount() { return static_cast<size_t>(kDecalClassCount); }

const wchar_t* DecalClassName(size_t row) { return row < DecalClassCount() ? kDecalClasses[row].name : L""; }

bool DecalClassLoadedHere(const wchar_t* name) {
    namespace OI = ue_wrap::object_index;
    void* found = OI::ClassByName(name);
    if (!found && OI::DrainAll() != SIZE_MAX) found = OI::ClassByName(name);
    return found != nullptr;
}

uint32_t ClassesLoaded() { return g_classesLoaded; }

bool LoadedFromTable(const wchar_t* className) {
    const int row = className ? RowOf(className) : -1;
    return row >= 0 && g_decalPins[row].Held();
}

}  // namespace coop::spill_sync
