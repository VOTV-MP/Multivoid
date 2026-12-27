// ui/mod_settings/mod_settings_rows.cpp -- the table of the mod's settings rows (mod_settings_rows.inc) turned into entries: for each
// row, its reader and writers, and the choices of its combo. See mod_settings_detail.h.

#include "mod_settings_chat.h"
#include "mod_settings_content.h"
#include "mod_settings_help.h"
#include "mod_settings_place.h"
#include "mod_settings_mic_level.h"
#include "mod_settings_host_rows.h"
#include "mod_settings_profile.h"

#include "coop/config/config.h"
#include "coop/net/protocol.h"   // kDefaultPort, the port row's hint
#include "coop/player/plate_right.h"
#include "coop/session/session_manager.h"
#include "coop/text/utf8_codec.h"
#include "coop/voice/voice_capture.h"
#include "coop/voice/voice_playback.h"
#include "l10n/l10n.h"
#include "ui/mod_settings/mod_settings.h"

#include <algorithm>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

namespace ui::mod_settings::detail {
namespace {

namespace CR = coop::config_registry;
namespace CF = coop::config;
namespace sm = coop::session_manager;

std::wstring Wide(const char* utf8) { return coop::text::FromUtf8Lossy(utf8); }

// What a row's value is read as, written as and reset as. Each row's own handle is a template argument: the config calls are typed.
// A reset sets nothing when the row already reads its default (a set notifies every subscriber, changed or not), and says whether it
// did.
template <const CR::FlagRow& R>
struct FlagAccess {
    static std::string Read() { return CF::ResolveFlag(R) ? "1" : "0"; }
    static CF::SetResult Write(const std::string& t) { return CF::SetValue(R, t.c_str()); }
    static bool Reset() {
        if (Read() == (R.row->defB ? "1" : "0")) return false;
        CF::ResetValue(R);
        return true;
    }
};

template <const CR::FloatRow& R, int Decimals>
struct FloatAccess {
    static std::string Show(double v) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%.*f", Decimals, v);
        return buf;
    }
    static std::string Read() { return Show(static_cast<double>(CF::ResolveFloat(R))); }
    static CF::SetResult Write(const std::string& t) { return CF::SetValue(R, t.c_str()); }
    static bool Reset() {
        if (Read() == Show(static_cast<double>(R.row->defF))) return false;
        CF::ResetValue(R);
        return true;
    }
};

template <const CR::EnumRow& R>
struct EnumAccess {
    static std::string Read() { return CF::ResolveEnum(R); }
    static CF::SetResult Write(const std::string& t) { return CF::SetValue(R, t.c_str()); }
    static bool Reset() {
        if (Read() == (R.row->defS ? R.row->defS : "")) return false;
        CF::ResetValue(R);
        return true;
    }
};

// A fail-closed row whose saved value cannot be read shows no choice: its token is empty, which is not its default, so it resets.
template <const CR::FailClosedEnumRow& R>
struct FailClosedAccess {
    static std::string Read() {
        std::string token;
        return CF::ResolveFailClosed(R, token) == CF::FailClosedRead::Value ? token : std::string();
    }
    static CF::SetResult Write(const std::string& t) { return CF::SetValue(R, t.c_str()); }
    static bool Reset() {
        if (Read() == (R.row->defS ? R.row->defS : "")) return false;
        CF::ResetValue(R);
        return true;
    }
};

template <const CR::StringRow& R>
struct StringAccess {
    static std::string Read() { return CF::ResolveString(R); }
    static CF::SetResult Write(const std::string& t) { return CF::SetValue(R, t.c_str()); }
    static bool Reset() {
        if (Read() == (R.row->defS ? R.row->defS : "")) return false;
        CF::ResetValue(R);
        return true;
    }
};

// The name is kept by the session manager too (it trims and refuses an empty one), and the browser's name field sets the two in
// this order.
struct NickAccess {
    static std::string Read() { return CF::ResolveString(CR::rows::net_nick); }
    static CF::SetResult Write(const std::string& t) {
        if (!sm::SetNickname(t)) return CF::SetResult::Refused;
        return CF::SetValue(CR::rows::net_nick, sm::Nickname().c_str());
    }
};

// The choices of the combos.
void OptionsContent(std::vector<Option>& out) {
    out.push_back({"ask", Wide(l10n::T("Ask me when I join a server"))});
    out.push_back({"all", Wide(l10n::T("Download and show"))});
    out.push_back({"cached", Wide(l10n::T("Show only what I already have"))});
    out.push_back({"off", Wide(l10n::T("Don't show custom content"))});
}

// The kept files' bound: the tokens are megabytes, the row's own.
void OptionsContentKeep(std::vector<Option>& out) {
    out.push_back({"off", Wide(l10n::T("Nothing"))});
    out.push_back({"256", Wide(l10n::T("Up to 256 MB"))});
    out.push_back({"1024", Wide(l10n::T("Up to 1 GB"))});
    out.push_back({"4096", Wide(l10n::T("Up to 4 GB"))});
    out.push_back({"16384", Wide(l10n::T("Up to 16 GB"))});
}

void OptionsRoute(std::vector<Option>& out) {
    out.push_back({"all", Wide(l10n::T("Direct first"))});
    out.push_back({"relay", Wide(l10n::T("Relay only (hides your IP)"))});
}

void OptionsHosting(std::vector<Option>& out) {
    out.push_back({"auto", Wide(l10n::T("NAT traversal / relay"))});
    out.push_back({"direct", Wide(l10n::T("Port forwarding (UDP)"))});
}

// Where a kind of message goes; the answers offer no way to hide them (coop/notice/hint_feed).
void OptionsMessage(std::vector<Option>& out) {
    out.push_back({"popup", Wide(l10n::T("Popup"))});
    out.push_back({"chat", Wide(l10n::T("Chat"))});
    out.push_back({"off", Wide(l10n::T("Don't show"))});
}

void OptionsAnswer(std::vector<Option>& out) {
    out.push_back({"popup", Wide(l10n::T("Popup"))});
    out.push_back({"chat", Wide(l10n::T("Chat"))});
}

void OptionsTalkMode(std::vector<Option>& out) {
    out.push_back({"ptt", Wide(l10n::T("Push to talk"))});
    out.push_back({"activation", Wide(l10n::T("Open mic"))});
}

// "auto", English (the source language: "en" names no catalogue, so the interface stays in English), then every catalogue the
// mod can read -- the packs it ships and the files of the player's own override folder -- each by its language's own name. The
// test pseudo-locale is embedded in every build but is no language: it makes every text read [[...]], and a developer sets it by
// its key.
void OptionsLanguage(std::vector<Option>& out) {
    constexpr const char* kPseudoLocale = "en_XA";
    out.push_back({"auto", Wide(l10n::T("Automatic"))});
    std::vector<std::string> tags{"en"};
    for (std::string& tag : l10n::AvailableLocales())
        if (tag != "en" && tag != kPseudoLocale) tags.push_back(std::move(tag));
    for (const std::string& tag : tags) {
        const wchar_t* name = l10n::LanguageName(tag.c_str());
        out.push_back({tag, name ? std::wstring(name) : Wide(tag.c_str())});
    }
}

// A device row's choices: the system's own first (the empty value), then the names its enumeration gave.
void OptionsDevices(std::vector<Option>& out, const std::vector<std::string>& names) {
    out.push_back({std::string(), Wide(l10n::T("System default"))});
    for (const std::string& n : names) out.push_back({n, Wide(n.c_str())});
}
void OptionsMicrophones(std::vector<Option>& out) { OptionsDevices(out, coop::voice::Capture::EnumerateDevices()); }
void OptionsSpeakers(std::vector<Option>& out) { OptionsDevices(out, coop::voice::Playback::EnumerateDevices()); }

// The nameplate style's choices: the tokens are the rows' own (coop/player/plate_style).
void OptionsPlatePreset(std::vector<Option>& out) {
    out.push_back({"off", Wide(l10n::T("Off"))});
    out.push_back({"minimal", Wide(l10n::T("Minimal"))});
    out.push_back({"hud", Wide(l10n::T("HUD stats"))});
    out.push_back({"terminal", Wide(l10n::T("Terminal"))});
    out.push_back({"classic", Wide(l10n::T("Classic bar"))});
    out.push_back({"custom", Wide(l10n::T("Custom"))});
}

void OptionsPlateNameFont(std::vector<Option>& out) {
    out.push_back({"ui", Wide(l10n::T("Menu"))});
    out.push_back({"terminal", Wide(l10n::T("Terminal"))});
}

void OptionsPlateNameColour(std::vector<Option>& out) {
    out.push_back({"own", Wide(l10n::T("Own colour"))});
    out.push_back({"white", Wide(l10n::T("White"))});
}

void OptionsPlateHealth(std::vector<Option>& out) {
    out.push_back({"off", Wide(l10n::T("Hidden"))});
    out.push_back({"number", Wide(l10n::T("Number"))});
    out.push_back({"hurt", Wide(l10n::T("When hurt"))});
    out.push_back({"sticks", Wide(l10n::T("Sticks"))});
    out.push_back({"bar", Wide(l10n::T("Bar"))});
}

void OptionsPlateHealthPlace(std::vector<Option>& out) {
    out.push_back({"above", Wide(l10n::T("Above name"))});
    out.push_back({"below", Wide(l10n::T("Below name"))});
    out.push_back({"under_stats", Wide(l10n::T("Below stats"))});
    out.push_back({"stats", Wide(l10n::T("With stats"))});
}

void OptionsPlateHealthColours(std::vector<Option>& out) {
    out.push_back({"ramp", Wide(l10n::T("White-red"))});
    out.push_back({"red", Wide(l10n::T("Red"))});
    out.push_back({"greenred", Wide(l10n::T("Green-red"))});
}

void OptionsPlateBackdrop(std::vector<Option>& out) {
    out.push_back({"off", Wide(l10n::T("None"))});
    out.push_back({"box", Wide(l10n::T("Dark box"))});
}

// Profile's head line, where the row for the player's own plate stands: the msgid saying the server does not let this player
// hide their nameplate, else null. It asks nothing of the side.
HeadText NameplatesHead(coop::config::SessionSide /*side*/, bool /*rowStands*/) {
    return {coop::plate_right::DeniedHere() ? coop::plate_right::DeniedLine() : nullptr, {}};
}

// An entry of a text row with its box's hint: the table's text macros take the hint as an argument of their own.
Entry Hinted(Entry e, const char* hint) {
    e.hint = hint;
    return e;
}

// The port row's hint: the port a host listens on unless told otherwise.
const char* PortHint() {
    static const std::string port = std::to_string(coop::net::kDefaultPort);
    return port.c_str();
}

}  // namespace

