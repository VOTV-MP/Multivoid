// coop/dev/mod_settings_drill_chat_stage.cpp -- what the mod-settings drill's two chat arms stand on: the hosted server's
// chat.json and the install's rows, held as found and put back, and the Settings screen they run in, the main menu's or,
// at a peer of role host, the pause menu's of the hosted world.

#include "mod_settings_drill_detail.h"

#include "coop/comms/chat_channels_file.h"
#include "coop/server_profile/chat_choice.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "ui/mod_settings/mod_settings.h"
#include "ui/native_screen.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/ui_menu.h"

#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>
#include <vector>

namespace coop::dev::mod_settings_drill::detail::chat {
namespace {

namespace CF = coop::chat_channels_file;
namespace CH = coop::chat_choice;
namespace MS = ui::mod_settings;
namespace fs = std::filesystem;

constexpr uint64_t kReadyBoundMs = 240000;   // the main menu's Settings: a boot's worth

// Game thread only: the drill's frame tail.
bool                        g_inWorld = false;   // the pause menu's screen, not the main menu's
bool                        g_taken = false;     // the choice, the file and the rows as found are held
CF::Stored                  g_found;
std::vector<MS::SavedValue> g_rows;
fs::path                    g_path;              // empty while the server has no folder
bool                        g_had = false;
std::string                 g_bytes;

fs::path FilePath() {
    const std::wstring folder = CH::Folder();
    return folder.empty() ? fs::path() : fs::path(folder) / L"chat.json";
}

// The main menu's Settings, pressed once as its button does, until the sections stand in it.
void MenuTick(void (*tick)(), void (*invalid)(const char*)) {
    static bool pressed = false;
    static bool stood = false;   // the screen stood once: from then on the drill ticks, whatever the screen does
    static bool over = false;
    static uint64_t waitMs = 0;
    if (over) return;
    if (stood || (pressed && MS::Built() && MS::Seen().fill != 0)) {
        stood = true;
        tick();
        return;
    }
    auto fail = [&](const char* why) {
        over = true;
        invalid(why);
    };
    if (waitMs == 0) waitMs = ::GetTickCount64();
    const char* const failure = MS::BuildFailure();
    if (failure || ::GetTickCount64() - waitMs > kReadyBoundMs) {
        fail(failure ? failure : "timed out waiting for the main menu's Settings");
        return;
    }
    if (pressed) return;
    void* const menu = ue_wrap::ui_menu::GamemodeMenu();
    if (!menu || ue_wrap::ui_menu::IsPauseInstance(menu)) return;
    void* const settings = ui::native_screen::DonorField(menu, L"umg_settings");
    if (!settings) return;
    const char* dead = "";
    const MS::WatchState w = MS::Watches(&dead);
    if (w == MS::WatchState::Pending) return;
    if (w == MS::WatchState::Dead) {
        char why[160];
        std::snprintf(why, sizeof(why), "the watch on %s is dead", dead);
        fail(why);
        return;
    }
    if (ue_wrap::field_io::ArrayPropertyNum(settings, L"sliders") <= 0) return;
    pressed = true;
    if (!MS::PressSettings(menu)) fail("the main menu's Settings button event was refused");
}

}  // namespace

CF::Stored Take() {
    g_found = CH::Read();
    g_path = FilePath();
    std::error_code ec;
    g_had = !g_path.empty() && fs::is_regular_file(g_path, ec);
    g_bytes.clear();
    if (g_had) {
        std::ifstream in(g_path, std::ios::binary);
        g_bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    g_rows = MS::Snapshot();
    g_taken = true;
    return g_found;
}

void PutBack() {
    if (!g_taken) return;
    g_taken = false;
    MS::DevChatWriteOff(false);
    MS::Restore(g_rows);   // the game's Reset sends the install's rows to their defaults
    CH::Write(g_found);    // the running session's table too
    if (g_path.empty()) g_path = FilePath();   // the drill's write made the folder
    if (g_path.empty()) return;
    std::error_code ec;
    if (g_had) {
        std::ofstream out(g_path, std::ios::binary | std::ios::trunc);
        out.write(g_bytes.data(), static_cast<std::streamsize>(g_bytes.size()));
        if (!out) UE_LOGE("%s: chat: the server's chat.json could not be put back", kTag);
    } else {
        fs::remove(g_path, ec);
    }
}

void Drive(void (*tick)(), void (*invalid)(const char* why)) {
    static const bool host = coop::config::ResolveEnum(coop::config_registry::rows::net_role) == "host";
    if (!host) {
        MenuTick(tick, invalid);
        return;
    }
    g_inWorld = true;
    pause::OnFrameTail(tick);
}

void* Menu() { return g_inWorld ? ue_wrap::ui_menu::PauseMenu() : ue_wrap::ui_menu::GamemodeMenu(); }

}  // namespace coop::dev::mod_settings_drill::detail::chat
