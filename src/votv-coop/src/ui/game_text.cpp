// ui/game_text.cpp -- see ui/game_text.h.

#include "ui/game_text.h"

#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"

namespace ui::game_text {
namespace {

// The names this catalogue knows, marked where the template extractor reads them; the lookups below are by the
// text the game gave us, so nothing else reads this array.
constexpr const char* const kMarked[] = {
#include "game_text_msgids.inc"
};

std::wstring Lookup(const char* ctx, const std::string& english) {
    return coop::text::FromUtf8Lossy(l10n::Tc(ctx, english.c_str()));
}

}  // namespace

std::wstring Rule(const std::string& english)  { return Lookup("game rule", english); }
std::wstring Group(const std::string& english) { return Lookup("game rule group", english); }
std::wstring Value(const std::string& english) { return Lookup("game rule value", english); }

std::wstring Mode(const std::wstring& english) {
    std::string narrow;
    narrow.reserve(english.size());
    for (const wchar_t c : english) {
        if (c >= 0x80) return english;   // not one of the game's English names
        narrow.push_back(static_cast<char>(c));
    }
    return Lookup("game mode", narrow);
}

}  // namespace ui::game_text
