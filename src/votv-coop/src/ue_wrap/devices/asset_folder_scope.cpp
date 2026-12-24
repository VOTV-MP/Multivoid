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
UE_FACT_FN(kRowAddHint, "asset_folder_scope", L"lib_C", L"addHint", Declared);
UE_FACT_FN(kRowCreateConfig, "asset_folder_scope", L"ui_printer_C", L"createConfig", Declared);
constexpr int kTag = 0x41465331;      // 'AFS1'
constexpr int kTagHint = 0x41465348;  // 'AFSH'
constexpr int kTagCfg = 0x41465343;   // 'AFSC'
constexpr int kTagScreen = 0x41465350;  // 'AFSP'

Scope* g_top = nullptr;  // game thread: the innermost living scope
bool g_screenHeld = false;  // game thread: HoldScreenConfig
uint64_t g_opened = 0;      // game thread: ScopesOpened

sg::Verdict OnHeldConfigPre(const sg::Call&) { return sg::Verdict::Cancel; }

// Whether the Blueprint frame that made `call` is a function named `name`.
bool From(const sg::Call& call, const wchar_t* name) {
    return call.callerFunction && R::NameEquals(R::NameOf(call.callerFunction), name);
}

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
    // The loader's reads of a model's folder. Everybody else is answered by the game, with the player's own.
    if (!From(call, L"loadPrinterMesh") && !From(call, L"gatherConfigInfo")) return sg::Verdict::Run;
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

// A failed load raises two hints, the loader's own (its message names the file by its full path) and load's; the
// printer's selectMesh and print raise their own from its ubergraph (the import errors, and the import's success toast).
sg::Verdict Scope::OnAddHintPre(const sg::Call& call) {
    if (!g_top || (!From(call, L"loadPrinterMesh") && !From(call, L"load") &&
                   !From(call, L"ExecuteUbergraph_3dPrinterAnim")))
        return sg::Verdict::Run;
    return sg::Verdict::Cancel;
}

// The printer screen writes a default properties.cfg for a model that lacks one, asking for the folder itself: under a
// scope that would be a file of ours in the player's own folder. It only writes and returns nothing.
sg::Verdict Scope::OnCreateConfigPre(const sg::Call&) {
    return g_top ? sg::Verdict::Cancel : sg::Verdict::Run;
}

uint64_t ScopesOpened() { return g_opened; }

Scope::Scope(std::wstring folder) : folder_(std::move(folder)), outer_(g_top) {
    if (outer_) {
        active_ = outer_->active_;
    } else {
        ++g_opened;
        active_ = sg::WatchName(kRowGetAssetFolder, kTag, &Scope::OnGetAssetFolderPre, nullptr) &&
                  sg::NameWatchLive(kRowGetAssetFolder, kTag);
        active_ = active_ && sg::WatchName(kRowCreateConfig, kTagCfg, &Scope::OnCreateConfigPre, nullptr) &&
                  sg::NameWatchLive(kRowCreateConfig, kTagCfg);
        if (!active_) UE_LOGW("asset_folder_scope: the gate refused the GetAssetFolder or createConfig watch");
        if (!sg::WatchName(kRowAddHint, kTagHint, &Scope::OnAddHintPre, nullptr))
            UE_LOGW("asset_folder_scope: the gate refused the addHint watch -- a failed load's hints show");
    }
    g_top = this;
}

Scope::~Scope() {
    g_top = outer_;
    if (outer_) return;
    sg::UnwatchName(kRowGetAssetFolder, kTag, &Scope::OnGetAssetFolderPre, nullptr);
    sg::UnwatchName(kRowAddHint, kTagHint, &Scope::OnAddHintPre, nullptr);
    sg::UnwatchName(kRowCreateConfig, kTagCfg, &Scope::OnCreateConfigPre, nullptr);
}

bool HoldScreenConfig(bool on) {
    const bool was = g_screenHeld;
    if (on == was) return was;
    if (!on) {
        sg::UnwatchName(kRowCreateConfig, kTagScreen, &OnHeldConfigPre, nullptr);
    } else if (!sg::WatchName(kRowCreateConfig, kTagScreen, &OnHeldConfigPre, nullptr)) {
        UE_LOGW("asset_folder_scope: the gate refused the held createConfig watch -- the screen's button still writes");
        return was;
    }
    g_screenHeld = on;
    return was;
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
