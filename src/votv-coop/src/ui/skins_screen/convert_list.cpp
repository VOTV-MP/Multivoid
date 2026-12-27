// ui/skins_screen/convert_list.cpp -- see ui/skins_screen/convert_list.h.

#include "ui/skins_screen/convert_list.h"

#include "coop/dev/skins_convert_red.h"
#include "coop/skin_convert/skin_convert.h"
#include "coop/skin_file/skin_library.h"
#include "coop/skin_file/skin_worker.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>  // GetDriveTypeW, CharUpperBuffW

#include <algorithm>
#include <mutex>
#include <system_error>
#include <unordered_set>
#include <utility>

namespace ui::convert_list {
namespace {

namespace fs = std::filesystem;
namespace CV = coop::skin_convert;
namespace SI = coop::skin_import;
namespace GT = ue_wrap::game_thread;
namespace LB = coop::skin_file::library;
namespace W  = coop::skin_file::worker;
namespace RedC = coop::dev::skins_convert_red;

std::vector<Row> g_rows;            // game thread, as is all below
Said g_said = Said::Nothing;
uint32_t g_lastId = 0;
std::vector<ListenFn> g_listeners;

void Changed() {
    for (const ListenFn listener : g_listeners) listener();
}

Row* Find(uint32_t id) {
    for (Row& row : g_rows)
        if (row.id == id) return &row;
    return nullptr;
}

bool Editable(const Row& row) { return row.state != State::Converting && !Made(row); }
bool Sendable(const Row& row) { return Editable(row) && CV::HasTitle(row.title); }

// ---- paths ----

// What was typed or pasted without the spaces and the pair of quotes round it.
std::wstring Unquoted(const std::wstring& text) {
    const auto trimmed = [](const std::wstring& s) {
        const size_t from = s.find_first_not_of(L" \t\r\n");
        if (from == std::wstring::npos) return std::wstring();
        return s.substr(from, s.find_last_not_of(L" \t\r\n") - from + 1);
    };
    std::wstring out = trimmed(text);
    if (out.size() >= 2 && out.front() == L'"' && out.back() == L'"') out = trimmed(out.substr(1, out.size() - 2));
    return out;
}

enum class Place : uint8_t { Here, Network, Nowhere };

// Only a path from a drive's root is looked at. Opening another computer's path sends it the player's login name, so
// every such form is told apart here, before anything opens it: two separators (`\\host`, `\\?\UNC`), the `\??\`
// prefix, and a drive that `remote` says is mapped.
Place PlaceOf(const std::wstring& path, bool (*remote)(const wchar_t* root)) {
    const auto separator = [](wchar_t c) { return c == L'\\' || c == L'/'; };
    if (path.size() >= 2 && separator(path[0]) && (separator(path[1]) || path[1] == L'?')) return Place::Network;
    if (path.size() < 3 || path[1] != L':' || !separator(path[2])) return Place::Nowhere;
    const wchar_t root[] = {path[0], L':', L'\\', L'\0'};
    return remote(root) ? Place::Network : Place::Here;
}

bool IsRemoteDrive(const wchar_t* root) { return ::GetDriveTypeW(root) == DRIVE_REMOTE; }

bool IsMdl(const fs::path& path) { return ::_wcsicmp(path.extension().c_str(), L".mdl") == 0; }

// A path as Windows compares file names: without case.
std::wstring Key(const fs::path& path) {
    std::wstring key = path.native();
    ::CharUpperBuffW(key.data(), static_cast<DWORD>(key.size()));
    return key;
}

// Whether `path` is `<name>T.mdl` or `<name>NN.mdl` of a model among `keys`.
bool IsCompanion(const fs::path& path, const std::unordered_set<std::wstring>& keys) {
    const std::wstring stem = path.stem().native();
    const auto of = [&](size_t suffix) {
        const std::wstring name = stem.substr(0, stem.size() - suffix) + path.extension().native();
        return keys.count(Key(path.parent_path() / name)) != 0;
    };
    const auto digit = [](wchar_t c) { return c >= L'0' && c <= L'9'; };
    const size_t n = stem.size();
    if (n > 1 && (stem[n - 1] == L'T' || stem[n - 1] == L't') && of(1)) return true;
    return n > 2 && digit(stem[n - 2]) && digit(stem[n - 1]) && of(2);
}

struct Sifted {
    std::vector<fs::path> add;
    bool full = false;
};

// Which of the models `found` get a row beside those `listed`; a model's own files get one only with `companions`.
Sifted Sift(const std::vector<fs::path>& listed, const std::vector<fs::path>& found, bool companions = false) {
    std::unordered_set<std::wstring> models, taken;
    for (const fs::path& p : listed) taken.insert(Key(p));
    models = taken;
    for (const fs::path& p : found) models.insert(Key(p));
    Sifted out;
    for (const fs::path& p : found) {
        if (taken.count(Key(p)) || (!companions && IsCompanion(p, models))) continue;
        if (listed.size() + out.add.size() >= static_cast<size_t>(kMostRows)) {
            out.full = true;
            break;
        }
        taken.insert(Key(p));
        out.add.push_back(p);
    }
    return out;
}

struct Found {
    std::vector<fs::path> models;
    bool unread = false;
    bool large = false;
};

// `given` with every folder replaced by its `.mdl` files, by name. A link in a folder is not followed. The skin worker.
Found Expanded(const std::vector<fs::path>& given) {
    Found found;
    std::vector<fs::path>& out = found.models;
    int looked = 0;
    for (const fs::path& path : given) {
        if (IsMdl(path)) {
            out.push_back(path);
            continue;
        }
        std::vector<fs::path> models;
        std::error_code ec;
        for (fs::directory_iterator it(path, ec), end; !ec && it != end; it.increment(ec), ++looked) {
            if (looked >= kMostLooked) {
                found.large = true;
                break;
            }
            std::error_code type;
            if (IsMdl(it->path()) && it->symlink_status(type).type() == fs::file_type::regular)
                models.push_back(it->path());
        }
        found.unread = found.unread || (ec && ec != std::errc::no_such_file_or_directory);
        std::sort(models.begin(), models.end(), [](const fs::path& a, const fs::path& b) { return Key(a) < Key(b); });
        out.insert(out.end(), models.begin(), models.end());
    }
    return found;
}

// The models an Add found become rows. Game thread.
void Take(const Found& got, bool network) {
    const std::vector<fs::path>& found = got.models;
    std::vector<fs::path> listed;
    listed.reserve(g_rows.size());
    for (const Row& row : g_rows) listed.push_back(row.mdl);
    const Sifted sifted = Sift(listed, found, RedC::Is(RedC::Arm::TListed));   // [dev] drill
    for (const fs::path& p : sifted.add) g_rows.push_back(Row{++g_lastId, p, SI::TitleOfModel(p)});
    g_said = network          ? Said::Network
             : sifted.full    ? Said::Full
             : got.unread     ? Said::Unread
             : got.large      ? Said::Large
             : found.empty()  ? Said::NoModel
                              : Said::Nothing;
    UE_LOGI("convert_list: %zu model(s) found, %zu row(s) added, %zu listed", found.size(), sifted.add.size(),
            g_rows.size());
    Changed();
}

// The library has read the folder to its end: a made row whose skin it does not hold waits again. A skin past the
// library's bound was never among those it holds. A running order waits for this walk itself before it answers.
void OnLibraryNews(LB::News news) {
    if (news != LB::News::WalkEnd || LB::Walking()) return;
    bool moved = false;
    for (Row& row : g_rows) {
        LB::State state{};
        if (!Made(row) || row.outcome.pastList || row.outcome.skin.empty() || LB::Find(row.outcome.skin, state)) continue;
        row.state = State::Waiting;
        row.outcome = {};
        moved = true;
    }
    if (moved) Changed();
}

void Answered(uint32_t id, const SI::Outcome& outcome) {
    Row* const row = Find(id);
    if (!row) return;
    row->state = State::Answered;
    row->outcome = outcome;
    if (Made(*row)) row->title = CV::CleanTitle(row->title);   // as the file has it
    Changed();
}

}  // namespace

bool Made(const Row& row) {
    return row.state == State::Answered && (row.outcome.end == SI::End::Made || row.outcome.end == SI::End::Held);
}

Counts CountsOf(const std::vector<Row>& rows) {
    Counts counts;
    for (const Row& row : rows) {
        if (Made(row)) ++counts.ready;
        else ++counts.notMade;
        if (Sendable(row)) ++counts.toConvert;
    }
    return counts;
}

const std::vector<Row>& Rows() { return g_rows; }

Said LastSaid() { return g_said; }

void Add(const std::vector<std::wstring>& paths) {
    std::vector<fs::path> given;
    bool network = false, folders = false, any = false;
    for (const std::wstring& raw : paths) {
        const std::wstring text = Unquoted(raw);
        if (text.empty()) continue;
        any = true;
        const Place place = PlaceOf(text, &IsRemoteDrive);
        if (place == Place::Network) network = true;
        if (place != Place::Here) continue;
        given.push_back(fs::path(text).lexically_normal());
        folders = folders || !IsMdl(given.back());
    }
    if (!any) return;   // a window closed without a choice, or an empty field
    if (!folders) {
        Take({given}, network);
        return;
    }
    W::Post(W::Queue::Make, [given = std::move(given), network] {
        GT::Post([found = Expanded(given), network] { Take(found, network); });
    });
}

void SetTitle(uint32_t id, std::string title) {
    Row* const row = Find(id);
    if (!row || !Editable(*row) || row->title == title) return;
    row->title = std::move(title);
    Changed();
}

void SetAdult(uint32_t id, bool adult) {
    Row* const row = Find(id);
    if (!row || !Editable(*row) || row->adult == adult) return;
    row->adult = adult;
    Changed();
}

void Remove(uint32_t id) {
    const Row* const row = Find(id);
    if (!row || row->state == State::Converting) return;
    g_rows.erase(g_rows.begin() + (row - g_rows.data()));
    Changed();
}

void Convert() {
    std::vector<std::pair<uint32_t, SI::Order>> orders;
    for (Row& row : g_rows) {
        if (!Sendable(row)) continue;
        row.state = State::Converting;
        row.outcome = {};
        orders.emplace_back(row.id, SI::Order{row.mdl, row.title, row.adult});
    }
    if (orders.empty()) return;
    g_said = Said::Nothing;
    Changed();
    for (auto& [id, order] : orders)
        SI::Import(std::move(order), [id = id](const SI::Outcome& outcome) { Answered(id, outcome); });
}

void Install() {
    static bool installed = false;
    if (installed) return;
    installed = true;
    LB::Subscribe(&OnLibraryNews);
}

void Subscribe(ListenFn changed) {
    if (std::find(g_listeners.begin(), g_listeners.end(), changed) == g_listeners.end()) g_listeners.push_back(changed);
}

bool RunSelftest() {
    static std::once_flag once;
    static bool verdict = false;
    std::call_once(once, [] {
        int total = 0, pass = 0;
        std::string firstFail;
        const auto expect = [&](bool ok, const char* what) {
            ++total;
            if (ok) ++pass;
            else if (firstFail.empty()) firstFail = what;
        };

        expect(Unquoted(L"  \"C:\\a b\\x.mdl\" \r\n") == L"C:\\a b\\x.mdl" && Unquoted(L"C:\\x.mdl") == L"C:\\x.mdl",
               "the quotes and spaces round a pasted path go");
        expect(Unquoted(L"\"\"").empty() && Unquoted(L"   ").empty() && Unquoted(L"\"") == L"\"",
               "nothing between the quotes is nothing");

        const auto mapped = [](const wchar_t* root) { return root[0] == L'Z'; };
        const auto at = [&](const wchar_t* path) { return PlaceOf(path, mapped); };
        expect(at(L"\\\\host\\share\\a.mdl") == Place::Network && at(L"//host/share/a.mdl") == Place::Network &&
                   at(L"\\/host\\a.mdl") == Place::Network,
               "another computer's path by either separator");
        expect(at(L"\\\\?\\UNC\\host\\a.mdl") == Place::Network && at(L"\\??\\UNC\\host\\a.mdl") == Place::Network,
               "... and by the long prefixes");
        expect(at(L"Z:\\a.mdl") == Place::Network && at(L"C:\\a.mdl") == Place::Here && at(L"C:/a b") == Place::Here,
               "a mapped drive is another computer, a local one is not");
        expect(at(L"a.mdl") == Place::Nowhere && at(L"C:a.mdl") == Place::Nowhere && at(L"\\a.mdl") == Place::Nowhere,
               "a path not from a drive's root is not looked at");

        expect(IsMdl(L"C:\\a.MDL") && !IsMdl(L"C:\\a.mdl.bak") && !IsMdl(L"C:\\mdl"), "a model by its extension");

        const Sifted pair = Sift({}, {L"C:\\m\\aT.mdl", L"C:\\m\\a01.mdl", L"C:\\M\\A.mdl", L"C:\\m\\a12.MDL"});
        expect(pair.add.size() == 1 && pair.add[0] == fs::path(L"C:\\M\\A.mdl") && !pair.full,
               "a model's texture and part files get no row, in any order and case");
        expect(Sift({}, {L"C:\\m\\aT.mdl", L"C:\\n\\a.mdl", L"C:\\m\\b01.mdl"}).add.size() == 3,
               "with no model of its own in the folder such a name is a model");
        const Sifted again = Sift({L"C:\\m\\a.mdl"}, {L"c:\\M\\A.MDL", L"C:\\m\\at.mdl", L"C:\\m\\b.mdl", L"C:\\m\\B.mdl"});
        expect(again.add.size() == 1 && again.add[0] == fs::path(L"C:\\m\\b.mdl"),
               "a listed path gets no second row, and a listed model's texture file none");

        std::vector<fs::path> many;
        for (int i = 0; i < kMostRows; ++i) many.push_back(L"C:\\m\\s" + std::to_wstring(i) + L"x.mdl");
        const Sifted all = Sift({}, many);
        expect(all.add.size() == static_cast<size_t>(kMostRows) && !all.full, "the list takes its bound");
        const Sifted over = Sift({L"C:\\m\\first.mdl"}, many);
        expect(over.add.size() == static_cast<size_t>(kMostRows - 1) && over.full, "one more is left out and said");
        const Sifted known = Sift(many, {many[0]});
        expect(known.add.empty() && !known.full, "a full list is not told of a path it holds");

        const auto row = [](const char* title, State state, SI::End end) {
            Row r;
            r.title = title;
            r.state = state;
            r.outcome.end = end;
            return r;
        };
        const Counts counts = CountsOf({row("a", State::Waiting, SI::End::NoMemory),
                                        row("  ", State::Waiting, SI::End::NoMemory),
                                        row("c", State::Converting, SI::End::NoMemory),
                                        row("d", State::Answered, SI::End::Made),
                                        row("e", State::Answered, SI::End::Held),
                                        row("f", State::Answered, SI::End::Refused)});
        expect(counts.ready == 2 && counts.notMade == 4 && counts.toConvert == 2,
               "made and held are ready; a row with no name, or whose order runs, is not sent");

        verdict = firstFail.empty();
        if (verdict) UE_LOGI("convert_list selftest: %d/%d PASS", pass, total);
        else UE_LOGE("convert_list selftest FAIL: %s (%d of %d passed)", firstFail.c_str(), pass, total);
    });
    return verdict;
}

}  // namespace ui::convert_list
