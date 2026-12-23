// l10n/l10n.cpp -- the lookups and Choose: the language chosen, and each language's catalogue built once.

#include "l10n/l10n.h"

#include "catalog.h"
#include "locale_choice.h"
#include "po_reader.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/paths.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cwchar>
#include <mutex>
#include <string>
#include <vector>

namespace l10n {
namespace {

using detail::Catalog;
using detail::Entry;

// The catalogue in use, null for English. A published catalogue is never freed: every pointer a lookup returned stays
// valid for the process.
std::atomic<const Catalog*> g_cat{nullptr};
std::atomic<unsigned> g_revision{0};   // bumped after each change of g_cat

// What Choose keeps, under g_chooseMu. One catalogue per source (CatalogueOf), so switching to and fro builds nothing; a
// source whose files held nothing is kept as null and is not read again.
struct Kept {
    std::string source;
    const Catalog* cat;
};
std::mutex g_chooseMu;
std::vector<Kept> g_kept;
std::string g_source;     // the source of the choice in use
bool g_chosen = false;    // a choice has been made

const Entry* Lookup(const char* ctx, const char* msgid) {
    const Catalog* c = g_cat.load(std::memory_order_acquire);
    return (c && msgid) ? c->Find(ctx, msgid) : nullptr;   // an entry always holds a form
}

const char* Plural(const char* ctx, const char* singular, const char* plural, unsigned long long n) {
    const Catalog* c = g_cat.load(std::memory_order_acquire);
    if (c && singular) {
        const Entry* e = c->Find(ctx, singular);
        // A plural msgid answered by a singular entry is no answer: the English rule applies.
        if (e && e->plural) return e->forms[c->SelectForm(*e, n)].c_str();
    }
    return n == 1 ? singular : plural;
}

// An RCDATA resource of our own module, by name; the bytes live in the mapped image for the process.
std::string_view Resource(const std::wstring& name) {
    HMODULE self = nullptr;
    ::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                         reinterpret_cast<LPCWSTR>(&Resource), &self);
    if (!self) return {};
    HRSRC res = ::FindResourceW(self, name.c_str(), reinterpret_cast<LPCWSTR>(RT_RCDATA));
    if (!res) return {};
    HGLOBAL glob = ::LoadResource(self, res);
    const DWORD size = ::SizeofResource(self, res);
    const void* p = glob ? ::LockResource(glob) : nullptr;
    if (!p || size == 0) return {};
    return std::string_view(static_cast<const char*>(p), size);
}

// A file of at most one byte past the reader's cap, so an oversize file is refused by the reader. Shared
// for writing and deleting too: a translator's editor holds the file open while the game starts. A file
// that exists but cannot be read is said; one that is not there is the usual case and says nothing.
bool ReadFileBytes(const std::wstring& path, std::string& out) {
    HANDLE h = ::CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                             nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        const DWORD err = ::GetLastError();
        if (err != ERROR_FILE_NOT_FOUND && err != ERROR_PATH_NOT_FOUND)
            UE_LOGW("l10n: '%ls' exists but could not be opened (error %lu) -- it is not used", path.c_str(), err);
        return false;
    }
    out.resize(po::kMaxFileBytes + 1);
    DWORD got = 0;
    const BOOL ok = ::ReadFile(h, out.data(), static_cast<DWORD>(out.size()), &got, nullptr);
    ::CloseHandle(h);
    if (!ok) return false;
    out.resize(got);
    return true;
}

std::wstring Widen(const std::string& s) { return std::wstring(s.begin(), s.end()); }   // ASCII tags

// Header text from a translator's file, for a log line: control bytes become spaces.
std::string Printable(const std::string& s) {
    std::string out = s.substr(0, 120);
    for (char& c : out)
        if (static_cast<unsigned char>(c) < 0x20 || c == 0x7F) c = ' ';
    return out;
}

std::string ResourceName(const std::string& level) {
    std::string n = "L10N_";
    for (char c : level) n.push_back((c >= 'a' && c <= 'z') ? static_cast<char>(c - 'a' + 'A') : c);
    return n;
}

// The player's override folder, with its separator. An exe dir that could not be read would put it at the drive's root:
// no overrides then.
std::wstring OverrideDir() {
    const std::wstring exeDir = ue_wrap::paths::ExeDir();
    return exeDir.empty() ? std::wstring() : exeDir + L"\\multivoid_locale\\";
}

// The most specific level of `tag` that has a pack or an override file, "" for none: two tags with one answer load one
// catalogue.
std::string CatalogueOf(const std::string& tag) {
    const std::wstring dir = OverrideDir();
    for (const std::string& level : {tag, tag.substr(0, tag.find('_'))}) {
        if (level.empty()) continue;
        if (!Resource(Widen(ResourceName(level))).empty()) return level;
        if (!dir.empty() && ::GetFileAttributesW((dir + Widen(level) + L".po").c_str()) != INVALID_FILE_ATTRIBUTES)
            return level;
    }
    return {};
}

