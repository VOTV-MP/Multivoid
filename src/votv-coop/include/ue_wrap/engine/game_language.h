// ue_wrap/engine/game_language.h -- what language the engine runs the game in.
//
// UKismetInternationalizationLibrary, by reflection: the calls the game's own language menu is built on (ui_langs reads
// GetCurrentLanguage, uicomp_langSlot writes SetCurrentLanguageAndLocale). The engine's answer already holds what it took
// from its config, its command line and Windows, in its own order, so no file is read here.
//
// Each returns the tag as the engine spells it ("ru", "zh-Hans"), or "" when the library or the function did not resolve,
// the call failed or the answer is not ASCII. Game thread.
#pragma once

#include <string>

namespace ue_wrap::game_language {

std::string Current();   // GetCurrentLanguage: the language the game's texts are shown in
std::string Locale();    // GetCurrentLocale: the culture numbers and dates are formatted by
std::string Culture();   // GetCurrentCulture

}  // namespace ue_wrap::game_language
