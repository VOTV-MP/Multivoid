// ue_wrap/engine/game_language.cpp -- see ue_wrap/engine/game_language.h.

#include "ue_wrap/engine/game_language.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"

namespace ue_wrap::game_language {
namespace {

namespace OI = ue_wrap::object_index;
namespace R  = ue_wrap::reflection;

// The library is a native class, so its default object is found once, through the object index, and kept.
void* Library() {
    static void* s_lib = nullptr;
    if (!s_lib) {
        void* const cls = OI::ClassByName(L"KismetInternationalizationLibrary");
        s_lib = cls ? OI::DefaultObjectOf(cls) : nullptr;
    }
    return s_lib;
}

// One of the library's string getters.
std::string Read(const wchar_t* function) {
    UE_ASSERT_GAME_THREAD("game_language::Read");
    void* const lib = Library();
    void* const fn = lib ? R::FindFunction(R::ClassOf(lib), function) : nullptr;
    if (!fn) return {};
    ue_wrap::ParamFrame f(fn);
    R::FString s{};
    if (!ue_wrap::Call(lib, f) || !f.GetRaw(L"ReturnValue", &s, sizeof(s)) || !s.Data) return {};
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

bool SetLocale(const std::string& tag) {
    UE_ASSERT_GAME_THREAD("game_language::SetLocale");
    void* const lib = Library();
    void* const fn = lib ? R::FindFunction(R::ClassOf(lib), L"SetCurrentLocale") : nullptr;
    if (!fn) return false;
    std::wstring wide(tag.begin(), tag.end());   // a culture tag is ASCII
    const int32_t num = static_cast<int32_t>(wide.size() + 1);
    const R::FString s{wide.data(), num, num};
    ue_wrap::ParamFrame f(fn);
    f.SetRaw(L"Culture", &s, sizeof(s));
    f.Set<bool>(L"SaveToConfig", false);
    return ue_wrap::Call(lib, f);
}

}  // namespace ue_wrap::game_language
