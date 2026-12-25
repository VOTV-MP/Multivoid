// ui/chat/chat_lines.h -- the chat's lines in the game's own widgets: the live lines over the world, and while the chat is
// open the history above them in a scroll box that is wheeled and paged back. One surface that takes no input of its own.
// GAME THREAD only.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace ui::chat_lines {

// The lines brought up to the store, the history built a little at a time, the reveal and the text effects run. Called
// every tick; it returns at once while nothing is open, moving or waiting.
void Tick();

// The width the chat's lines take, in Slate units, which the typing bar takes too, and the height of the open history,
// whose top the bar's tabs stand on. False without a viewport.
bool Measure(float& width, float& openHeight);

// The history shows and can be scrolled. False shuts it and follows the newest line again.
void SetOpen(bool open);

// One view's height less a row: -1 back to older lines, +1 toward the newest. Nothing while shut.
void Page(int direction);

// The game window's size changed: the screen's size is read again on the next ticks.
void OnViewportResized();

// The mod's language changed (coop/language): the strip that says new messages are below is built again. The lines said stay
// as they were said.
void OnLanguageChanged();

// The most animated characters one effect step of the lines has written, since the process started. For a drill.
unsigned EffectPeak();

// Dev (the chat drill's native arm): one built row, and what the surface shows now. Game thread.
struct DrillRow {
    uint64_t key = 0;
    void*    box = nullptr;
    float    alpha = 0.f;       // as last written; negative before the first
    float    height = 0.f;      // Slate units
    std::string tag;            // its channel's name as built, empty for none
};
struct DrillView {
    void* root = nullptr;
    void* cap = nullptr;          // the box right around the scroll box, for a pointer: a scroll box does not say it is hovered
    void* history = nullptr;    // the box the built history stands in
    void* more = nullptr;       // "new messages below"
    bool  pinned = false;
    float offset = 0.f;         // while pinned
    bool  rebuilding = false;
    int   builtPeak = 0;        // the most history rows built in one tick, since the process started or the last reset
};
DrillView ReadForDrill(bool resetPeak = false);
void RowsForDrill(std::vector<DrillRow>& history, std::vector<DrillRow>& live);

}  // namespace ui::chat_lines