// One source into the catalogue, its outcome logged. Returns the rule its plural entries use.
int Load(Catalog& cat, const std::string& name, const std::string& level, std::string_view bytes,
         int fallbackRule, size_t& refusedTotal, std::string& summary) {
    const po::File f = po::Read(bytes);
    if (!f.ok) {
        UE_LOGW("l10n: %s refused whole (line %d: %s) -- nothing of it is used", name.c_str(), f.refusal.line,
                f.refusal.what.c_str());
        summary += ", " + name + " refused";
        return fallbackRule;
    }
    if (f.charsetAssumed) UE_LOGI("l10n: %s names no charset -- read as UTF-8", name.c_str());
    if (!f.language.empty() && detail::NormaliseTag(f.language) != level)
        UE_LOGW("l10n: %s says Language '%s' but is loaded as %s", name.c_str(), Printable(f.language).c_str(),
                level.c_str());
    detail::SourceReport rep;
    rep.name = name;
    const int rule = cat.Insert(f, fallbackRule, rep);
    if (!rep.pluralNote.empty())
        UE_LOGW("l10n: %s has a Plural-Forms that does not compile (%s) -- %s", name.c_str(),
                rep.pluralNote.c_str(), rule >= 0 ? "its plural entries take the pack's rule"
                                                  : "its plural entries are refused");
    // One line per refused entry up to a cap, then the count: a broken file must not flood the log.
    constexpr size_t kSaidMax = 20;
    for (size_t i = 0; i < rep.refused.size() && i < kSaidMax; ++i)
        UE_LOGW("l10n: %s line %d refused: %s", name.c_str(), rep.refused[i].line, rep.refused[i].what.c_str());
    if (rep.refused.size() > kSaidMax)
        UE_LOGW("l10n: %s -- %zu more refused entries not listed", name.c_str(), rep.refused.size() - kSaidMax);
    refusedTotal += rep.refused.size();
    summary += ", " + name + " " + std::to_string(rep.inserted) + " entries";
    if (!rep.translator.empty()) summary += " (translator " + Printable(rep.translator) + ")";
    if (!rep.team.empty()) summary += " (team " + Printable(rep.team) + ")";
    return rule;
}

}  // namespace

const char* T(const char* msgid) {
    const Entry* e = Lookup(nullptr, msgid);
    return e ? e->forms[0].c_str() : msgid;
}

const char* Tc(const char* ctx, const char* msgid) {
    const Entry* e = Lookup(ctx, msgid);
    return e ? e->forms[0].c_str() : msgid;
}

const char* Tn(const char* singular, const char* plural, unsigned long long n) {
    return Plural(nullptr, singular, plural, n);
}

const char* ActiveLocale() {
    const Catalog* c = g_cat.load(std::memory_order_acquire);
    return c ? c->Locale().c_str() : "";
}

unsigned Revision() { return g_revision.load(std::memory_order_acquire); }

std::vector<std::string> AvailableLocales() {
    std::vector<std::string> tags;
    // A tag is kept only when it is one: the language alone or with its region, in gettext's spelling.
    auto keep = [&tags](std::string tag) {
        if (!tag.empty() && detail::NormaliseTag(tag) == tag) tags.push_back(std::move(tag));
    };
    HMODULE self = nullptr;
    ::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                         reinterpret_cast<LPCWSTR>(&AvailableLocales), &self);
    std::vector<std::wstring> packs;
    if (self)
        ::EnumResourceNamesW(self, reinterpret_cast<LPCWSTR>(RT_RCDATA),
                             [](HMODULE, LPCWSTR, LPWSTR name, LONG_PTR ctx) -> BOOL {
                                 if (!IS_INTRESOURCE(name) && std::wcsncmp(name, L"L10N_", 5) == 0)
                                     reinterpret_cast<std::vector<std::wstring>*>(ctx)->push_back(name + 5);
                                 return TRUE;
                             },
                             reinterpret_cast<LONG_PTR>(&packs));
    // The resource name upper-cases the tag (ResourceName): the language goes back to lower case, the region stays.
    for (const std::wstring& p : packs) {
        std::string tag;
        bool region = false;
        for (wchar_t c : p) {
            if (c > 127) { tag.clear(); break; }
            if (c == L'_') region = true;
            tag.push_back(region || c == L'_' ? static_cast<char>(c) : static_cast<char>(std::tolower(c)));
        }
        keep(tag);
    }
    const std::wstring exeDir = ue_wrap::paths::ExeDir();
    if (!exeDir.empty()) {
        WIN32_FIND_DATAW fd;
        HANDLE h = ::FindFirstFileW((exeDir + L"\\multivoid_locale\\*.po").c_str(), &fd);
        if (h != INVALID_HANDLE_VALUE) {
            do {
                std::string stem;
                for (const wchar_t* c = fd.cFileName; *c && *c != L'.'; ++c) stem.push_back(*c > 127 ? '?' : static_cast<char>(*c));
                keep(stem);
            } while (::FindNextFileW(h, &fd));
            ::FindClose(h);
        }
    }
    std::sort(tags.begin(), tags.end());
    tags.erase(std::unique(tags.begin(), tags.end()), tags.end());
    return tags;
}

