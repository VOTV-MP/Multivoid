// coop/props/save_key.cpp -- see coop/props/save_key.h.

#include "coop/props/save_key.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"

#include <windows.h>

#include <cstdint>

namespace coop::save_key {
namespace {

namespace R = ue_wrap::reflection;

std::string Narrow(const std::wstring& w) {
    std::string s;
    for (wchar_t c : w) s.push_back(c < 128 ? static_cast<char>(c) : '?');
    return s;
}

}  // namespace

std::string KeyOf(void* actor) {
    const int32_t off = actor ? R::FindPropertyOffset(R::ClassOf(actor), L"Key") : -1;
    if (off < 0) return {};
    const R::FName& k = *reinterpret_cast<const R::FName*>(static_cast<char*>(actor) + off);
    if (k.ComparisonIndex == 0) return {};
    std::string s = Narrow(R::ToString(k));
    return s == "None" ? std::string{} : s;
}

std::string AssignKey(void* actor, const char* prefix) {
    std::string k = KeyOf(actor);
    if (!k.empty()) return k;
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(actor), L"GetKey"));
    if (f.valid() && ue_wrap::Call(actor, f)) {
        const R::FName out = f.Get<R::FName>(L"key");
        if (out.ComparisonIndex != 0) k = Narrow(R::ToString(out));
    }
    if (k.empty() || k == "None") {
        static uint32_t s_n = 0;
        k = std::string(prefix) + "_" + std::to_string(::GetTickCount64() % 100000000ull) + "_" + std::to_string(++s_n);
    }
    SetKey(actor, k.c_str());
    return KeyOf(actor);
}

void SetKey(void* actor, const char* key) {
    std::wstring w;
    for (const char* c = key; *c; ++c) w.push_back(static_cast<wchar_t>(*c));
    const R::FName n = ue_wrap::fname_utils::StringToFName(w);
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(actor), L"setKey"));
    if (f.valid() && f.Set<R::FName>(L"key", n)) ue_wrap::Call(actor, f);
}

}  // namespace coop::save_key
