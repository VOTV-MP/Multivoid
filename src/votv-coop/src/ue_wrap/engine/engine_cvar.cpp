// ue_wrap/engine/engine_cvar.cpp -- see ue_wrap/engine/engine_cvar.h.

#include "ue_wrap/engine/engine_cvar.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"

#include <cstdint>
#include <string>

namespace ue_wrap::engine {
namespace {

namespace R = reflection;
namespace P = profile;

void* g_kslCdo = nullptr;  // the KismetSystemLibrary CDO, the static functions' dispatch target
void* g_readFn = nullptr;  // GetConsoleVariableFloatValue

bool Resolve() {
    if (!g_kslCdo) g_kslCdo = R::FindClassDefaultObject(P::name::KismetSystemLibraryClass);
    if (g_kslCdo && !g_readFn) {
        if (void* const cls = R::ClassOf(g_kslCdo)) g_readFn = R::FindFunction(cls, L"GetConsoleVariableFloatValue");
    }
    return g_kslCdo && g_readFn;
}

}  // namespace

bool ReadConsoleVariableFloat(const wchar_t* name, float& out) {
    if (!name || !Resolve()) {
        UE_LOGW("engine: GetConsoleVariableFloatValue unresolved (cdo=%p fn=%p)", g_kslCdo, g_readFn);
        return false;
    }
    // The name FString is a const reference the function only reads: a local buffer is correct, its count includes the terminator.
    std::wstring buf(name);
    R::FString str{};
    str.Data = buf.data();
    str.Num = static_cast<int32_t>(buf.size()) + 1;
    str.Max = str.Num;
    ParamFrame pf(g_readFn);
    if (!pf.valid() || !pf.Set<R::FString>(L"VariableName", str) || !Call(g_kslCdo, pf)) return false;
    out = pf.Get<float>(L"ReturnValue");
    return true;
}

}  // namespace ue_wrap::engine