const SectionInfo* Sections(size_t& count) {
    static SectionInfo kSections[] = {
#define MS_SECTION(id, header) {header, nullptr},
#define MS_CHECK(...)
#define MS_FLOAT(...)
#define MS_ENUM(...)
#define MS_FAILCLOSED(...)
#define MS_FAILCLOSED_KEPT(...)
#define MS_CHECK_KEPT(...)
#define MS_PICK(...)
#define MS_TEXT(...)
#define MS_NICK(...)
#define MS_SKIN(...)
#define MS_COLOUR(...)
#define MS_COLOUR_TEXT(...)
#define MS_ACTION(...)
#define MS_INFO(...)
#define MS_METER(...)
#define MS_PLACE(...)
#define MS_SERVER_CHECK(...)
#define MS_SERVER_ENUM(...)
#define MS_SERVER_METRES(...)
#define MS_SERVER_PICK(...)
#define MS_SERVER_TEXT(...)
#define MS_SERVER_NUMBER(...)
#define MS_SERVER_OWNED(...)
#define MS_SERVER_ACTION(...)
#include "ui/mod_settings/mod_settings_rows.inc"
#undef MS_SECTION
#undef MS_CHECK
#undef MS_FLOAT
#undef MS_ENUM
#undef MS_FAILCLOSED
#undef MS_FAILCLOSED_KEPT
#undef MS_CHECK_KEPT
#undef MS_PICK
#undef MS_TEXT
#undef MS_NICK
#undef MS_SKIN
#undef MS_COLOUR
#undef MS_COLOUR_TEXT
#undef MS_ACTION
#undef MS_INFO
#undef MS_METER
#undef MS_PLACE
#undef MS_SERVER_CHECK
#undef MS_SERVER_ENUM
#undef MS_SERVER_METRES
#undef MS_SERVER_PICK
#undef MS_SERVER_TEXT
#undef MS_SERVER_NUMBER
#undef MS_SERVER_OWNED
#undef MS_SERVER_ACTION
    };
    // The sections that open with a line of words (a head), once.
    static const bool headed = [] {
        kSections[kHosting].head = &host_rows::HostingHead;
        kSections[kCoopRules].head = &host_rows::CoopRulesHead;
        kSections[kProfile].head = &NameplatesHead;
        return true;
    }();
    (void)headed;
    count = sizeof(kSections) / sizeof(kSections[0]);
    return kSections;
}

