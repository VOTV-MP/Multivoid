// ue_wrap/engine/widget_click.h -- a UButton's click arrives as a call we catch, not a state we poll.
//
// A UButton's OnClicked is a dynamic multicast delegate: an array of (object, function name) entries the engine
// walks, through ProcessEvent, when Slate completes a press and release on the button. BindClicked appends one entry
// that names the button itself and `Widget.ForceLayoutPrepass`, a function the game never dispatches (no caller in
// our source, no ForceLayoutPrepass call anywhere in the game's Blueprint corpus, and the probe runs counted foreign
// calls of it at 0). One game_thread interceptor on that function finds `self` in the table of our bound buttons,
// calls the button's callback and cancels the dispatch; any other widget's call passes untouched. A foreign call
// costs a scan of at most kMaxBound pointers, and the function is silent.
//
// The entry sits in an ENGINE-allocated array (the engine frees it with the widget), grown the way
// save_record::ReplaceArray grows any engine TArray. Engine-wrapper layer (principle 7): no gameplay, no coop state.
// Game thread only.

#pragma once

namespace ue_wrap::widget_click {

// The most buttons bound at once; a full table refuses the next bind with one error line.
inline constexpr int kMaxBound = 32;

// Binds `button`'s OnClicked to the catcher and records `onClicked` as its callback, called on the game thread inside
// the click's dispatch. Registers the interceptor on the first bind. A button already bound is left as it is (true).
// False, with the reason logged, when the class, the property, the function, its name or the interceptor did not
// resolve, the table is full of live buttons, or the engine array could not be grown; nothing is bound then.
bool BindClicked(void* button, void (*onClicked)(void* button));

// Drops `button` from the table. The engine's array keeps its entry, which is harmless: the call is no longer caught,
// so the real ForceLayoutPrepass runs once on a click, a layout prepass that changes nothing.
void UnbindClicked(void* button);

}  // namespace ue_wrap::widget_click
