// ui/mod_settings/mod_settings_page.h -- our page of Settings as the builder sees it: a list of our own beside the game's and the
// button that swaps them. What a player or a drill asks of the page is in ui/mod_settings/mod_settings.h. A private header of
// ui/mod_settings (src tree). Game thread.

#pragma once

#include <string>

namespace ui::mod_settings::detail::page {

// Our scroll box, spawned beside the game's in its canvas, looking and placed as it, and hidden; it is the section's `scroll`.
// Null, with why, when it could not be made.
void* MakeList(void* settings, const char** why);

// The page button at the end of the screen's button row, the row widened by it. Called once the sections stand. `shown` runs
// each time our page comes up.
bool AddButton(void* settings, void (*shown)(), const char** why);

// The button and our list taken off again, the row's width and the game's list as they were found.
void Remove();

// The button's word for the page shown, in the language in use.
void Relabel();

// The description at the screen's foot, written through the screen's own function; an empty text leaves the game's sentence
// about hovering a setting.
void Describe(const std::string& text);

}  // namespace ui::mod_settings::detail::page
