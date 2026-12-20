// ui/mod_settings/mod_settings_nameplates.h -- what the Nameplates section adds to the settings table: the gate that opens the
// Custom rows only while the style is Custom, the Copy to Custom row, and the preview plate. A private header of ui/mod_settings
// (src tree). Game thread.

#pragma once

#include "mod_settings_detail.h"

#include <cstddef>

namespace ui::mod_settings::detail::nameplates {

// Row `index` was just made: the style row is followed by the Copy to Custom row. False, with why, when that row could not be made.
bool AfterRow(size_t index, void* settings, void* body, const char** why);
// Section `section` is filled: the Nameplates section ends with the preview. False, with why, when it could not be made.
bool EndSection(int section, void* settings, void* body, const char** why);

// The gate: row `index` is a Custom row that is closed (the staged style is not Custom), so a change of its widget stages nothing.
// True too while the gate itself fills the widgets.
bool Closed(size_t index);
// A row of the section was staged (its widget changed): the gate follows a style change, and the preview follows any change.
void OnStaged(size_t index);
// Every row's widget was set from the config (or the stage was dropped): the gate and the preview follow.
void OnFilled();
// The sections were dropped: the held widgets are given up.
void OnUnmade();

// The section's hooks go into the shared layer's table (mod_settings_part.h), once, from the module on top at its install.
void Register();

// The Copy to Custom press: the shown style's rows are staged into the Custom rows and Custom into the style row.
void Copy();

}  // namespace ui::mod_settings::detail::nameplates
