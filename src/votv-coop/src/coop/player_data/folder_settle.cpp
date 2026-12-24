// coop/player_data/folder_settle.cpp -- see coop/player_data/folder_settle.h.

#include "coop/player_data/folder_settle.h"

#include "coop/player_data/player_data_dir.h"
#include "ue_wrap/core/log.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <knownfolders.h>
#include <shlobj.h>

#include <filesystem>
#include <system_error>

namespace coop::player_data {
namespace {

namespace fs = std::filesystem;

// The variable's whole value, "" when it is unset.
std::wstring Variable(const wchar_t* name) {
    const DWORD size = ::GetEnvironmentVariableW(name, nullptr, 0);
    if (size == 0) return {};
    std::wstring value(size, L'\0');
    const DWORD n = ::GetEnvironmentVariableW(name, value.data(), size);
    if (n == 0 || n >= size) return {};
    value.resize(n);
    return value;
}

std::wstring LocalAppData() {
    const std::wstring drill = Variable(L"VOTVCOOP_LOCALAPPDATA_DRILL");
    if (!drill.empty()) return drill;
    PWSTR p = nullptr;
    std::wstring out;
    if (SUCCEEDED(::SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &p)) && p) out = p;
    if (p) ::CoTaskMemFree(p);
    return out;
}

bool SameFolder(const fs::path& a, const fs::path& b) {
    if (::_wcsicmp(a.lexically_normal().c_str(), b.lexically_normal().c_str()) == 0) return true;
    std::error_code ec;
    return fs::equivalent(a, b, ec) && !ec;
}

}  // namespace

std::wstring ComputedFolder() {
    std::wstring base = LocalAppData();
    while (!base.empty() && (base.back() == L'\\' || base.back() == L'/')) base.pop_back();
    if (base.empty()) return {};
    return base + L"\\VotV\\Saved\\SaveGames\\" + kFolderName;
}

void SettleFolder() {
    std::wstring dir = Variable(L"VOTVCOOP_PLAYER_DATA_DIR");
    // The data drill presses "take them" and gives rights: with no folder of its own named it gets none, and does not
    // run (coop/dev/data_drill.cpp).
    const std::wstring drill = Variable(L"VOTVCOOP_DATA_DRILL");
    const bool strayDrill = dir.empty() && !drill.empty() && drill != L"off" &&
                            Variable(L"VOTVCOOP_LOCALAPPDATA_DRILL").empty();
    if (strayDrill) UE_LOGW("player_data: the data drill names no folder -- none is opened");
    else if (dir.empty()) dir = ComputedFolder();
    Publish(dir);
}

void CompareWithEngine(const std::wstring& engineSaveGamesDir) {
    const std::wstring computed = ComputedFolder();
    const std::wstring engine = engineSaveGamesDir.empty() ? std::wstring() : engineSaveGamesDir + kFolderName;
    const bool same = !computed.empty() && !engine.empty() && SameFolder(computed, engine);
    UE_LOGI("player_data: computed %ls engine %ls same=%d", computed.empty() ? L"(none)" : computed.c_str(),
            engine.empty() ? L"(none)" : engine.c_str(), same ? 1 : 0);
    if (!same && !engine.empty())
        UE_LOGW("player_data: the game keeps its saves elsewhere than the mod computed -- the mod's data stays in "
                "the computed folder, or in the one the variable names");
}

}  // namespace coop::player_data
