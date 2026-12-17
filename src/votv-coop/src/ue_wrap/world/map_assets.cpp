// ue_wrap/world/map_assets.cpp -- see ue_wrap/world/map_assets.h.

#include "ue_wrap/world/map_assets.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"

#include <chrono>
#include <cstdint>
#include <cstring>
#include <cwctype>
#include <string>
#include <unordered_map>

namespace ue_wrap::map_assets {
namespace {

namespace R = ue_wrap::reflection;

constexpr const wchar_t* kScanRoot = L"/Game";

// Lower-cased map name -> its package path, built once from the registry; `built` says the walk happened and read something.
std::unordered_map<std::wstring, std::wstring> g_maps;
bool g_built = false;

std::wstring Lower(std::wstring s) {
    for (wchar_t& c : s) c = static_cast<wchar_t>(std::towlower(c));
    return s;
}

// One walk over every asset under /Game, keeping the World assets. The registry object comes from the helper library's
// GetAssetRegistry (a TScriptInterface, whose first word is the object); the query is IAssetRegistry::GetAssetsByPath.
bool Build() {
    const auto started = std::chrono::steady_clock::now();
    void* const helpers = R::FindClassDefaultObject(L"AssetRegistryHelpers");
    void* const getRegistry = helpers ? R::FindFunction(R::ClassOf(helpers), L"GetAssetRegistry") : nullptr;
    void* const iface = R::FindClass(L"AssetRegistry");
    void* const query = iface ? R::FindFunction(iface, L"GetAssetsByPath") : nullptr;
    void* const assetData = R::FindObject(L"AssetData", L"ScriptStruct");
    if (!getRegistry || !query || !assetData) {
        UE_LOGW("map_assets: the asset registry is not reachable (helpers=%p GetAssetRegistry=%p GetAssetsByPath=%p "
                "AssetData=%p)", helpers, getRegistry, query, assetData);
        return false;
    }
    void* registry = nullptr;
    {
        ParamFrame f(getRegistry);
        struct ScriptInterface { void* obj; void* iface; };
        if (f.valid() && Call(helpers, f)) registry = f.Get<ScriptInterface>(L"ReturnValue").obj;
    }
    if (!registry || !R::IsLive(registry)) {
        UE_LOGW("map_assets: GetAssetRegistry returned no live object");
        return false;
    }
    int32_t offPkg = -1, offAsset = -1, offClass = -1;
    for (const auto& fld : R::EnumerateStructFields(assetData)) {
        if (fld.name == L"PackageName") offPkg = fld.offset;
        else if (fld.name == L"AssetName") offAsset = fld.offset;
        else if (fld.name == L"AssetClass") offClass = fld.offset;
    }
    const int32_t stride = R::StructSize(assetData);
    if (stride <= 0 || offPkg < 0 || offAsset < 0 || offClass < 0) {
        UE_LOGW("map_assets: the AssetData layout is not readable (size=%d package@%d name@%d class@%d)", stride, offPkg,
                offAsset, offClass);
        return false;
    }
    ParamFrame f(query);
    if (!f.valid()) return false;
    f.Set<R::FName>(L"PackagePath", fname_utils::StringToFName(kScanRoot));
    f.Set<uint8_t>(L"bRecursive", 1);
    f.Set<uint8_t>(L"bIncludeOnlyOnDiskAssets", 1);
    if (!Call(registry, f)) {
        UE_LOGW("map_assets: GetAssetsByPath dispatch failed");
        return false;
    }
    struct RawArray { uint8_t* data; int32_t num; int32_t max; };
    const RawArray arr = f.Get<RawArray>(L"OutAssetData");
    if (!arr.data || arr.num <= 0) {
        if (arr.data) R::EngineFree(arr.data);   // an empty answer may still own a buffer
        UE_LOGW("map_assets: GetAssetsByPath('%ls') returned no assets", kScanRoot);
        return false;
    }
    // The asset class is an FName with a few dozen distinct values: whether it is World is decided once per name index.
    std::unordered_map<int32_t, bool> isWorld;
    for (int32_t i = 0; i < arr.num; ++i) {
        const uint8_t* row = arr.data + static_cast<size_t>(i) * static_cast<size_t>(stride);
        R::FName cls{};
        std::memcpy(&cls, row + offClass, sizeof(cls));
        auto it = isWorld.find(cls.ComparisonIndex);
        if (it == isWorld.end()) it = isWorld.emplace(cls.ComparisonIndex, R::NameEquals(cls, L"World")).first;
        if (!it->second) continue;
        R::FName pkg{}, asset{};
        std::memcpy(&pkg, row + offPkg, sizeof(pkg));
        std::memcpy(&asset, row + offAsset, sizeof(asset));
        g_maps.emplace(Lower(R::ToString(asset)), R::ToString(pkg));
    }
    // The array's buffer is the engine's and goes back to its allocator; the rows' tag maps keep their references, which
    // the one walk of the process leaves, as the class resolver's walk does.
    R::EngineFree(arr.data);
    const long long ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count();
    UE_LOGI("map_assets: asset registry walk of %ls: %d assets, %zu maps, %lld ms (the one walk of the process)", kScanRoot,
            arr.num, g_maps.size(), ms);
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
