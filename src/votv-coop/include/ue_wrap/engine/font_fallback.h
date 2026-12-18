// ue_wrap/engine/font_fallback.h -- a native font that falls back to the system's own faces.
//
// The game's fonts (font_ui, Roboto) draw Latin and Cyrillic and nothing else: Greek, Arabic, Hebrew, Thai, Devanagari and
// the pictographs come out as boxes. Slate 4.27 draws a character from the first sub-typeface of the composite font whose
// ranges hold it, and a sub-typeface's face may be a Windows font file named by path (FFontData::FontFilename, loaded
// Stream), with no UFontFace asset behind it. WithSystemFallback builds a UFont at run time with the base font's own faces
// and one sub-typeface per script over the Windows faces that carry it, so a text block given that font draws the
// base font's glyphs as before and the system's for the characters the base lacks. Emoji draw monochrome (a Slate fact).
//
// The write is by reflected layout: every offset and size is read from reflection once and the whole feature refuses when
// one differs from the engine's header dump. Engine-wrapper layer (principle 7): no gameplay, no coop state.

#pragma once

namespace ue_wrap::font_fallback {

// The run-time UFont for `baseFont` (a UFont the game loaded): its default, fallback and sub-typefaces, then the system's
// faces. Built once per base font per process and rooted; the same font is returned for the same base afterwards, and for
// a font this call made. Null when `baseFont` is null or the build failed (said once), so the caller keeps the base font.
// Game thread only (it spawns an object and writes engine arrays).
void* WithSystemFallback(void* baseFont);

// `fontInfo` is the address of an FSlateFontInfo (a text block's Font, a text box style's Font): its FontObject member is
// replaced by WithSystemFallback of itself when that is non-null. False, with the info untouched, for a null address, a null
// FontObject or a font that did not build. Game thread only.
bool WrapFontInfo(void* fontInfo);

}  // namespace ue_wrap::font_fallback
