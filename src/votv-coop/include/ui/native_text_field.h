// ui/native_text_field.h -- a text field for the native screens: the game's own EditableTextBox.
//
// The engine edits the box (caret, selection, Ctrl+V, the password mask, IME). It takes keys once it holds user focus,
// and a click focuses it as on any widget. The look is the game's settings box (`textbox_search` of ui_settings_C),
// resolved once per process; when it is not found one error is logged and the engine's default is kept.
//
// The owner hears an EVENT, not a latch to poll: the box's OnTextCommitted is caught as a call
// (ue_wrap/engine/widget_click) and, by its commit method, becomes the submit callback (Enter) or the escape callback
// (Escape). Escape in a focused box ONLY leaves the box: the text is kept, and the escape callback tells the owner
// that this press was taken, so its screen skips the physical Escape of that same press and stays open. A commit that
// only moves focus (a click elsewhere, Tab) is nothing, and one that follows our own Blur is not an Escape. The
// callback runs on the game thread outside the delegate's dispatch, so a screen that closes and releases its field
// never frees a widget whose delegate is still being broadcast. Game thread only.

#pragma once

#include <cstdint>
#include <string>

namespace ui::native_text_field {

// An opaque handle. Owned by the screen that created it; released with that screen.
struct Field;

// Build a styled box of `widthPx` into `parent` and return it. `hint` is the placeholder drawn while the box is empty.
// `maxLen` bounds the text in code points (over the cap, the box's text is cut back to it). `password` masks what is
// typed. Null if the widget kit fails to build.
Field* Create(void* parent, const wchar_t* hint, int32_t maxLen, float widthPx, bool password = false);

// Drops the handle without touching the engine: the delegate entries leave our table, the row leaves the registry, the
// handle is freed. For a tree that died with its menu instance, where a reflection call would dispatch into a freed
// object (and, if its object-array slot was reused, into an unrelated one).
void Release(Field* f);

// The callback of a commit by Enter (submit) or by Escape (escape): `cb(ctx)`, on the game thread, outside the
// delegate's dispatch. The escape callback means "this Escape press was taken by the field": the field has left focus
// and kept its text, and the owner skips that press's physical Escape. One each per field; null clears. A callback
// posted before the field was released does not run.
using Callback = void (*)(void* ctx);
void SetOnSubmit(Field* f, Callback cb, void* ctx);
void SetOnEscape(Field* f, Callback cb, void* ctx);

// The keyboard focus, the engine's own: Focus is SetUserFocus on the box, Focused is HasKeyboardFocus, Blur gives the
// focus to the game viewport (and only when the box holds it, so a Blur of a field that does not hold it takes the
// focus from nobody).
void Focus(Field* f);
void Blur(Field* f);
bool Focused(const Field* f);

// The widget a caller attaches or aims a pointer at (a drill's click), or null: the outermost one, the box's SizeBox.
void* Box(const Field* f);

// The content. `Text` is UTF-8 (the wire and the ini both take UTF-8; the widget layer converts once, on write).
const std::string& Text(const Field* f);
void SetText(Field* f, const std::string& utf8);

// Does any live field hold the keyboard? The server browser asks before it takes an Escape of its own.
bool AnyFocused();

}  // namespace ui::native_text_field
