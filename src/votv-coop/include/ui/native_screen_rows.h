// ui/native_screen_rows.h -- the Settings shape's rows for our native windows (docs/votv-ui-style.md, Metrics, Settings): a
// framed section, and in it flat 32 px rows, each an orange label on the left and its control right-aligned, a 2 px divider
// between rows. The controls are the ones the game's settings rows have, built from parts the kit already has: a text field
// (ui/native_text_field, put into the row's `controls`), a dropdown that flips between its answers when clicked (the game's
// combo takes the same cell and look: a small light box, the answer in dark text and a down arrow; ours has two answers and
// no list), and a check button wearing the game's own checkbox pictures, loaded by path and never drawn by us. Game thread
// only.

#pragma once

#include <cstdint>

namespace ui::native_screen_rows {

inline constexpr float kRowPx = 32.f;          // a setting row's height
inline constexpr float kDividerPx = 2.f;       // the line between two rows
inline constexpr float kComboW = 125.f;        // a dropdown's width: the game's combo (docs/votv-ui-style.md, Settings); holds "Open port"
inline constexpr float kComboH = 24.f;         // a dropdown's height: a compact box inside the 32 px row
inline constexpr float kCheckPx = 32.f;        // a check button, square

// A titled framed section in `parent`, a VerticalBox: the column its rows go into. Null (logged by the kit) when a widget
// did not spawn.
void* BuildSection(void* parent, const wchar_t* title);

// One row in `section`: the label at the left, then `controls`, a HorizontalBox at the right edge where the control goes. The
// divider under the row is built with it. False when a widget did not spawn.
struct Row {
    void* label    = nullptr;
    void* controls = nullptr;
};
bool BuildRow(void* section, const wchar_t* label, Row& out);

// A dropdown in `row`: a flat button around a small light box that shows its current answer (`text`) with a down arrow at its
// right, and flips between its answers when clicked. The caller binds its click and sets the new text on each flip
// (SetValueText). Null when a widget did not spawn.
void* BuildValueButton(const Row& row, const wchar_t* text);
void SetValueText(void* valueButton, const wchar_t* text);

// A check button in `row`: a flat button around an image. `outImage` is what SetCheck paints. Null when a widget did not spawn.
void* BuildCheckButton(const Row& row, void** outImage);

// Paints the check button's image as ticked or not: the game's ui_checkbox_check or ui_checkbox_uncheck. When the game's
// pictures cannot be loaded the box is a flat amber square when ticked and a dark one when not.
void SetCheck(void* image, bool on);

}  // namespace ui::native_screen_rows
