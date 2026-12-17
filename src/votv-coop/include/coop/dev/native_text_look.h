// coop/dev/native_text_look.h -- WHAT DOES A REAL TEXT BOX LOOK LIKE IN OUR SCREEN, AND WHAT IS ITS STYLE MADE OF?
//
// The measure behind replacing the hand-built text field with a UEditableTextBox. An unstyled box draws the
// engine's default style; the game's own boxes carry the game's look in their Blueprint defaults. The style
// (`WidgetStyle`, an FEditableTextBoxStyle) holds brushes and a font that each carry an unreflected shared pointer,
// so it cannot be copied whole: the arm names the style's members by reflection and writes a box's style member by
// member from a game box.
//
// One pass, then it latches. It logs the style struct's members (offset, size, type) and the nested structs they
// are made of, lists every live text box that is not ours with the Blueprint widget that owns it, adds three
// fields to the browser's panel (an unstyled box, a box styled from the first game box, our hand-built field),
// says `rig: SHOT-READY native_text_look`, holds them 20 s for a screenshot, removes them, and says
// `rig: VERDICT native_text_look PASS|INVALID`. The hold is for the camera and judges nothing.
//
// DEV-ONLY, and it WRITES: it adds widgets to the live panel. Reached through `native_text_probe=look`.

#pragma once

namespace coop::dev::native_text_look {

// Called once per native-browser tick by native_text_probe with the browser's own content panel. `panel` may be
// null (the screen is not built yet): the arm waits. A panel that changes while the fields are up ends the run
// INVALID.
void Tick(void* panel);

}  // namespace coop::dev::native_text_look
