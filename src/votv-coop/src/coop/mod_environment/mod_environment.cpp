// coop/mod_environment/mod_environment.cpp -- see coop/mod_environment/mod_environment.h.

#include "coop/mod_environment/mod_environment.h"

#include "coop/dev/mods_drill.h"
#include "coop/text/name_filter.h"
#include "coop/text/utf8_codec.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/paths.h"

#include <nlohmann/json.hpp>

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <system_error>
#include <vector>

namespace coop::mod_environment {
namespace {

namespace fs = std::filesystem;

constexpr size_t    kNameChars = 64;
constexpr uintmax_t kModsTxtBytes = 1024 * 1024;
constexpr uintmax_t kManifestBytes = 64 * 1024;

// The mods UE4SS itself ships (reference/RE-UE4SS/assets/Mods), so they stand in almost every install.
constexpr const wchar_t* kShippedMods[] = {
    L"ActorDumperMod", L"BPML_GenericFunctions", L"BPModLoaderMod", L"CheatManagerEnablerMod", L"ConsoleCommandsMod",
    L"ConsoleEnablerMod", L"jsbLuaProfilerMod", L"Keybinds", L"LineTraceMod", L"SplitScreenMod", L"shared"};

bool SameNoCase(const std::wstring& a, const std::wstring& b) { return ::_wcsicmp(a.c_str(), b.c_str()) == 0; }

std::wstring Lower(std::wstring s) {
    for (wchar_t& c : s) c = static_cast<wchar_t>(::towlower(c));
    return s;
}

// Is `dirName` our own package's folder? Both install lanes are covered by one rule because both derive the name from the
// package name we choose: the hand install uses multivoid (install.md), and a mod manager names each package
// <Team>-<Name>, which for us is Pelmentor-Multivoid.
bool IsOurName(const std::wstring& dirName) {
    const std::wstring lower = Lower(dirName);
    if (lower == L"multivoid") return true;
    const std::wstring suffix = L"-multivoid";
    return lower.size() > suffix.size() && lower.compare(lower.size() - suffix.size(), suffix.size(), suffix) == 0;
}

bool IsShippedMod(const std::wstring& dirName) {
    for (const wchar_t* shipped : kShippedMods)
        if (SameNoCase(dirName, shipped)) return true;
    return false;
}

// A name a stranger's file or folder gave, as it may be shown and logged.
std::string Shown(const std::wstring& raw) {
    std::wstring w = coop::text::CapCodepoints(coop::text::FilterNameChars(raw), kNameChars);
    while (!w.empty() && w.back() == L' ') w.pop_back();
    return coop::text::ToUtf8(w);
}

// The whole file when it is no longer than `cap`.
bool ReadSmall(const fs::path& path, uintmax_t cap, std::string& out) {
    std::error_code ec;
    const uintmax_t size = fs::file_size(path, ec);
    if (ec || size > cap) return false;
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return out.size() <= cap;
}

// The mod in `dir`: name and version from its Thunderstore manifest.json, else the folder's name and no version. A file that
// is over the cap, not JSON, or missing either field is no manifest.
OtherMod Describe(const fs::path& dir) {
    OtherMod out{Shown(dir.filename().wstring()), std::string()};
    std::string bytes;
    if (!ReadSmall(dir / L"manifest.json", kManifestBytes, bytes)) return out;
    if (bytes.size() >= 3 && bytes.compare(0, 3, "\xEF\xBB\xBF") == 0) bytes.erase(0, 3);
    const nlohmann::json j = nlohmann::json::parse(bytes, nullptr, /*allow_exceptions=*/false);
    if (!j.is_object()) return out;
    const auto name = j.find("name");
    const auto version = j.find("version_number");
    if (name == j.end() || version == j.end() || !name->is_string() || !version->is_string()) return out;
    const std::string rawName = name->get<std::string>();
    const std::string rawVersion = version->get<std::string>();
    std::wstring wideName, wideVersion;
    if (!coop::text::FromUtf8Strict(rawName.data(), rawName.size(), &wideName) ||
        !coop::text::FromUtf8Strict(rawVersion.data(), rawVersion.size(), &wideVersion))
        return out;
    const std::string shownName = Shown(wideName);
    const std::string shownVersion = Shown(wideVersion);
    if (shownName.empty() || shownVersion.empty()) return out;
    return OtherMod{shownName, shownVersion};
}

// The names mods.txt switches on, by UE4SS's own reading of it: a line holding a ';' or of four characters or fewer is
// skipped, spaces are removed, the name ends at the first ':' and the value follows the last one.
std::vector<std::wstring> SwitchedOn(const fs::path& modsDir) {
    std::vector<std::wstring> out;
    std::string text;
    if (!ReadSmall(modsDir / L"mods.txt", kModsTxtBytes, text)) return out;  // a managed profile may have none
    if (text.size() >= 3 && text.compare(0, 3, "\xEF\xBB\xBF") == 0) text.erase(0, 3);
    size_t i = 0;
    while (i < text.size()) {
        size_t end = text.find('\n', i);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(i, end - i);
        i = end + 1;
        while (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.find(';') != std::string::npos || line.size() <= 4) continue;
        line.erase(std::remove(line.begin(), line.end(), ' '), line.end());
        const std::string name = line.substr(0, line.find(':'));
        const size_t last = line.find_last_of(':');
        const std::string value = last == std::string::npos ? line : line.substr(last + 1);
        if (value.empty() || value[0] != '1' || name.empty()) continue;
        out.push_back(coop::text::FromUtf8Lossy(name.data(), name.size()));
    }
    return out;
}

// The UE4SS mods of `roots`, and the folder names counted, for the pak pass.
void CountUe4ssMods(const Roots& roots, bool readEnabledTxt, std::vector<OtherMod>& out, std::vector<std::wstring>& folders) {
    const fs::path mods(roots.mods);
    const std::vector<std::wstring> on = SwitchedOn(mods);
    std::error_code ec;
    for (fs::directory_iterator it(mods, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code entry;
        if (!it->is_directory(entry)) continue;
        const fs::path& dir = it->path();
        const std::wstring folder = dir.filename().wstring();
        if (IsOurName(folder) || IsShippedMod(folder)) continue;
        if (!roots.ownFolder.empty() && SameNoCase(folder, roots.ownFolder)) continue;
        // UE4SS installs a folder as a mod only when it has something to run.
        if (!fs::is_directory(dir / L"Scripts", entry) && !fs::is_directory(dir / L"dlls", entry)) continue;
        // UE4SS names a mod by the folder name's stem.
        const bool listed = std::find(on.begin(), on.end(), dir.stem().wstring()) != on.end();
        if (!listed && !(readEnabledTxt && fs::exists(dir / L"enabled.txt", entry))) continue;
        out.push_back(Describe(dir));
        folders.push_back(folder);
    }
}

bool IsPak(const fs::path& file) { return SameNoCase(file.extension().wstring(), L".pak"); }

bool HoldsPak(const fs::path& dir) {
    std::error_code ec;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code entry;
        if (it->is_regular_file(entry) && IsPak(it->path())) return true;
    }
    return false;
}

// Foreign Blueprint mods: the paks under Content\Paks\LogicMods that are not ours. A hand install leaves a foreign pak at the
// top level; a mod manager gives every package its own LogicMods\<Team>-<Name>\ folder, so both depths are listed and a
// folder is one mod. skin_registry.cpp reads the same directory on the same assumption.
void CountPaks(const Roots& roots, const std::vector<std::wstring>& folders, std::vector<OtherMod>& out) {
    std::error_code ec;
    for (fs::directory_iterator it(fs::path(roots.logicPaks), ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code entry;
        if (it->is_regular_file(entry)) {
            if (IsPak(it->path())) out.push_back(OtherMod{Shown(it->path().filename().wstring()), std::string()});
            continue;
        }
        if (!it->is_directory(entry)) continue;
        const std::wstring folder = it->path().filename().wstring();
        if (IsOurName(folder) || (!roots.ownFolder.empty() && SameNoCase(folder, roots.ownFolder))) continue;
        const bool counted = std::any_of(folders.begin(), folders.end(),
                                         [&](const std::wstring& f) { return SameNoCase(f, folder); });
        if (!counted && HoldsPak(it->path())) out.push_back(Describe(it->path()));
    }
}

std::string List(const std::vector<OtherMod>& mods) {
    std::string s;
    for (const OtherMod& m : mods) {
        if (!s.empty()) s += ", ";
        s += m.name;
        if (!m.version.empty()) s += " " + m.version;
    }
    return s;
}

std::once_flag        g_once;
std::vector<OtherMod> g_others;
std::atomic<bool>     g_ready{false};

}  // namespace

std::string NameAndVersion(const OtherMod& mod) {
    return mod.version.empty() ? mod.name : mod.name + " " + mod.version;
}

Roots InstallRoots() {
    Roots roots;
    const std::wstring exeDir = ue_wrap::paths::ExeDir();
    // The folder our own package stands in: a manager's profile, or Mods beside UE4SS wherever that install keeps it.
    const fs::path own(ue_wrap::paths::ModDataDir());
    roots.mods = own.empty() ? exeDir + L"\\Mods" : own.parent_path().wstring();
    // exeDir = ...\VotV\Binaries\Win64  ->  ...\VotV\Content\Paks\LogicMods
    roots.logicPaks = (fs::path(exeDir).parent_path().parent_path() / L"Content" / L"Paks" / L"LogicMods").wstring();
    roots.ownFolder = own.filename().wstring();
    return roots;
}

std::vector<OtherMod> Census(const Roots& roots, bool readEnabledTxt) {
    std::vector<OtherMod> out;
    std::vector<std::wstring> folders;
    CountUe4ssMods(roots, readEnabledTxt, out, folders);
    CountPaks(roots, folders, out);
    std::sort(out.begin(), out.end(), [](const OtherMod& a, const OtherMod& b) {
        const int by = ::_stricmp(a.name.c_str(), b.name.c_str());
        return by != 0 ? by < 0 : a.version < b.version;
    });
    return out;
}

void Run() {
    std::call_once(g_once, [] {
        Roots roots = InstallRoots();
        bool readEnabledTxt = true;
        coop::dev::mods_drill::TakeRoots(roots, readEnabledTxt);  // [dev] mods_drill: its planted folders stand in for these
        g_others = Census(roots, readEnabledTxt);
        g_ready.store(true, std::memory_order_release);
        if (g_others.empty())
            UE_LOGI("mod_env: no other mods beside Multivoid in this install");
        else
            UE_LOGW("mod_env: other mods beside Multivoid: [%s]", ue_wrap::log::Text(List(g_others)).c_str());
        // The player is told once per set in the game's hint feed (coop/mod_environment/mods_notice), and every bug report
        // carries the list (coop/bug_report/report_bundle). Nothing here judges a mod.
    });
}

const std::vector<OtherMod>& Others() {
    static const std::vector<OtherMod> kNone;
    return g_ready.load(std::memory_order_acquire) ? g_others : kNone;
}

}  // namespace coop::mod_environment
