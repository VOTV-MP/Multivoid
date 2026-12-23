// ui/host_tools/host_tools_rows.h -- the one row the tabs' panes are made of: a title, a dim note and an optional "(?)" at
// the left, the controls at the right, a thin rule under it; and the small button and the check box that stand in one.
// Game thread only.

#pragma once

#include <string>

namespace ui::host_tools::row_kit {

struct Row {
    void* box = nullptr;       // the row and its rule: collapsing it takes the row out
    void* title = nullptr;     // its title
    void* note = nullptr;      // the dim text after the title, empty at first
    void* controls = nullptr;  // the HorizontalBox the controls go into
};

struct Check {
    void* button = nullptr;  // the square, a button without a face of its own
    void* face = nullptr;    // the image inside its ring
};

// A row at the end of `column`, a VerticalBox. `help` empty: no "(?)".
bool Add(void* column, const std::string& title, const std::string& help, Row& out);

// A line of text of the rows' size and face in `hbox`, `dim` for a note.
void* Text(void* hbox, const std::string& utf8, bool dim);

void SetText(void* textBlock, const std::string& utf8);
void SetShown(void* widget, bool shown);

// A row's note for a tool the host grants: empty while `allowed`, else the line saying the host has not allowed it.
void SetAllowed(void* note, bool allowed);

// The game's button in a HorizontalBox, at least 96 wide and 30 high, `gapPx` from what stands before it, taking no keyboard
// focus. Null when it did not spawn.
void* AddButton(void* hbox, void* buttonDonor, const std::string& label, float gapPx = 0.f);
void SetButtonLabel(void* button, const std::string& utf8);

// A 24 by 24 square in `hbox`, orange when on and black when off.
bool AddCheck(void* hbox, Check& out);
void PaintCheck(const Check& check, bool on);

// A thin rule across `column`.
void Rule(void* column);

}  // namespace ui::host_tools::row_kit
