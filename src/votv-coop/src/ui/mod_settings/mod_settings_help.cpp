// ui/mod_settings/mod_settings_help.cpp -- see mod_settings_help.h.

#include "mod_settings_help.h"

#include "coop/config/config.h"
#include "coop/mod_environment/mod_environment.h"
#include "coop/text/utf8_codec.h"
#include "ue_wrap/core/log.h"
#include "ui/bug_report_window.h"
#include "ui/open_in_windows.h"

namespace ui::mod_settings::detail::help {

void OpenReport() { ui::bug_report_window::Open(); }

void OpenSettingsFolder() {
    const std::wstring ini = coop::config::SettingsFilePath();
    if (ini.empty()) {
        UE_LOGW("mod-settings: there is no data folder, so no settings file to show");
        return;
    }
    ui::open_in_windows::ShowInFolder(ini);
}

bool ReadOtherMods(std::wstring& value, std::wstring& description) {
    const auto& others = coop::mod_environment::Others();
    if (others.empty()) return false;
    value = std::to_wstring(others.size());
    std::string list;
    for (const coop::mod_environment::OtherMod& m : others) {
        if (!list.empty()) list += ", ";
        list += coop::mod_environment::NameAndVersion(m);
    }
    description = coop::text::FromUtf8Lossy(list.c_str()) + L"\n" + description;
    return true;
}

}  // namespace ui::mod_settings::detail::help
