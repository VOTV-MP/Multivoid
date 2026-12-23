// ue_wrap/engine/font_letters.h -- the letters the game's fonts lack, written into the game's own font objects.
//
// The game's fonts draw many letters as boxes (Polish, Turkish, Ukrainian, Greek, Arabic and more). Slate 4.27 draws a
// character from the first sub-typeface of the composite font whose ranges hold it, and a sub-typeface's face may be a
// Windows font file named by path (FFontData::FontFilename, loaded Stream), with no UFontFace asset behind it. Each font
// that font_letters_table.inc names gets one sub-typeface per script group over such a file, written into the UFont the
// game itself loaded, so every text in that font, the game's own included, draws them. CJK, Hangul and Kana are in no
// range. Emoji draw monochrome (a Slate fact).
//
// The arrays are allocated by the engine's allocator and belong to the font from then on: the engine frees them with it,
// and nothing of ours touches them again. One write per font object. The layout written is checked against reflection
// first, and a mismatch writes nothing. Engine-wrapper layer (principle 7): no gameplay, no coop state. Game thread only.

#pragma once

namespace ue_wrap::font_letters {

// Every pump tick. Until the object index is seeded and UFont is loaded: nothing but that question. Then once: a birth
// listener and the fonts already loaded. After that an empty-list check, unless a font waits to be written.
void Tick();

// A font object named `name` (one of the table's) has been written at least once in this process. For the probe.
bool Written(const wchar_t* name);

}  // namespace ue_wrap::font_letters
