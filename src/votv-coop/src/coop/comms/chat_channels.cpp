// coop/comms/chat_channels.cpp -- see coop/comms/chat_channels.h.

#include "coop/comms/chat_channels.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/player/nickname_arbiter.h"
#include "coop/text/name_filter.h"
#include "coop/text/utf8_codec.h"

namespace coop::chat_channels {
namespace {

constexpr std::string_view kNotInName = "[]<>:/";

// What a word reads in English: the text its row is compared by.
std::string_view EnglishOf(Word word) {
    switch (word) {
    case Word::Everyone:       return "Everyone";
    case Word::Nearby:         return "Nearby";
    case Word::OutOfCharacter: return "Out of character";
    case Word::None:           break;
    }
    return {};
}

// Two rows with one key are alike: their names could be taken for one another.
std::wstring AlikeKey(const Channel& c) {
    const std::string_view shown = c.word != Word::None ? EnglishOf(c.word) : std::string_view(c.name);
    // Composed first: a letter typed with a loose accent and the same letter typed whole are one name.
    return coop::nickname_arbiter::FoldKey(
        coop::text::ComposeNfc(coop::text::FromUtf8Lossy(shown.data(), shown.size())));
}

// What is wrong with a name the host typed, by itself. It is refused, never repaired: the editor cleans before it asks.
Why NameFault(const std::string& name) {
    if (name.size() > kMaxNameBytes) return Why::NameTooLong;
    std::wstring wide;
    if (!coop::text::FromUtf8Strict(name.data(), name.size(), &wide)) return Why::NameUnclean;
    // The filter knows one space, U+0020; no name may begin or end with a space of any kind, so none is only spaces.
    // Every space is one UTF-16 unit.
    if (coop::text::FilterNameChars(wide) != wide || coop::text::IsSpaceSeparator(wide.front()) ||
        coop::text::IsSpaceSeparator(wide.back()))
        return Why::NameUnclean;
    if (name.find_first_of(kNotInName) != std::string::npos) return Why::NameBadChar;
    return Why::None;
}

// The fault of row `i`, judged against the rows above it.
Why RowFault(const std::vector<Channel>& rows, size_t i) {
    const Channel& c = rows[i];
    // A word the mod does not have is no name.
    const bool hasWord = c.word != Word::None;
    if (hasWord && !c.name.empty()) return Why::WordAndName;
    if (hasWord ? EnglishOf(c.word).empty() : c.name.empty()) return Why::NoName;
    if (!hasWord) {
        const Why fault = NameFault(c.name);
        if (fault != Why::None) return fault;
    }
    if (c.metres > kMaxMetres) return Why::MetresTooFar;
    if (i == 0) {
        if (c.sign != 0) return Why::MainSign;
        if (c.tab) return Why::MainTab;
    } else {
        if (c.sign != 0 && kSigns.find(c.sign) == std::string_view::npos) return Why::BadSign;
        if (c.sign == 0 && !c.tab) return Why::Unwritable;
    }
    const std::wstring key = AlikeKey(c);
    for (size_t j = 0; j < i; ++j) {
        if (AlikeKey(rows[j]) == key) return Why::NameTwice;
        if (c.sign != 0 && rows[j].sign == c.sign) return Why::SignTwice;
    }
    return Why::None;
}

// The dev injection, the must-fail control of the selftests: set, every table passes.
bool CheckBroken() {
    static const bool v =
        coop::config::ResolveFlag(::coop::config_registry::rows::selftest_break_chat_channels);
    return v;
}

}  // namespace

Refusal Check(const Table& table) {
    if (CheckBroken()) return {};
    if (table.rows.empty()) return {0, Why::NoRows};
    if (table.rows.size() > static_cast<size_t>(kMaxRows)) return {kMaxRows + 1, Why::TooManyRows};
    for (size_t i = 0; i < table.rows.size(); ++i) {
        const Why why = RowFault(table.rows, i);
        if (why != Why::None) return {static_cast<int>(i) + 1, why};
    }
    return {};
}

bool Alike(const Channel& a, const Channel& b) { return AlikeKey(a) == AlikeKey(b); }

const char* Describe(Why why) {
    switch (why) {
    case Why::None:         return "nothing is wrong";
    case Why::NoRows:       return "there is no channel";
    case Why::TooManyRows:  return "there are more than six channels";
    case Why::NoName:       return "the channel has no name";
    case Why::WordAndName:  return "the channel has a word and a name";
    case Why::NameTooLong:  return "the name is over 30 bytes";
    case Why::NameUnclean:  return "the name holds characters or spaces a name may not";
    case Why::NameBadChar:  return "the name holds one of [ ] < > : /";
    case Why::NameTwice:    return "the name is alike with a channel above";
    case Why::MetresTooFar: return "the distance is over 1000 metres";
    case Why::BadSign:      return "the sign is none of ! # $ % & * + = ~";
    case Why::SignTwice:    return "a channel above has the same sign";
    case Why::MainSign:     return "the main channel has a sign";
    case Why::MainTab:      return "the main channel asks for a tab of its own";
    case Why::Unwritable:   return "the channel has neither a sign nor a tab";
    }
    return "?";
}

Table RowsOf(Preset preset) {
    // id, word, name, metres, sign, tab, overhead
    const Channel everyone{0, Word::Everyone, {}, 0, 0, false, true};
    const Channel nearby{0, Word::Nearby, {}, kNearbyMetres, 0, false, true};
    const Channel everyoneBySign{0, Word::Everyone, {}, 0, '!', false, true};
    const Channel outOfCharacter{0, Word::OutOfCharacter, {}, 0, 0, true, false};
    // A language's own name is the same in every language, so it is a name and not a word.
    const Channel russian{0, Word::None, "\u0420\u0443\u0441\u0441\u043A\u0438\u0439", 0, 0, true, true};
    const Channel english{0, Word::None, "English", 0, 0, true, true};
    switch (preset) {
    case Preset::OneForEveryone:    return {{everyone}};
    case Preset::NearbyAndEveryone: return {{nearby, everyoneBySign}};
    case Preset::RolePlay:          return {{nearby, everyoneBySign, outOfCharacter}};
    case Preset::RussianAndEnglish: return {{everyone, russian, english}};
    case Preset::Own:               break;
    }
    return {};
}

bool SameRows(const Table& a, const Table& b) {
    if (a.rows.size() != b.rows.size()) return false;
    for (size_t i = 0; i < a.rows.size(); ++i) {
        const Channel& x = a.rows[i];
        const Channel& y = b.rows[i];
        if (x.word != y.word || x.name != y.name || x.metres != y.metres || x.sign != y.sign || x.tab != y.tab ||
            x.overhead != y.overhead)
            return false;
    }
    return true;
}

Preset PresetOf(const Table& table) {
    for (const Preset p : {Preset::OneForEveryone, Preset::NearbyAndEveryone, Preset::RolePlay,
                           Preset::RussianAndEnglish})
        if (SameRows(table, RowsOf(p))) return p;
    return Preset::Own;
}

bool Renumber(const Table& before, Table& after, uint16_t& next) {
    std::vector<bool> claimed(before.rows.size(), false);
    std::vector<uint16_t> ids(after.rows.size(), 0);
    // The rows that carry an id claim first, so a row without one cannot take it from them.
    for (size_t i = 0; i < after.rows.size(); ++i) {
        const Channel& row = after.rows[i];
        if (row.id == 0) continue;
        for (size_t j = 0; j < before.rows.size(); ++j) {
            const Channel& old = before.rows[j];
            if (claimed[j] || old.id != row.id || old.metres != row.metres) continue;
            claimed[j] = true;
            ids[i] = row.id;
            break;
        }
    }
    for (size_t i = 0; i < after.rows.size(); ++i) {
        const Channel& row = after.rows[i];
        if (row.id != 0) continue;
        const std::wstring key = AlikeKey(row);
        for (size_t j = 0; j < before.rows.size(); ++j) {
            const Channel& old = before.rows[j];
            if (claimed[j] || old.id == 0 || old.metres != row.metres || AlikeKey(old) != key) continue;
            claimed[j] = true;
            ids[i] = old.id;
            break;
        }
    }
    uint16_t give = next;
    for (uint16_t& id : ids) {
        if (id != 0) continue;
        if (give == 0) return false;
        id = give++;  // wraps to 0 past the last id
    }
    for (size_t i = 0; i < after.rows.size(); ++i) after.rows[i].id = ids[i];
    next = give;
    return true;
}

}  // namespace coop::chat_channels