// A function-local table: the handles of the config registry are another file's objects, read here only after boot.
const Entry* Entries(size_t& count) {
#define MS_ENTRY(kind, sec, id, label, desc, lo, hi, dec, opts, ...)                                       \
    {kind, sec, CR::rows::id.row, label, desc, lo, hi, dec, opts, &__VA_ARGS__::Read, &__VA_ARGS__::Write, &__VA_ARGS__::Reset, \
     Link::None},
// A text row has no reset: the game's Reset keeps what the player typed (a name, an address), as it has no confirmation to ask.
#define MS_ENTRY_KEPT(sec, id, label, desc, hint, ...)                                                                   \
    Hinted({Kind::Text, sec, CR::rows::id.row, label, desc, 0, 0, 0, nullptr, &__VA_ARGS__::Read, &__VA_ARGS__::Write, \
            nullptr, Link::None}, hint),
// The Profile rows have no reset either: the skin is the player's identity like the name, and the colour is what they chose.
#define MS_SKIN(id, sec, label, desc, read, write, list) \
    {Kind::Picture, sec, CR::rows::id.row, label, desc, 0, 0, 0, &list, &read, &write, nullptr, Link::None},
#define MS_COLOUR(id, sec, label, desc)                                                                               \
    {Kind::Combo, sec, CR::rows::id.row, label, desc, 0, 0, 0, &profile::OptionsColour, &profile::ColourPresetRead, \
     &profile::ColourPresetWrite, nullptr, Link::ColourPreset},
#define MS_COLOUR_TEXT(id, sec, label, desc, hint)                                                                    \
    Hinted({Kind::Text, sec, CR::rows::id.row, label, desc, 0, 0, 0, nullptr, &profile::ColourTextRead,               \
            &profile::ColourTextWrite, nullptr, Link::ColourText}, hint),
#define MS_SECTION(id, header)
#define MS_CHECK(id, sec, label, desc) \
    MS_ENTRY(Kind::Check, sec, id, label, desc, 0, 0, 0, nullptr, FlagAccess<CR::rows::id>)
#define MS_FLOAT(id, sec, label, desc, lo, hi, dec) \
    MS_ENTRY(Kind::FloatSlider, sec, id, label, desc, lo, hi, dec, nullptr, FloatAccess<CR::rows::id, dec>)
#define MS_ENUM(id, sec, label, desc, opts) \
    MS_ENTRY(Kind::Combo, sec, id, label, desc, 0, 0, 0, &opts, EnumAccess<CR::rows::id>)
#define MS_FAILCLOSED(id, sec, label, desc, opts) \
    MS_ENTRY(Kind::Combo, sec, id, label, desc, 0, 0, 0, &opts, FailClosedAccess<CR::rows::id>)
// Rows the game's Reset keeps: it asks nothing, so what reaches others or was built by hand stays (the table's head names them).
// A Reset back to less kept on this PC would delete the oldest kept files with no question.
#define MS_CHECK_KEPT(id, sec, label, desc) \
    {Kind::Check, sec, CR::rows::id.row, label, desc, 0, 0, 0, nullptr, &FlagAccess<CR::rows::id>::Read, \
     &FlagAccess<CR::rows::id>::Write, nullptr, Link::None},
#define MS_FAILCLOSED_KEPT(id, sec, label, desc, opts) \
    {Kind::Combo, sec, CR::rows::id.row, label, desc, 0, 0, 0, &opts, &FailClosedAccess<CR::rows::id>::Read, \
     &FailClosedAccess<CR::rows::id>::Write, nullptr, Link::None},
#define MS_PICK(id, sec, label, desc, opts) \
    MS_ENTRY(Kind::Combo, sec, id, label, desc, 0, 0, 0, &opts, StringAccess<CR::rows::id>)
#define MS_TEXT(id, sec, label, desc, hint) MS_ENTRY_KEPT(sec, id, label, desc, hint, StringAccess<CR::rows::id>)
#define MS_NICK(id, sec, label, desc, hint) MS_ENTRY_KEPT(sec, id, label, desc, hint, NickAccess)
// An act, a fact and a meter have no config row: the identifier is their name alone (a config row's name is refused by
// .github/ci/settings_rows_gate.py).
#define MS_ACTION(id, sec, label, desc, button, onPress)                                                          \
    {Kind::Action, sec, nullptr, label, desc, 0, 0, 0, nullptr, nullptr, nullptr, nullptr, Link::None, #id, button, \
     &onPress, nullptr},
#define MS_INFO(id, sec, label, desc, read)                                                                        \
    {Kind::Info, sec, nullptr, label, desc, 0, 0, 0, nullptr, nullptr, nullptr, nullptr, Link::None, #id, nullptr, \
     nullptr, &read},
// A place is an act with the folder it changes beside its button, so it takes a fact's reader too.
#define MS_PLACE(id, sec, label, desc, read, button, run)                                                         \
    {Kind::Place, sec, nullptr, label, desc, 0, 0, 0, nullptr, nullptr, nullptr, nullptr, Link::None, #id, button, \
     &run, &read},
#define MS_METER(id, sec, label, desc, lo, hi, read, shown)                                                       \
    {Kind::Meter, sec, nullptr, label, desc, lo, hi, 0, nullptr, nullptr, nullptr, nullptr, Link::None, #id, nullptr, \
     nullptr, nullptr, &read, &shown},
// A host's rows take the registry's own label and description, and have no reset: the game's Reset leaves them to the host.
#define MS_SERVER_ROW(kind, sec, id, opts, ...)                                                             \
    {kind, sec, CR::rows::id.row, CR::RowLabel(CR::rows::id.row), CR::rows::id.row->desc, 0, 0, 0, opts, \
     &__VA_ARGS__::Read, &__VA_ARGS__::Write, nullptr, Link::None}
#define MS_SERVER_ENTRY(kind, sec, id, opts, ...) MS_SERVER_ROW(kind, sec, id, opts, __VA_ARGS__),
#define MS_SERVER_CHECK(id, sec) MS_SERVER_ENTRY(Kind::Check, sec, id, nullptr, host_rows::Flag<CR::rows::id>)
#define MS_SERVER_ENUM(id, sec, opts) MS_SERVER_ENTRY(Kind::Combo, sec, id, &host_rows::opts, host_rows::Enum<CR::rows::id>)
#define MS_SERVER_METRES(id, sec, opts) MS_SERVER_ENTRY(Kind::Combo, sec, id, &host_rows::opts, host_rows::Metres<CR::rows::id>)
#define MS_SERVER_TEXT(id, sec, hint) \
    Hinted(MS_SERVER_ROW(Kind::Text, sec, id, nullptr, host_rows::Text<CR::rows::id>), hint),
#define MS_SERVER_NUMBER(id, sec, hint) \
    Hinted(MS_SERVER_ROW(Kind::Text, sec, id, nullptr, host_rows::Number<CR::rows::id>), hint),
#define MS_SERVER_PICK(id, sec, opts) MS_SERVER_ENTRY(Kind::Combo, sec, id, &host_rows::opts, host_rows::Pick<CR::rows::id>)
// A rule kept outside the config, and its act: no config row, the server's scope carried by the entry, no reset.
#define MS_SERVER_OWNED(id, sec, label, desc, opts, readFn, writeFn)                                                    \
    {Kind::Combo, sec, nullptr, label, desc, 0, 0, 0, &opts, &readFn, &writeFn, nullptr, Link::None, #id, nullptr,      \
     nullptr, nullptr, nullptr, nullptr, true, kOwnedRowCtx},
#define MS_SERVER_ACTION(id, sec, label, desc, button, onPress)                                                         \
    {Kind::Action, sec, nullptr, label, desc, 0, 0, 0, nullptr, nullptr, nullptr, nullptr, Link::None, #id, button,     \
     &onPress, nullptr, nullptr, nullptr, true},
    static const Entry kEntries[] = {
#include "ui/mod_settings/mod_settings_rows.inc"
    };
#undef MS_ENTRY
#undef MS_ENTRY_KEPT
#undef MS_SKIN
#undef MS_COLOUR
#undef MS_COLOUR_TEXT
#undef MS_SECTION
#undef MS_CHECK
#undef MS_FLOAT
#undef MS_ENUM
#undef MS_FAILCLOSED
#undef MS_FAILCLOSED_KEPT
#undef MS_CHECK_KEPT
#undef MS_PICK
#undef MS_TEXT
#undef MS_NICK
#undef MS_ACTION
#undef MS_INFO
#undef MS_METER
#undef MS_PLACE
#undef MS_SERVER_ENTRY
#undef MS_SERVER_ROW
#undef MS_SERVER_CHECK
#undef MS_SERVER_ENUM
#undef MS_SERVER_METRES
#undef MS_SERVER_PICK
#undef MS_SERVER_TEXT
#undef MS_SERVER_NUMBER
#undef MS_SERVER_OWNED
#undef MS_SERVER_ACTION
    static_assert(sizeof(kEntries) / sizeof(kEntries[0]) == kEntryCount, "the table and its count read the same .inc");
    count = kEntryCount;
    return kEntries;
}

}  // namespace ui::mod_settings::detail

namespace ui::mod_settings {

std::vector<const coop::config_registry::Row*> ReplicatedRows() {
    size_t count = 0;
    const detail::Entry* const entries = detail::Entries(count);
    std::vector<const coop::config_registry::Row*> out;
    for (size_t i = 0; i < count; ++i) {
        if (!entries[i].row || !coop::config_registry::IsReplicated(entries[i].row)) continue;
        if (std::find(out.begin(), out.end(), entries[i].row) == out.end()) out.push_back(entries[i].row);
    }
    return out;
}

std::vector<const coop::config_registry::Row*> CoopRuleRows() {
    size_t count = 0;
    const detail::Entry* const entries = detail::Entries(count);
    std::vector<const coop::config_registry::Row*> out;
    for (size_t i = 0; i < count; ++i) {
        if (!entries[i].row || entries[i].section != detail::kCoopRules) continue;
        if (std::find(out.begin(), out.end(), entries[i].row) == out.end()) out.push_back(entries[i].row);
    }
    return out;
}

}  // namespace ui::mod_settings
