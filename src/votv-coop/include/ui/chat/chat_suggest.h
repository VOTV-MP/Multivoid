// ui/chat/chat_suggest.h -- what the line being typed can continue with, in a panel under the field: after `/` the commands,
// sub-verbs, players and setting keys with a usage line, after `:` the emoji names. It holds the highlight and the Tab cycle
// and answers with the edit a candidate asks for; the field and its text are the caller's. A fixed pool of rows. GAME
// THREAD only.

#pragma once

#include <cstddef>
#include <optional>
#include <string>

namespace ui::chat_suggest {

// Replace `len` bytes of the line at `from` with `text`.
struct Edit {
    size_t from = 0, len = 0;
    std::string text;
};

// A click on the candidate `index` of the list.
using PickFn = void (*)(int index);

// The panel, collapsed, at the end of `parent` (a vertical box), with `tree` the outer of its widgets and `textPx` its text
// size. False, with nothing to show later, when a widget did not build.
bool Build(void* parent, void* tree, float width, float textPx, PickFn onPick);

// Drops the panel's widgets and every candidate. The widgets are the caller's tree's.
void Forget();

// The candidates of `line` up to the byte `caret`. Without a caret (it moved where the field does not say) nothing shows
// until the next call that has one.
void Refresh(const std::string& line, std::optional<size_t> caret);

// Whether the list is on screen.
bool Up();

// Ends a Tab cycle: the line was edited by hand, or a candidate's edit was not made.
void StopCycle();
bool Cycling();

// Up (-1) and Down (+1) in the list. False when there is no list to move in.
bool Move(int direction);

// What Tab, or a pick of candidate `index`, asks of the line; nullopt when there is no such candidate. A Tab's edit counts
// as made, the next Tab replacing it: a caller that does not make it calls StopCycle.
std::optional<Edit> Tab();
std::optional<Edit> Pick(int index);

}  // namespace ui::chat_suggest
