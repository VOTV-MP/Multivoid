// ui/mod_settings/mod_settings_calls.cpp -- see ui/mod_settings/mod_settings_calls.h.

#include "ui/mod_settings/mod_settings_calls.h"

#include "mod_settings_detail.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fstring_utils.h"
#include "ue_wrap/core/ftext_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"

#include <cstdint>
#include <string>

namespace ui::mod_settings::calls {
namespace {

namespace R = ue_wrap::reflection;
using detail::kTag;

void* Resolve(void* obj, const wchar_t* cls, const wchar_t* fn) {
    if (!obj) return nullptr;
    void* c = cls ? R::FindClass(cls) : R::ClassOf(obj);
    void* f = c ? R::FindFunction(c, fn) : nullptr;
    if (!f) UE_LOGW("%s: %ls::%ls did not resolve", kTag, cls ? cls : L"<own class>", fn);
    return f;
}

constexpr int32_t kStringBytes = 16;

}  // namespace

bool Void(void* obj, const wchar_t* cls, const wchar_t* fn) {
    void* f = Resolve(obj, cls, fn);
    if (!f) return false;
    ue_wrap::ParamFrame frame(f);
    return frame.valid() && ue_wrap::Call(obj, frame);
}

bool SetBool(void* obj, const wchar_t* cls, const wchar_t* fn, const wchar_t* param, bool v) {
    void* f = Resolve(obj, cls, fn);
    if (!f) return false;
    ue_wrap::ParamFrame frame(f);
    return frame.valid() && frame.Set<bool>(param, v) && ue_wrap::Call(obj, frame);
}

bool SetFloat(void* obj, const wchar_t* cls, const wchar_t* fn, const wchar_t* param, float v) {
    void* f = Resolve(obj, cls, fn);
    if (!f) return false;
    ue_wrap::ParamFrame frame(f);
    return frame.valid() && frame.Set<float>(param, v) && ue_wrap::Call(obj, frame);
}

bool SetByte(void* obj, const wchar_t* cls, const wchar_t* fn, const wchar_t* param, uint8_t v) {
    void* f = Resolve(obj, cls, fn);
    if (!f) return false;
    ue_wrap::ParamFrame frame(f);
    return frame.valid() && frame.Set<uint8_t>(param, v) && ue_wrap::Call(obj, frame);
}

bool SetString(void* obj, const wchar_t* cls, const wchar_t* fn, const wchar_t* param, const wchar_t* s) {
    void* f = Resolve(obj, cls, fn);
    if (!f) return false;
    ue_wrap::ParamFrame frame(f);
    uint8_t header[kStringBytes] = {};
    return frame.valid() && ue_wrap::fstring_utils::MintFString(s, header) &&
           frame.SetRaw(param, header, kStringBytes) && ue_wrap::Call(obj, frame);
}

bool SetText(void* obj, const wchar_t* cls, const wchar_t* fn, const wchar_t* param, const wchar_t* s) {
    void* f = Resolve(obj, cls, fn);
    if (!f) return false;
    ue_wrap::ParamFrame frame(f);
    uint8_t text[ue_wrap::ftext_utils::kFTextSize] = {};
    return frame.valid() && ue_wrap::ftext_utils::MintFText(s, text) &&
           frame.SetRaw(param, text, ue_wrap::ftext_utils::kFTextSize) && ue_wrap::Call(obj, frame);
}

bool GetBool(void* obj, const wchar_t* cls, const wchar_t* fn, bool& out) {
    void* f = Resolve(obj, cls, fn);
    if (!f) return false;
    ue_wrap::ParamFrame frame(f);
    if (!frame.valid() || !ue_wrap::Call(obj, frame)) return false;
    out = frame.Get<bool>(L"ReturnValue");
    return true;
}

bool GetFloat(void* obj, const wchar_t* cls, const wchar_t* fn, float& out) {
    void* f = Resolve(obj, cls, fn);
    if (!f) return false;
    ue_wrap::ParamFrame frame(f);
    if (!frame.valid() || !ue_wrap::Call(obj, frame)) return false;
    out = frame.Get<float>(L"ReturnValue");
    return true;
}

bool GetString(void* obj, const wchar_t* cls, const wchar_t* fn, std::wstring& out) {
    void* f = Resolve(obj, cls, fn);
    if (!f) return false;
    ue_wrap::ParamFrame frame(f);
    if (!frame.valid() || !ue_wrap::Call(obj, frame)) return false;
    const R::FString s = frame.Get<R::FString>(L"ReturnValue");
    out = s.Data && s.Num > 1 ? std::wstring(s.Data, static_cast<size_t>(s.Num - 1)) : std::wstring();
    // The returned string is a copy the engine allocated into our frame: it is ours to give back.
    if (s.Data) R::EngineFree(s.Data);
    return true;
}

bool GetText(void* obj, const wchar_t* cls, const wchar_t* fn, std::wstring& out) {
    void* f = Resolve(obj, cls, fn);
    if (!f) return false;
    ue_wrap::ParamFrame frame(f);
    if (!frame.valid() || !ue_wrap::Call(obj, frame)) return false;
    uint8_t text[ue_wrap::ftext_utils::kFTextSize] = {};
    if (!frame.GetRaw(L"ReturnValue", text, ue_wrap::ftext_utils::kFTextSize)) return false;
    out = ue_wrap::ftext_utils::FTextToString(text);
    return true;
}

bool FilterWidget(void* worldContext, const wchar_t* name, const wchar_t* prompt, bool& match) {
    // The default object is found by a walk of the object array, so it is resolved once and again only when it died.
    static ue_wrap::CachedObjRef libRef;
    static void* filterFn = nullptr;
    void* lib = libRef.Get();
    if (!lib) {
        lib = R::FindClassDefaultObject(L"lib_C");
        libRef.Set(lib);
        filterFn = lib ? R::FindFunction(R::ClassOf(lib), L"filterWidget") : nullptr;
    }
    void* const fn = lib ? filterFn : nullptr;
    if (!fn || !worldContext) return false;
    ue_wrap::ParamFrame frame(fn);
    // The function only reads both strings, so they stand in our buffers for the call (ue_wrap/core/fstring_utils.h): it is asked
    // for every row at every new search text, and a minted string is never freed.
    std::wstring nameText = name, promptText = prompt;
    const auto inPlace = [](std::wstring& s) {
        const int32_t num = static_cast<int32_t>(s.size()) + 1;
        return R::FString{s.data(), num, num};
    };
    const R::FString nameStr = inPlace(nameText), promptStr = inPlace(promptText);
    if (!frame.valid() || !frame.SetRaw(L"widgetName", &nameStr, sizeof(nameStr)) ||
        !frame.SetRaw(L"searchPrompt", &promptStr, sizeof(promptStr)) || !frame.Set<void*>(L"__WorldContext", worldContext) ||
        !ue_wrap::Call(lib, frame))
        return false;
    match = frame.Get<bool>(L"ReturnValue");
    return true;
}

std::string Narrow(const std::wstring& w) {
    std::string s;
    for (wchar_t c : w) s.push_back(c < 0x20 || c == L'"' ? ' ' : (c < 128 ? static_cast<char>(c) : '?'));
    return s;
}

}  // namespace ui::mod_settings::calls
