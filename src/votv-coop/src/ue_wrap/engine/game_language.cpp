// ue_wrap/engine/game_language.cpp -- see ue_wrap/engine/game_language.h.

#include "ue_wrap/engine/game_language.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/reflection.h"

namespace ue_wrap::game_language {
namespace {

namespace R = ue_wrap::reflection;

// One of the library's string getters. The library is a native class, so its default object is found once and kept.
std::string Read(const wchar_t* function) {
    UE_ASSERT_GAME_THREAD("game_language::Read");
    static void* s_lib = nullptr;
    if (!s_lib) s_lib = R::FindClassDefaultObject(L"KismetInternationalizationLibrary");
    void* const fn = s_lib ? R::FindFunction(R::ClassOf(s_lib), function) : nullptr;
    if (!fn) return {};
    ue_wrap::ParamFrame f(fn);
    R::FString s{};
    if (!ue_wrap::Call(s_lib, f) || !f.GetRaw(L"ReturnValue", &s, sizeof(s)) || !s.Data) return {};
    std::string tag;
    bool ascii = true;
    for (int32_t i = 0; i + 1 < s.Num; ++i) {
        ascii = ascii && s.Data[i] <= 0x7F;
        tag.push_back(static_cast<char>(s.Data[i]));
    }
    R::EngineFree(s.Data);   // the engine allocated the returned string into our frame
    return ascii ? tag : std::string();
}

}  // namespace

std::string Current() { return Read(L"GetCurrentLanguage"); }
std::string Locale() { return Read(L"GetCurrentLocale"); }
std::string Culture() { return Read(L"GetCurrentCulture"); }

}  // namespace ue_wrap::game_language