bool WasFound(const char* ctx, const char* msgid) {
    const Catalog* c = g_cat.load(std::memory_order_acquire);
    const Entry* e = (c && msgid) ? c->Peek(ctx, msgid) : nullptr;
    return e && e->hit.load(std::memory_order_relaxed);
}

bool HasTranslation(const char* ctx, const char* msgid) {
    const Catalog* c = g_cat.load(std::memory_order_acquire);
    return c && msgid && c->Peek(ctx, msgid) != nullptr;
}

size_t FoundCount() {
    const Catalog* c = g_cat.load(std::memory_order_acquire);
    return c ? c->FoundCount() : 0;
}

bool FollowsGame(const char* language) {
    if (!language || !*language) return true;
    std::string lower;
    for (const char* c = language; *c; ++c)
        lower.push_back((*c >= 'A' && *c <= 'Z') ? static_cast<char>(*c - 'A' + 'a') : *c);
    return lower == "auto";
}

namespace {

// The catalogue of `tag`, its levels read from the embedded packs and the player's override files and logged with what
// was chosen and why; null when no source held an entry.
const Catalog* Build(const std::string& tag, const std::string& why) {
    // The levels, in rising priority: the language alone, then with its region.
    const size_t us = tag.find('_');
    std::string levels[2];
    int nLevels = 0;
    levels[nLevels++] = tag.substr(0, us);
    if (us != std::string::npos) levels[nLevels++] = tag;

    auto* cat = new Catalog(tag);   // immortal: see g_cat
    size_t refused = 0;
    std::string summary;
    const std::wstring dir = OverrideDir();
    for (int i = 0; i < nLevels; ++i) {
        const std::string& level = levels[i];
        int packRule = -1;
        const std::string_view pack = Resource(Widen(ResourceName(level)));
        if (!pack.empty()) packRule = Load(*cat, "embedded pack " + level, level, pack, -1, refused, summary);
        else summary += ", embedded pack " + level + " none";
        std::string bytes;
        if (!dir.empty() && ReadFileBytes(dir + Widen(level) + L".po", bytes))
            Load(*cat, "override " + level + ".po", level, bytes, packRule, refused, summary);
        else
            summary += ", override " + level + ".po none";
    }
    // D8's line: what was chosen, why, and what every source contributed.
    const char* sources = summary.empty() ? "" : summary.c_str() + 2;
    if (cat->Size() == 0) {
        UE_LOGI("l10n: language English (%s) -- no catalogue for %s: %s", why.c_str(), tag.c_str(), sources);
        delete cat;
        return nullptr;
    }
    UE_LOGI("l10n: language %s (%s) -- %s, %zu refused", tag.c_str(), why.c_str(), sources, refused);
    return cat;
}

}  // namespace

bool Choose(const std::string& language, const std::string& gameLanguage) {
    std::lock_guard<std::mutex> lock(g_chooseMu);
    std::string why, tag;
    if (FollowsGame(language.c_str())) {
        const std::string windows = WindowsLanguage();
        const std::string win = windows.empty() ? "unknown" : windows;
        if (gameLanguage.empty()) {
            UE_LOGW("l10n: auto: the game did not say its language (Windows display language %s) -- %s", win.c_str(),
                    g_chosen ? "the language stays" : "English, no catalogue");
            if (g_chosen) return false;
        } else {
            tag = detail::ChoiceTag(gameLanguage);
            why = "auto: the game's language " + gameLanguage + ", Windows display language " + win;
        }
    } else {
        tag = detail::ChoiceTag(language);
        why = "ui.language=" + language;
    }
    const std::string source = tag.empty() ? std::string() : CatalogueOf(tag);
    // The same files as now: nothing changes, and nothing is said.
    if (g_chosen && source == g_source) return false;
    g_chosen = true;
    g_source = source;

    const Catalog* cat = nullptr;
    const auto kept = std::find_if(g_kept.begin(), g_kept.end(), [&](const Kept& k) { return k.source == source; });
    if (!source.empty() && kept != g_kept.end()) {
        cat = kept->cat;
        UE_LOGI("l10n: language %s (%s) -- the catalogue loaded before", cat ? cat->Locale().c_str() : "English", why.c_str());
    } else if (!tag.empty()) {
        cat = Build(tag, why);
        if (!source.empty()) g_kept.push_back({source, cat});
    } else if (!why.empty()) {
        UE_LOGI("l10n: language English (%s) -- not a language tag, no catalogue", why.c_str());
    }
    if (g_cat.load(std::memory_order_relaxed) == cat) return false;
    g_cat.store(cat, std::memory_order_release);
    g_revision.fetch_add(1, std::memory_order_release);
    return true;
}

}  // namespace l10n
