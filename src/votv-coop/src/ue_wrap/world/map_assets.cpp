// ue_wrap/world/map_assets.cpp -- see ue_wrap/world/map_assets.h.

#include "ue_wrap/world/map_assets.h"

#include "ue_wrap/core/asset_registry.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"

#include <chrono>
#include <cstdint>
#include <cwctype>
#include <string>
#include <unordered_map>

namespace ue_wrap::map_assets {
namespace {

namespace R  = ue_wrap::reflection;
namespace AR = ue_wrap::asset_registry;

constexpr const wchar_t* kScanRoot = L"/Game";

// Lower-cased map name -> its package path, built once from the registry; `built` says the walk happened and read something.
std::unordered_map<std::wstring, std::wstring> g_maps;
bool g_built = false;

std::wstring Lower(std::wstring s) {
    for (wchar_t& c : s) c = static_cast<wchar_t>(std::towlower(c));
    return s;
}

// One walk over every asset under /Game, keeping the World assets.
bool Build() {
    const auto started = std::chrono::steady_clock::now();
    // The asset class is an FName with a few dozen distinct values: whether it is World is decided once per name index.
    std::unordered_map<int32_t, bool> isWorld;
    const int rows = AR::Visit(kScanRoot, true, [&](const AR::Row& row) {
        auto it = isWorld.find(row.cls.ComparisonIndex);
        if (it == isWorld.end())
            it = isWorld.emplace(row.cls.ComparisonIndex, R::NameEquals(row.cls, L"World")).first;
        if (!it->second) return;
        g_maps.emplace(Lower(R::ToString(row.asset)), R::ToString(row.package));
    });
    if (rows < 0) {  // asset_registry says the cause, once for all who ask
        static bool s_said = false;
        if (!s_said) UE_LOGW("map_assets: the asset registry did not answer -- a map cannot be looked up by name");
        s_said = true;
        return false;
    }
    if (rows == 0) {
        UE_LOGW("map_assets: GetAssetsByPath('%ls') returned no assets", kScanRoot);
        return false;
    }
    const long long ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count();
    UE_LOGI("map_assets: asset registry walk of %ls: %d assets, %zu maps, %lld ms (the one walk of the process)", kScanRoot,
            rows, g_maps.size(), ms);
    return !g_maps.empty();
}

}  // namespace

Lookup Find(const std::wstring& name, std::wstring& packagePath) {
    packagePath.clear();
    if (!g_built) g_built = Build();
    if (!g_built) return Lookup::Unreachable;
    const auto it = g_maps.find(Lower(name));
    if (it == g_maps.end()) return Lookup::Absent;
    packagePath = it->second;
    return Lookup::Found;
}

}  // namespace ue_wrap::map_assets
