// ue_wrap/core/ftext_utils.cpp -- see header. Mirrors ue_wrap/core/fname_utils.cpp (same resolve +
// pin shape).

#include "ue_wrap/core/ftext_utils.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"

#include <cstring>

namespace ue_wrap::ftext_utils {

namespace R = ue_wrap::reflection;
namespace P = ue_wrap::profile;

namespace {

void* g_ktlCdo = nullptr;          // KismetTextLibrary CDO
void* g_convStrToTextFn = nullptr; // Conv_StringToText(FString) -> FText
// Param-name drift: stock UE4 uses `InString` but some VOTV cooks emit lowercase `inString`
// (the same drift fname_utils handles for Conv_StringToName). Probe both via FindParamOffset.
const wchar_t* g_inputParam = nullptr;

bool g_cached = false;
uint8_t g_emptyBytes[kFTextSize] = {0};

// The missing-parameter warning is said once: every call retries the resolve, and a caller that asks
// each tick would otherwise say it each tick.
bool g_warnedParam = false;

bool Resolve() {
    if (g_ktlCdo && g_convStrToTextFn && g_inputParam) return true;
    if (!g_ktlCdo) g_ktlCdo = R::FindClassDefaultObject(P::name::KismetTextLibraryClass);
    if (g_ktlCdo && !g_convStrToTextFn) {
        if (void* kc = R::ClassOf(g_ktlCdo)) {
            g_convStrToTextFn = R::FindFunction(kc, P::name::ConvStringToTextFn);
        }
    }
    if (g_convStrToTextFn && !g_inputParam) {
        // Insensitive lookup: the test is existence, not spelling.
        if (R::FindParamOffset(g_convStrToTextFn, L"InString") >= 0) {
            g_inputParam = L"InString";
        } else if (!g_warnedParam) {
            g_warnedParam = true;
            UE_LOGW("ftext_utils: Conv_StringToText has no 'InString' parameter -- EmptyFText "
                    "will fail every call");
        }
    }
    return g_ktlCdo && g_convStrToTextFn && g_inputParam;
}

// Mint + pin one valid empty FText, caching its bytes. Returns false if unresolvable.
bool MintEmpty() {
    if (g_cached) return true;
    if (!Resolve()) return false;
    // A valid empty FString param (Num counts the null terminator). Conv_StringToText("")
    // returns the empty FText (FText::GetEmpty() / an empty FTextData) -- always valid.
    static wchar_t s_empty[1] = {0};
    R::FString fs{};
    fs.Data = s_empty;
    fs.Num  = 1;
    fs.Max  = 1;
    ue_wrap::ParamFrame f(g_convStrToTextFn);
    if (!f.valid() || !f.SetRaw(g_inputParam, &fs, sizeof(fs))) {
        UE_LOGW("ftext_utils::MintEmpty: SetRaw('%ls') failed", g_inputParam ? g_inputParam : L"?");
        return false;
    }
    if (!ue_wrap::Call(g_ktlCdo, f)) {
        UE_LOGW("ftext_utils::MintEmpty: ProcessEvent call failed");
        return false;
    }
    // GetRaw bounds-checks against the frame size; the FText is the ReturnValue OUT param.
    // The frame is NOT UE-destructed on ~ParamFrame, so the returned FText's ref is pinned ->
    // these bytes stay valid for the whole process.
    if (!f.GetRaw(L"ReturnValue", g_emptyBytes, kFTextSize)) {
        UE_LOGW("ftext_utils::MintEmpty: GetRaw(ReturnValue) failed");
        return false;
    }
    g_cached = true;
    UE_LOGI("ftext_utils: pinned one empty FText (subcategory filler)");
    return true;
}

}  // namespace

bool EmptyFText(void* out) {
    if (!out) return false;
    if (!MintEmpty()) return false;
    std::memcpy(out, g_emptyBytes, kFTextSize);
    return true;
}

bool MintFText(const wchar_t* s, void* out) {
    if (!s || !out) return false;
    if (!Resolve()) return false;
    const size_t len = wcslen(s);
    R::FString fs{};
    fs.Data = const_cast<wchar_t*>(s);
    fs.Num  = static_cast<int32_t>(len + 1);
    fs.Max  = fs.Num;
    ue_wrap::ParamFrame f(g_convStrToTextFn);
    if (!f.valid() || !f.SetRaw(g_inputParam, &fs, sizeof(fs))) return false;
    if (!ue_wrap::Call(g_ktlCdo, f)) return false;
    // Same pin mechanism as MintEmpty: ~ParamFrame raw-frees without UE-destructing
    // the OUT FText, so its +1 ref (and these bytes' validity) deliberately leak --
    // the consumer's deep-copy (Array_Add in ui_laptop.addEmail) adds its own refs.
    return f.GetRaw(L"ReturnValue", out, kFTextSize);
}

bool Resolved() { return Resolve(); }

std::wstring FTextToString(const void* ftext) {
    if (!ftext || !Resolve()) return {};
    static void* sConvTextToStrFn = nullptr;
    static const wchar_t* sInParam = nullptr;
    if (!sConvTextToStrFn) {
        if (void* kc = R::ClassOf(g_ktlCdo))
            sConvTextToStrFn = R::FindFunction(kc, L"Conv_TextToString");
        if (sConvTextToStrFn && R::FindParamOffset(sConvTextToStrFn, L"InText") >= 0)
            sInParam = L"InText";
    }
    if (!sConvTextToStrFn || !sInParam) return {};
    ue_wrap::ParamFrame f(sConvTextToStrFn);
    if (!f.valid() || !f.SetRaw(sInParam, ftext, kFTextSize)) return {};
    if (!ue_wrap::Call(g_ktlCdo, f)) return {};
    // The ReturnValue FString is a copy the engine made for us: its heap buffer is ours to free, and ~ParamFrame raw-frees
    // the frame without destructing it. Copy the characters, then give the buffer back, whatever the length (a buffer
    // with Num <= 1 is still an allocation).
    R::FString ret{};
    if (!f.GetRaw(L"ReturnValue", &ret, sizeof(ret))) return {};
    std::wstring out;
    if (ret.Data && ret.Num > 1) out.assign(ret.Data, static_cast<size_t>(ret.Num - 1));
    if (ret.Data) R::EngineFree(ret.Data);
    return out;
}

}  // namespace ue_wrap::ftext_utils
