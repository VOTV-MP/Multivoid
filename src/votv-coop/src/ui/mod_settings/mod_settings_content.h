// ui/mod_settings/mod_settings_content.h -- what the Custom content section's act does (content_forget in
// mod_settings_rows.inc). A private header of ui/mod_settings (src tree). Game thread.

#pragma once

namespace ui::mod_settings::detail::content {

// A dialog over the screen that asks before the remembered servers are forgotten; with none remembered it says so.
void AskForget();

}  // namespace ui::mod_settings::detail::content
