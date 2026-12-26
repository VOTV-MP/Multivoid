// ui/native_screen_rows.h -- the Settings shape's rows for our native windows (docs/votv-ui-style.md, Metrics, Settings): a
// framed section, and in it flat 32 px rows, each an orange label on the left and its control right-aligned, a 2 px divider
// between rows. The controls are the ones the game's settings rows have, built from parts the kit already has: a text field
// (ui/native_text_field, put into the row's `controls`), a value button that flips between its answers when clicked (the game's
// combo's cell and light box, with no arrow, since it opens no list), a drop-down that looks like the game's own on its Start
// game screen, and a check button wearing the game's own checkbox pictures, loaded by path and never drawn by us. Game thread
// only.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace ui::native_screen_rows {

inline constexpr float kRowPx = 32.f;          // a setting row's height
inline constexpr float kDividerPx = 2.f;       // the line between two rows
inline constexpr float kComboW = 150.f;        // a value button's width
inline constexpr float kComboH = 24.f;         // a dropdown's height: a compact box inside the 32 px row
inline constexpr float kCheckPx = 32.f;        // a check button, square

// The game's divider, a kDividerPx line across `column`, a VerticalBox. Its box, null when a widget did not spawn.
void* AddDivider(void* column);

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

// A value button in `row`: a flat button around a small light box that shows its current answer (`text`) centred, and
// flips between its answers when clicked. The caller binds its click and sets the new text on each flip
// (SetValueText). `width` is for a row whose answers do not fit kComboW. Null when a widget did not spawn.
void* BuildValueButton(const Row& row, const wchar_t* text, float width = kComboW);
void SetValueText(void* valueButton, const wchar_t* text);
void* ValueTextBlock(void* valueButton);   // the text block holding the shown answer; null when there is none

// A drop-down in `row`: a UMG ComboBoxString `width` wide holding `labels`, the one at `selected` picked, styled as the game's
// cbox_sboxLevel. The caller binds its choice (ue_wrap/engine/widget_click, L"OnSelectionChanged"), which a SetSelected of
// ours raises too, and reads it with ComboChoice. Null when it did not spawn or take its options.
void* BuildCombo(const Row& row, const std::vector<std::wstring>& labels, int selected, float width);
int ComboChoice(void* combo);   // the picked option's index; -1 when none or unread
bool ComboOpen(void* combo);    // whether its list is down

// A check button in `row`: a flat button around an image, kCheckPx square. `outImage` is what SetCheck paints. Null when a widget
// did not spawn.
void* BuildCheckButton(const Row& row, void** outImage);

// Paints the check button's image as ticked or not: the game's ui_checkbox_check or ui_checkbox_uncheck. When the game's
// pictures cannot be loaded the box is a flat amber square when ticked and a dark one when not.
void SetCheck(void* image, bool on);

// [dev] Whether the image holds the game's ticked picture: what a drill reads of a check.
bool CheckShowsOn(void* image);

}  // namespace ui::native_screen_rows
