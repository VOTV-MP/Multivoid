// ui/data_place_found.cpp -- see ui/data_place_found.h.

#include "ui/data_place_found.h"

#include "coop/mod_data/data_place.h"
#include "coop/mod_data/place_move.h"
#include "coop/moderation/ban_list.h"
#include "coop/player/player_profile_store.h"  // kPaidAwardsId, the save record's id
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/native_dialog.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <set>
#include <utility>
#include <vector>

namespace ui::data_place_found {
namespace {

namespace DP = coop::data_place;
namespace ND = ui::native_dialog;
namespace mv = coop::place_move;

// What a folder of the player's files holds, for one line of the dialog.
struct Held {
    bool               settings = false;
    unsigned long long bans = 0;
    unsigned long long guests = 0;
    FILETIME           newest{};
};

bool Ends(const std::wstring& text, const wchar_t* tail) {
    const size_t n = ::wcslen(tail);
    return text.size() >= n && ::_wcsicmp(text.c_str() + text.size() - n, tail) == 0;
}

// The stem of `coop_players\<slot>\<32 hex>.json`; "" for any other file. A backup, a set-aside copy or a version
// beside an inventory is not a guest of its own, and the save's record is nobody's.
std::wstring GuestOf(const std::wstring& rel) {
    if (rel.compare(0, 13, L"coop_players\\") != 0 || !Ends(rel, L".json") || rel.find(L".unread-") != std::wstring::npos ||
        rel.find(L".kept-") != std::wstring::npos)
        return {};
    const size_t sep = rel.find_last_of(L'\\');
    const std::wstring stem = rel.substr(sep + 1, rel.size() - sep - 1 - 5);
    if (stem.size() != 32 || stem.find_first_not_of(L"0123456789abcdefABCDEF") != std::wstring::npos) return {};
    return std::equal(stem.begin(), stem.end(), coop::player_profile_store::kPaidAwardsId) ? std::wstring() : stem;
}

unsigned long long BansIn(const std::wstring& file) {
    std::string text;
    unsigned long error = 0;
    if (!mv::ReadWhole(file, text, error)) return 0;
    std::vector<coop::ban_list::Entry> entries;
    std::vector<std::string> problems;
    int skipped = 0;
    return coop::ban_list::ParseBans(text, &entries, &problems, &skipped) ? entries.size() : 0;
}

Held Read(const std::wstring& folder) {
    Held held;
    std::set<std::wstring> guests;
    for (const mv::File& f : DP::FilesIn(folder).files) {
        const std::wstring full = mv::Join(folder, f.rel);
        WIN32_FILE_ATTRIBUTE_DATA data{};
        if (::GetFileAttributesExW(full.c_str(), GetFileExInfoStandard, &data) &&
            ::CompareFileTime(&data.ftLastWriteTime, &held.newest) > 0)
            held.newest = data.ftLastWriteTime;
        if (::_wcsicmp(f.rel.c_str(), L"multivoid.ini") == 0) held.settings = true;
        if (f.rel.compare(0, 18, L"multivoid_servers\\") == 0 && Ends(f.rel, L"\\bans.json")) held.bans += BansIn(full);
        if (const std::wstring guest = GuestOf(f.rel); !guest.empty()) guests.insert(guest);
    }
    held.guests = guests.size();
    return held;
}

// The day in Windows' short form, "" for no file.
std::string Day(const FILETIME& utc) {
    FILETIME local{};
    SYSTEMTIME at{};
    wchar_t day[64] = {};
    if ((utc.dwLowDateTime == 0 && utc.dwHighDateTime == 0) || !::FileTimeToLocalFileTime(&utc, &local) ||
        !::FileTimeToSystemTime(&local, &at) ||
        ::GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_SHORTDATE, &at, nullptr, day, 64, nullptr) == 0)
        return {};
    return coop::text::ToUtf8Exact(day);
}

void Count(std::vector<std::string>& parts, const char* format, unsigned long long n) {
    char part[96];
    if (n > 0 && l10n::Fmt(part, sizeof(part), format, n) >= 0) parts.push_back(part);
}

// "Changed <day>: player key, settings, 2 bans, 5 guests' inventories." -- only what is there.
std::string Holds(const Held& held, bool key) {
    std::vector<std::string> parts;
    if (key) parts.push_back(l10n::T("player key"));
    if (held.settings) parts.push_back(l10n::T("settings"));
    Count(parts, l10n::Tn("%llu ban", "%llu bans", held.bans), held.bans);
    Count(parts, l10n::Tn("%llu guest inventory", "%llu guest inventories", held.guests), held.guests);
    std::string list;
    for (const std::string& part : parts) {
        if (!list.empty()) list += l10n::Tc("list separator", ", ");
        list += part;
    }
    const std::string day = Day(held.newest);
    char line[512];
    const int n = list.empty() ? l10n::Fmt(line, sizeof(line), l10n::T("Last changed %s."), day.c_str())
                               : l10n::Fmt(line, sizeof(line), l10n::T("Last changed %1$s. It holds: %2$s."), day.c_str(), list.c_str());
    return n >= 0 ? line : std::string();
}

std::string Question(bool presentStays) {
    return presentStays ? l10n::With(l10n::T("Use them? Your present files are not deleted: they stay in %s, in a folder named moved- and the date."),
                                     coop::text::ToUtf8Exact(DP::PersonalDir()))
                        : std::string(l10n::T("Use them?"));
}

}  // namespace

void Open(const std::wstring& folder, bool presentStays, std::function<void()> take, std::function<void()> leave) {
    const coop::place_move::Look look = DP::LookAt(folder);
    ND::Spec spec;
    spec.tag = kTag;
    spec.title = l10n::T("This folder already has Multivoid files");
    spec.enterAnswers = false;
    spec.body.push_back({coop::text::ToUtf8Exact(folder), ND::Tone::Body});
    spec.body.push_back({Holds(Read(folder), look.key), ND::Tone::Body});
    spec.body.push_back({Question(presentStays), ND::Tone::Detail});
    if (!look.key)
        spec.body.push_back({l10n::T("There is no player key here: hosts will see you as a new player."), ND::Tone::Warning});
    ND::Button cancel;
    cancel.label = l10n::Tc("button", "Cancel");
    cancel.role = ND::Role::Back;
    cancel.onClick = std::move(leave);
    ND::Button use;
    use.label = l10n::T("Use these");
    use.role = ND::Role::Confirm;
    use.onClick = std::move(take);
    spec.buttons.push_back(std::move(cancel));
    spec.buttons.push_back(std::move(use));
    ND::Open(std::move(spec));
}

}  // namespace ui::data_place_found
