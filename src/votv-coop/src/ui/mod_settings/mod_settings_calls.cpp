// ui/mod_settings/mod_settings_calls.cpp -- see ui/mod_settings/mod_settings_calls.h.

#include "ui/mod_settings/mod_settings_calls.h"

#include "mod_settings_detail.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/fstring_utils.h"
#include "ue_wrap/core/ftext_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"

#include <cstdint>
#include <cstring>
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

// The offset of `prop` on the object's class when it is declared as a property of the type `type` (the engine's own name for
// it: "IntProperty"), else -1 with the reason said.
int32_t TypedOffset(void* obj, const wchar_t* prop, const wchar_t* type) {
    int32_t off = -1;
    std::wstring have;
    if (!obj || !R::PropertyOffsetAndClass(R::ClassOf(obj), prop, off, have) || off < 0) {
        UE_LOGW("%s: property %ls not found", kTag, prop);
        return -1;
    }
    if (have != type) {
        UE_LOGW("%s: property %ls is a %ls, not a %ls: not written", kTag, prop, have.c_str(), type);
        return -1;
    }
    return off;
}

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

bool WriteInt(void* obj, const wchar_t* prop, int32_t v) {
    const int32_t off = TypedOffset(obj, prop, L"IntProperty");
    if (off < 0) return false;
    std::memcpy(static_cast<uint8_t*>(obj) + off, &v, sizeof(v));
    return true;
}

bool WritePtr(void* obj, const wchar_t* prop, void* v) {
    const int32_t off = TypedOffset(obj, prop, L"ObjectProperty");
    if (off < 0) return false;
    std::memcpy(static_cast<uint8_t*>(obj) + off, &v, sizeof(v));
    return true;
}

bool WriteName(void* obj, const wchar_t* prop, const wchar_t* name) {
    const int32_t off = TypedOffset(obj, prop, L"NameProperty");
    const R::FName n = ue_wrap::fname_utils::StringToFName(name);
    if (off < 0 || n.ComparisonIndex == 0) {
        UE_LOGW("%s: name property %ls not written (offset %d)", kTag, prop, off);
        return false;
    }
    std::memcpy(static_cast<uint8_t*>(obj) + off, &n, sizeof(n));
    return true;
}

bool WriteText(void* obj, const wchar_t* prop, const wchar_t* s) {
    const int32_t off = TypedOffset(obj, prop, L"TextProperty");
    uint8_t text[ue_wrap::ftext_utils::kFTextSize] = {};
    if (off < 0 || !ue_wrap::ftext_utils::MintFText(s, text)) {
        UE_LOGW("%s: text property %ls not written (offset %d)", kTag, prop, off);
        return false;
    }
    std::memcpy(static_cast<uint8_t*>(obj) + off, text, sizeof(text));
    return true;
}

int32_t TArrayNum(void* obj, const wchar_t* prop) {
    const int32_t off = obj ? R::FindPropertyOffset(R::ClassOf(obj), prop) : -1;
    if (off < 0) return -1;
    int32_t num = 0;
    std::memcpy(&num, static_cast<uint8_t*>(obj) + off + sizeof(void*), sizeof(num));
    return num;
}

std::string Narrow(const std::wstring& w) {
    std::string s;
    for (wchar_t c : w) s.push_back(c < 0x20 || c == L'"' ? ' ' : (c < 128 ? static_cast<char>(c) : '?'));
    return s;
}

}  // namespace ui::mod_settings::calls
