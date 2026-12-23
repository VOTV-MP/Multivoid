// l10n/locale_choice.h -- which language the interface is in (private to src/l10n/).
//
// `ui.language=auto` follows the language the game runs in, which the caller reads from the engine and hands to Init
// (ue_wrap/engine/game_language): the engine has already read its own config, command line and Windows, in its own
// order. Here are the spelling of a tag and the catalogue a language asks for. MTA stores a `locale` setting its
// installer chose, default en_US (CLocalization.cpp); the mod has a game to follow instead.
#pragma once

#include <string>
#include <string_view>

namespace l10n::detail {

// A BCP-47 or gettext tag in gettext form: `zh-CN` and `zh_CN.UTF-8` are `zh_CN`; a script subtag with a
// region is dropped (`zh-Hans-CN` is `zh_CN`), one without picks its region for Chinese (`zh-Hans` is
// `zh_CN`, `zh-Hant` is `zh_TW`) and is dropped otherwise; "" when the text is not a language tag. It spells a file's
// name and a header's Language, so `zh` stays `zh`.
std::string NormaliseTag(std::string_view tag);

// NormaliseTag of a language being chosen, where a bare `zh` is `zh_CN`: the game's language menu offers the bare tag,
// and the Chinese pack is zh_CN.
std::string ChoiceTag(std::string_view tag);

}  // namespace l10n::detail
