// ui/chat/chat_lines.h -- the chat's lines in the game's own widgets: the live lines over the world, and while the chat is
// open the history above them in a scroll box that is wheeled and paged back. One surface that takes no input of its own.
// GAME THREAD only.

#pragma once

namespace ui::chat_lines {

// The lines brought up to the store, the history built a little at a time, the reveal and the text effects run. Called
// every tick; it returns at once while nothing is open, moving or waiting.
void Tick();

// The width the chat's lines take, in Slate units, which the typing bar takes too. False without a viewport.
bool MeasureWidth(float& out);

// The history shows and can be scrolled. False shuts it and follows the newest line again.
void SetOpen(bool open);

// One view's height less a row: -1 back to older lines, +1 toward the newest. Nothing while shut.
void Page(int direction);

// The game window's size changed: the screen's size is read again on the next ticks.
void OnViewportResized();

// The lines' surface is held. For a drill that counts the held surfaces: this one comes and goes with the store.
bool Held();

// The most animated characters one effect step of the lines has written, since the process started. For a drill.
unsigned EffectPeak();

}  // namespace ui::chat_lines
