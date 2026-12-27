// ui/mod_settings/mod_settings_help.h -- what the Help section's rows do and read, and the act of the Settings file
// row under Mod files. A private header of ui/mod_settings (src tree). Game thread.

#pragma once

#include <string>

namespace ui::mod_settings::detail::help {

// The "Report a bug" window (ui/bug_report_window).
void OpenReport();
// Explorer at the mod's data folder, with multivoid.ini selected.
void OpenSettingsFolder();
// The other mods of this process (coop/mod_environment): `value` their count, and their names and versions put before
// `description`. False with none, and the row is hidden.
bool ReadOtherMods(std::wstring& value, std::wstring& description);

}  // namespace ui::mod_settings::detail::help
