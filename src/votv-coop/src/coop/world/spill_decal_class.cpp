// coop/world/spill_decal_class.cpp -- see coop/world/spill_decal_class.h.

#include "coop/world/spill_decal_class.h"

#include "coop/world/spill_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"

#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/gc_pin.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"

namespace coop::spill_sync {
namespace {

// The decal classes the lane receives, each with the /Game path of its Blueprint (the game's own package of the class:
// /Game/objects/<class>.<class>_C).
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
};
constexpr int kDecalClassCount = static_cast<int>(sizeof(kDecalClasses) / sizeof(kDecalClasses[0]));
ue_wrap::GcPin g_decalPins[kDecalClassCount];
bool g_decalLoadTried[kDecalClassCount] = {};
uint32_t g_classesLoaded = 0;

// The spill drill's class-load red arm: a decal class this process has not met is not loaded from the lane's table.
bool ClassLoadOff() {
    static const bool off = ::coop::config::ResolveFlag(::coop::config_registry::rows::spill_class_load_off);
    return off;
}

}  // namespace

void* DecalClassOf(const std::wstring& name) {
    if (void* cls = ue_wrap::object_index::ClassByName(name.c_str())) return cls;
    for (int i = 0; i < kDecalClassCount; ++i) {
        if (name != kDecalClasses[i].name) continue;
        if (ClassLoadOff() || g_decalLoadTried[i]) return nullptr;
        g_decalLoadTried[i] = true;
        void* loaded = ue_wrap::asset_load::LoadObjectByPath(kDecalClasses[i].path);
        if (loaded) g_decalPins[i].Pin(loaded);
        UE_LOGI("spill: the %ls class was not loaded here; loading %ls by its table path %s", kDecalClasses[i].name,
                kDecalClasses[i].path, loaded ? "found it" : "did not find it");
        if (!loaded) return nullptr;
        ++g_classesLoaded;
        return ue_wrap::object_index::ClassByName(name.c_str());
    }
    return nullptr;
}

uint32_t ClassesLoaded() { return g_classesLoaded; }

bool LoadedFromTable(const wchar_t* className) {
    for (int i = 0; i < kDecalClassCount; ++i)
        if (className && std::wstring(className) == kDecalClasses[i].name) return g_decalPins[i].Held();
    return false;
}

}  // namespace coop::spill_sync
