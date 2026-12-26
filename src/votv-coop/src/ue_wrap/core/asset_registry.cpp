// ue_wrap/core/asset_registry.cpp -- see ue_wrap/core/asset_registry.h.

#include "ue_wrap/core/asset_registry.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"

#include <cstring>
#include <memory>
#include <string>

namespace ue_wrap::asset_registry {
namespace {

namespace R = ue_wrap::reflection;

// The ways the registry can fail a function here, each said once in the process whoever asked first. A later caller
// hears the answer alone, so it says under its own prefix that its question was not answered.
struct Said {
    bool part = false, object = false, frame = false, dispatch = false;
};

// The size of FAssetData and the offsets of its three names.
struct Layout {
    int32_t size = 0, package = -1, asset = -1, cls = -1;
    bool readable() const { return size > 0 && package >= 0 && asset >= 0 && cls >= 0; }
};

Layout LayoutOf(void* assetData) {
    Layout l;
    if (!assetData) return l;
    for (const auto& field : R::EnumerateStructFields(assetData)) {
        if (field.name == L"PackageName") l.package = field.offset;
        else if (field.name == L"AssetName") l.asset = field.offset;
        else if (field.name == L"AssetClass") l.cls = field.offset;
    }
    l.size = R::StructSize(assetData);
    return l;
}

// The registry object and one function of its interface class. GetAssetRegistry answers a TScriptInterface, whose first
// word is the object.
bool Reach(const wchar_t* functionName, Said& said, void*& registry, void*& function) {
    void* const helpers = R::FindClassDefaultObject(L"AssetRegistryHelpers");
    void* const getRegistry = helpers ? R::FindFunction(R::ClassOf(helpers), L"GetAssetRegistry") : nullptr;
    void* const iface = R::FindClass(L"AssetRegistry");
    function = iface ? R::FindFunction(iface, functionName) : nullptr;
    if (!getRegistry || !function) {
        if (!said.part)
            UE_LOGW("asset_registry: the asset registry is not reachable (helpers=%p GetAssetRegistry=%p %ls=%p)", helpers,
                    getRegistry, functionName, function);
        said.part = true;
        return false;
    }
    registry = nullptr;
    ParamFrame f(getRegistry);
    struct ScriptInterface { void* obj; void* iface; };
    if (f.valid() && Call(helpers, f)) registry = f.Get<ScriptInterface>(L"ReturnValue").obj;
    if (!registry || !R::IsLive(registry)) {
        if (!said.object) UE_LOGW("asset_registry: GetAssetRegistry returned no live object");
        said.object = true;
        return false;
    }
    return true;
}

}  // namespace

int32_t RowSize() {
    UE_ASSERT_GAME_THREAD("asset_registry::RowSize");
    void* const assetData = R::FindObject(L"AssetData", L"ScriptStruct");
    return assetData ? R::StructSize(assetData) : 0;
}

int Visit(const wchar_t* root, bool recursive, const std::function<void(const Row&)>& visit) {
    UE_ASSERT_GAME_THREAD("asset_registry::Visit");
    static Said said;
    void* registry = nullptr;
    void* query = nullptr;
    if (!Reach(L"GetAssetsByPath", said, registry, query)) return -1;
    void* const assetData = R::FindObject(L"AssetData", L"ScriptStruct");
    const Layout layout = LayoutOf(assetData);
    if (!layout.readable()) {
        static bool s_said = false;
        if (!s_said)
            UE_LOGW("asset_registry: the AssetData layout is not readable (AssetData=%p size=%d package@%d name@%d class@%d)",
                    assetData, layout.size, layout.package, layout.asset, layout.cls);
        s_said = true;
        return -1;
    }
    ParamFrame f(query);
    if (!f.valid()) {
        if (!said.frame) UE_LOGW("asset_registry: no frame for GetAssetsByPath");
        said.frame = true;
        return -1;
    }
    f.Set<R::FName>(L"PackagePath", fname_utils::StringToFName(root));
    f.Set<uint8_t>(L"bRecursive", recursive ? 1 : 0);
    f.Set<uint8_t>(L"bIncludeOnlyOnDiskAssets", 1);
    const bool called = Call(registry, f);
    // The array the engine wrote into the frame is the engine's and goes back to its allocator on every way out, an empty
    // answer's too. Each row's tag map holds a reference that is not released, so what a visit leaves is bounded and small.
    struct RawArray { uint8_t* data; int32_t num; int32_t max; };
    const RawArray rows = f.Get<RawArray>(L"OutAssetData");
    const std::unique_ptr<uint8_t, void (*)(void*)> buffer(rows.data, &R::EngineFree);
    if (!called) {
        if (!said.dispatch) UE_LOGW("asset_registry: GetAssetsByPath dispatch failed");
        said.dispatch = true;
        return -1;
    }
    const int32_t count = rows.data && rows.num > 0 ? rows.num : 0;
    for (int32_t i = 0; i < count; ++i) {
        Row row;
        row.raw = rows.data + static_cast<size_t>(i) * static_cast<size_t>(layout.size);
        std::memcpy(&row.package, row.raw + layout.package, sizeof(row.package));
        std::memcpy(&row.asset, row.raw + layout.asset, sizeof(row.asset));
        std::memcpy(&row.cls, row.raw + layout.cls, sizeof(row.cls));
        visit(row);
    }
    return count;
}

bool Scan(const wchar_t* root) {
    UE_ASSERT_GAME_THREAD("asset_registry::Scan");
    static Said said;
    void* registry = nullptr;
    void* scan = nullptr;
    if (!Reach(L"ScanPathsSynchronous", said, registry, scan)) return false;
    ParamFrame f(scan);
    if (!f.valid() || f.ParamOffset(L"InPaths") < 0 || f.ParamOffset(L"bForceRescan") < 0) {
        if (!said.frame)
            UE_LOGW("asset_registry: ScanPathsSynchronous has an unexpected signature (InPaths@%d bForceRescan@%d)",
                    f.ParamOffset(L"InPaths"), f.ParamOffset(L"bForceRescan"));
        said.frame = true;
        return false;
    }
    // The engine reads the list and keeps nothing of it: the array and its one string stay ours, so no allocator is
    // crossed. An FString's count holds the terminator.
    std::wstring path(root);
    const int32_t length = static_cast<int32_t>(path.size()) + 1;
    const R::FString item{path.data(), length, length};
    struct RawStrings { const R::FString* data; int32_t num; int32_t max; };
    f.Set<RawStrings>(L"InPaths", RawStrings{&item, 1, 1});
    f.Set<uint8_t>(L"bForceRescan", 1);
    if (!Call(registry, f)) {
        if (!said.dispatch) UE_LOGW("asset_registry: ScanPathsSynchronous dispatch failed");
        said.dispatch = true;
        return false;
    }
    return true;
}

}  // namespace ue_wrap::asset_registry
