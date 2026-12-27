// coop/dev/skins_screen_drill_setup.cpp -- the files and settings a run of the Skins screen's drills stands on, set at
// its start and set back at its end. See coop/dev/skins_screen_drill_detail.h.

#include "skins_screen_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/mod_data/data_place.h"
#include "coop/player/local_body.h"
#include "coop/player/skin_registry.h"
#include "coop/skin_convert/formula_model.h"
#include "coop/skin_file/skin_library.h"
#include "ui/multiplayer_menu.h"
#include "ui/native_surface.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/engine/world_identity.h"

#include <windows.h>

#include <fstream>
#include <string>
#include <vector>

namespace coop::dev::skins_screen_drill::detail {
namespace {

namespace CF  = coop::config;
namespace CR  = coop::config_registry;
namespace fs  = std::filesystem;
namespace LB  = coop::local_body;
namespace LIB = coop::skin_file::library;
namespace WI  = ue_wrap::world_identity;

constexpr const wchar_t* kPrefix = L"mvdrill_";  // the drills' file names in the skins folder

std::string g_pick, g_backup, g_language;   // the settings at the start, set back at the end

// Whether `name` is a skin of a drill's: a file of it lies in the folder under the drills' prefix. Game thread.
bool DrillsOwn(const std::string& name) {
    for (const fs::path& p : LIB::FilesOf(name))
        if (p.filename().wstring().rfind(kPrefix, 0) == 0) return true;
    return false;
}

}  // namespace

fs::path SkinsDir() {
    const std::wstring& data = coop::data_place::PersonalDir();
    return data.empty() ? fs::path() : fs::path(data) / L"skins";
}

bool Write(const fs::path& p, const void* data, size_t size) {
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
    out.flush();
    return out.good();
}

void TakeOut() {
    std::vector<fs::path> mine;
    std::error_code ec;
    const fs::path dir = SkinsDir();
    if (dir.empty()) return;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
        if (it->path().filename().wstring().rfind(kPrefix, 0) == 0) mine.push_back(it->path());
    for (const fs::path& p : mine) fs::remove(p, ec);
    if (!mine.empty()) UE_LOGI("skins_screen_drill: %zu file(s) of the drill's taken out of the skins folder", mine.size());
}

bool WriteModel(fs::path& dir, fs::path& model) {
    std::error_code ec;
    dir = fs::temp_directory_path(ec) / (L"mv_skins_screen_drill_" + std::to_wstring(::GetCurrentProcessId()));
    if (ec) return false;
    fs::create_directories(dir, ec);
    const coop::skin_convert::FormulaModel formula = coop::skin_convert::MakeFormulaModel(true);
    model = dir / L"mvdrill.mdl";
    return !ec && Write(model, formula.model.data(), formula.model.size()) &&
           Write(dir / L"mvdrillT.mdl", formula.textures.data(), formula.textures.size());
}

void RemoveModels(const fs::path& dir) {
    if (dir.empty()) return;
    std::error_code ec;
    std::vector<fs::path> files;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) files.push_back(it->path());
    for (const fs::path& p : files) fs::remove(p, ec);
    fs::remove(dir, ec);
}

void* MainMenu() { return ue_wrap::ui_menu::GamemodeMenu(); }

bool MainMenuUp() {
    void* const menu = MainMenu();
    return WI::CurrentWorldKind() == WI::WorldKind::Other && ui::native_surface::ViewportReady() && menu &&
           !ue_wrap::ui_menu::IsPauseInstance(menu) && !ue_wrap::ui_menu::MainPageBlocker(menu) &&
           coop::multiplayer_menu::IsInjectedInto(menu);
}

void Shot(const std::string& name, DWORD holdMs) {
    UE_LOGI("rig: SHOT %hs", name.c_str());
    ::Sleep(holdMs);  // the rig captures the window; nothing is judged on the wait
}

bool Stage() {
    if (!Walk()) return false;   // the library says which files hold the saved pick
    if (!OnGame([] {
            g_pick = LB::LocalSkinName();
            if (DrillsOwn(g_pick)) g_pick = coop::skins::kNativeSkinName;
            g_backup = LB::LocalBackupSkinCopy();
            g_language = CF::ResolveString(CR::rows::ui_language);
            LB::RequestSkin(coop::skins::kNativeSkinName);
        }))
        return false;
    Drain();
    OnGame([] { LB::RequestBackupSkin(kBackupSkin); });
    TakeOut();
    return true;
}

void Restore(bool language) {
    OnGame([] {
        ui::native_dialog::Close();
        LB::RequestSkin(g_pick);
    });
    Drain();
    OnGame([&] {
        if (!g_backup.empty()) LB::RequestBackupSkin(g_backup);
        if (language) CF::SetValue(CR::rows::ui_language, g_language.c_str());
    });
    TakeOut();
}

}  // namespace coop::dev::skins_screen_drill::detail
