// ui/native_text_field.h -- a text field for the native screens: the game's own EditableTextBox, or its
// MultiLineEditableTextBox for a text of several lines. The engine edits the box (caret, selection, Ctrl+V, the password
// mask, IME); it takes keys once it holds user focus, and a click focuses it. The look is the game's settings box
// (`textbox_search` of ui_settings_C), resolved once; when it is not found one error is logged and the default is kept.
//
// The owner hears an EVENT, not a latch to poll: the box's OnTextCommitted is caught as a call (ue_wrap/engine/widget_click)
// and, by its commit method, becomes the submit callback (Enter) or an Escape taken. Escape in a focused box ONLY leaves the
// box: the text is kept, and the field records the id of that press (ui/native_keys), so the screen that reads the same
// press's release (TookEscapePress) skips it and stays open. A commit that only moves focus (a click elsewhere, Tab) becomes
// the focus-moved callback, and one that follows our own Blur is neither that nor an Escape. The submit callback runs on the
// game thread outside the delegate's dispatch, so a screen that closes and releases its field never frees a widget whose
// delegate is still being broadcast. A box of several lines writes a new line with Enter and submits nothing; a modal
// surface that holds one lets Enter through while the box has the keyboard (Callbacks::enterPasses). A field may take digits
// only, held to bounds (SetDigits).
// A field outlives its box when the box's tree dies with a menu. Every engine call on such a field is refused here, so a
// caller does not have to know: it reads not focused, empty text, number 0 and a null Box, and nothing is written.
// Game thread only.

#pragma once

#include "ue_wrap/core/types.h"

#include <cstdint>
#include <string>

namespace ui::native_text_field {

// An opaque handle. Owned by the screen that created it; released with that screen.
struct Field;

// Build a styled box of `widthPx` into `parent` and return it. `hint` is the placeholder drawn while the box is empty.
// `maxLen` bounds the text in code points (over the cap, the box's text is cut back to it). `password` masks what is
// typed. Null, with nothing left in `parent`, when the widget kit fails to build, a password box cannot be masked, or
// the box's events cannot be bound: never a half-built field. `foreground`, when given, replaces the style's foreground
// colour, which the typed text and the hint are both drawn from. `selectAllOnFocus`: a click, Tab or Focus selects the
// whole text, so the next character replaces it; a field that is focused again mid-line passes false.
Field* Create(void* parent, const wchar_t* hint, int32_t maxLen, float widthPx, bool password = false,
              const ue_wrap::FLinearColor* foreground = nullptr, bool selectAllOnFocus = true);

// A box of several lines, `widthPx` by `heightPx`, in the game's text box look: its text wraps and scrolls, Enter
// writes a new line, and SetOnSubmit is refused. `hint`, `maxLen` and the rest are as Create's. Null as Create's.
Field* CreateMultiLine(void* parent, const wchar_t* hint, int32_t maxLen, float widthPx, float heightPx);

// Drops the handle without touching the engine: the delegate entries leave our table, the row leaves the registry, the
// handle is freed. For a tree that died with its menu instance, where a reflection call would dispatch into a freed
// object (and, if its object-array slot was reused, into an unrelated one).
void Release(Field* f);

// The callback of a commit by Enter (submit): `cb(ctx)`, on the game thread, outside the delegate's dispatch. One per
// field; null clears. A callback posted before the field was released does not run.
using Callback = void (*)(void* ctx);
void SetOnSubmit(Field* f, Callback cb, void* ctx);

// The callback of a commit that is neither Enter nor the Escape's clear: the focus left the box for something else (a click
// elsewhere, Tab). `cb(ctx)`, on the game thread, outside the delegate's dispatch, as the submit's. One per field; null
// clears.
void SetOnFocusMoved(Field* f, Callback cb, void* ctx);

// The callback of every change of the text: `cb(ctx)`, a plain call on the game thread from the box's own OnTextChanged,
// after the length cap has cut the text back. It runs inside the delegate's dispatch, so it reads Text() and never
// releases a field. A change made by SetText is heard too once the box is on screen, not before. One per field; null clears.
void SetOnChange(Field* f, Callback cb, void* ctx);

// Makes the field a number field: a character that is not 0 to 9 is taken back out as soon as the box holds it, and when
// the keyboard leaves the box, or Enter submits it, the box's number is held to [min, max], an empty box to min. 0 <= min
// <= max; the field's `maxLen` has to hold the digits of max. What the box holds already is left until its next change.
void SetDigits(Field* f, int32_t min, int32_t max);

// A number field's value held to its bounds, whatever the box holds this moment: a reader whose click did not take the
// keyboard from the box gets no number outside them. 0 for a field that is not a number field.
int32_t Number(const Field* f);

// Whether a field took the Escape press `pressId` (ui/native_keys): it was focused when that press arrived, left the box
// and kept its text. The screen reading that press's release skips it. Any field, living or released. Not a box of
// several lines: it does not commit on Escape, and the modal surface that holds it hears the key (native_surface).
bool TookEscapePress(uint32_t pressId);

// The keyboard focus, the engine's own: Focus is SetUserFocus on the box, Focused is HasKeyboardFocus, Blur gives the
// focus to the game viewport (and only when the box holds it, so a Blur of a field that does not hold it takes the
// focus from nobody).
void Focus(Field* f);
void Blur(Field* f);
bool Focused(const Field* f);
// Whether any field holds the keyboard. A reader of keys asks it where it would act on one, so that what is typed into a
// box is not also a command.
bool AnyFocused();
// Blurs the living field that holds the keyboard; false when none does. For a modal window: the surface hands it
// Escape, so a box of its own never sees the key, and the window leaves the box first and closes on the next press.
bool LeaveFocused();

// The widget a caller attaches or aims a pointer at (a drill's click), or null: the outermost one, the box's SizeBox.
void* Box(const Field* f);

// The content. `Text` is UTF-8 (the wire and the ini both take UTF-8; the widget layer converts once, on write). A box of
// several lines keeps its line breaks, each one '\n'.
const std::string& Text(const Field* f);
void SetText(Field* f, const std::string& utf8);

// The placeholder drawn while the box is empty, when what it says is not known at Create.
void SetHint(Field* f, const std::string& utf8);

}  // namespace ui::native_text_field
