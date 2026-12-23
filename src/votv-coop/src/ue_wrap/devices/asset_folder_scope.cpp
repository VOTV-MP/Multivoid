// ue_wrap/devices/asset_folder_scope.cpp -- see ue_wrap/devices/asset_folder_scope.h.

#include "ue_wrap/devices/asset_folder_scope.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/facts/function_row.h"

#include <utility>

namespace ue_wrap::asset_folder_scope {
namespace {

namespace R = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowGetAssetFolder, "asset_folder_scope", L"lib_C", L"GetAssetFolder", Declared);
constexpr int kTag = 0x41465331;  // 'AFS1'

Scope* g_top = nullptr;  // game thread: the innermost living scope

void Count(Tally& t, void* callerFunction) {
    ++t.calls;
    for (int i = 0; i < t.callerCount; ++i)
        if (t.callers[i].function == callerFunction) {
            ++t.callers[i].calls;
            return;
        }
    if (t.callerCount < Tally::kCallers) t.callers[t.callerCount++] = {callerFunction, 1};
}

}  // namespace

sg::Verdict Scope::OnGetAssetFolderPre(const sg::Call& call) {
    Scope* const top = g_top;
    if (!top) return sg::Verdict::Run;
    Count(top->tally_, call.callerFunction);
    static R::ParamOffset sPath{L"path"};
    const int32_t off = sPath.Of(call.function);
    uint8_t* const out = off >= 0 ? sg::OutParamPtr(call, off) : nullptr;
    // The caller's own FString: a fresh buffer is minted into it and the one it held is freed.
    if (!out || !ue_wrap::field_io::WriteFStringField(out, 0, top->folder_)) {
        UE_LOGW("asset_folder_scope: a GetAssetFolder call could not be answered -- the game's own body runs");
        return sg::Verdict::Run;
    }
    ++top->tally_.answered;
    return sg::Verdict::Cancel;
}

Scope::Scope(std::wstring folder) : folder_(std::move(folder)), outer_(g_top) {
    if (outer_) {
        active_ = outer_->active_;
    } else {
        active_ = sg::WatchName(kRowGetAssetFolder, kTag, &Scope::OnGetAssetFolderPre, nullptr) &&
                  sg::NameWatchLive(kRowGetAssetFolder, kTag);
        if (!active_) UE_LOGW("asset_folder_scope: the gate refused the GetAssetFolder watch");
    }
    g_top = this;
}

Scope::~Scope() {
    g_top = outer_;
    if (!outer_) sg::UnwatchName(kRowGetAssetFolder, kTag, &Scope::OnGetAssetFolderPre, nullptr);
}

bool Ask(void* worldContext, std::wstring& folder) {
    void* const lib = R::FindClassDefaultObject(L"lib_C");
    void* const fn = lib ? R::FindDispatchFunctionCached(R::ClassOf(lib), L"GetAssetFolder") : nullptr;
    ue_wrap::ParamFrame f(fn);
    if (!fn || !worldContext || !f.valid() || !f.Set<bool>(L"skipCreation", true) ||
        !f.Set<void*>(L"__WorldContext", worldContext) || !ue_wrap::Call(lib, f))
        return false;
    const int32_t off = f.ParamOffset(L"path");
    if (off < 0) return false;
    folder = ue_wrap::field_io::ReadFStringAt(f.data(), off);
    // The answer's buffer is the engine's, and this frame is its only holder.
    R::FString answer{};
    if (f.GetRaw(L"path", &answer, sizeof(answer)) && answer.Data) R::EngineFree(answer.Data);
    return true;
}

}  // namespace ue_wrap::asset_folder_scope
