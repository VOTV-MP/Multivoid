// ui/chat/chat_bar_label.h -- the words left of the typing bar's field that say who will hear the line: a box of the bar's
// height with its own dark back, orange text, no pointer. It takes its width from the field, so the bar keeps the width it
// had. ui/chat/chat_bar says what it reads. GAME THREAD only.

#pragma once

#include "coop/comms/chat_channels.h"

#include <string>

namespace ui::chat_bar_label {

// The label, collapsed, at the end of `row` (the bar's horizontal box, before the field goes into it), `tree` the outer of
// its widgets. `barPx` is the bar's width, half of which the label may take; `fieldPx` the field's width while the label is
// collapsed, `gapPx` the room between the two; `textPx` the text size. False when a widget did not build.
bool Build(void* row, void* tree, float barPx, float fieldPx, float gapPx, float textPx);

// Drops the label's widgets, which are the bar's tree's.
void Forget();

// Says who hears a line written to `channel` (coop::chat_words::Hearers), or collapses for none, and narrows `fieldBox`
// (the field's SizeBox) by the width the label takes. Words wider than half the bar lose the end of the channel's name,
// never who hears; with nothing of the name left the label takes what it needs. Measured only when the words change,
// which needs the bar on the screen.
void Say(const coop::chat_channels::Channel* channel, void* fieldBox);

// Starts the blink, its lit half first, or stops it in the label's own orange.
void Blink(bool on);

// Turns the blink over, white and orange, when its half is up. Every tick while the bar is up.
void Tick();

// Dev: what it says, in full whatever had to be cut, empty while collapsed.
const std::string& Words();

}  // namespace ui::chat_bar_label
