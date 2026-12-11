// ui/status_label.h -- a state said in a word, with its colour as the second carrier.
//
// A pane that shows a state (an event that fired, a rule that is locked) draws the WORD through here,
// never a bracketed tag and never a colour on its own: the word is what a player who cannot tell the
// colours apart, or a screen reader's text, gets. The colour comes from ui/palette.h by the status.

#pragma once

#include <cstdint>

namespace ui::status_label {

// Ok: done and well. Warn: waiting on the player, or to be careful with. Quiet: a plain fact, drawn
// muted. Danger: it can break something. Locked: the player may not change it. Dev: a developer tool, shown
// only with the dev keys on.
enum class Status : uint8_t { Ok, Warn, Quiet, Danger, Locked, Dev };

// Draw `translatedWord` at the cursor in the status's colour, on the current line. Render thread,
// inside a frame.
void StatusLabel(Status status, const char* translatedWord);

}  // namespace ui::status_label
