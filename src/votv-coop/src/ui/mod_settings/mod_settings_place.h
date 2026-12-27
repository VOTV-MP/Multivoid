// ui/mod_settings/mod_settings_place.h -- the rows that say which folder the mod keeps a sort of its files in (MS_PLACE):
// the folder beside the button, the description's second part, and the button that opens ui/data_place_window.
// It knows neither the table nor the section, which both use it. Private to ui/mod_settings. Game thread.

#pragma once

#include <cstddef>
#include <string>

namespace ui::mod_settings::place {

// The folder's text beside a row's button: made, then, once it has the look of a value, attached to the row.
void* MakeValue(void* row);
bool AttachValue(size_t index, void* row, void* text);
// The text of the row at `index`; null when it is not built.
void* ValueOf(size_t index);

// The table's readers (a row's value, and what follows its description) and acts.
bool PersonalRead(std::wstring& value, std::wstring& about);
bool DownloadedRead(std::wstring& value, std::wstring& about);
void ChangePersonal();
void ChangeDownloaded();

}  // namespace ui::mod_settings::place
