// ui/mod_settings/mod_settings_content.h -- what the Custom content section's acts do (content_forget and content_clear in
// mod_settings_rows.inc). A private header of ui/mod_settings (src tree). Game thread.

#pragma once

namespace ui::mod_settings::detail::content {

// A dialog over the screen that asks before the remembered servers are forgotten; with none remembered it says so.
void AskForget();

// A dialog that says how much is kept of what servers sent and of the model catalog, and asks before it is deleted; with
// nothing kept, or with no file able to be kept, it says so. It opens once the catalog's files are counted.
void AskClear();

}  // namespace ui::mod_settings::detail::content
