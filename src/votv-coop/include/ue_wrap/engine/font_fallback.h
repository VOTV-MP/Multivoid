// ue_wrap/engine/font_fallback.h -- a native font that falls back to the system's own faces.
//
// The game's menu font, font_ui, draws no Arabic, Hebrew, Thai, Devanagari or pictographs, only some of the Greek, and
// lacks many Latin and Cyrillic letters too (Polish, Turkish, Ukrainian): they come out as boxes. Slate 4.27 draws a
// character from the first sub-typeface of the composite font whose ranges hold it, and a sub-typeface's face may be a
// Windows font file named by path (FFontData::FontFilename, loaded Stream), with no UFontFace asset behind it.
// WithSystemFallback builds a UFont at run time with the base font's own faces and one sub-typeface per script over the
// Windows faces that carry it. A text block given that font draws the base font's glyphs as before outside the ranges the
// system faces cover, and the system face's inside them. CJK, Hangul and Kana are in no range; the Latin, Cyrillic,
// Armenian and Georgian ranges go in over font_ui alone and hold only letters it lacks. Emoji draw monochrome (a Slate fact).
//
// The write is by reflected layout: every offset and size is read from reflection once and the whole feature refuses when
// one differs from the engine's header dump. Engine-wrapper layer (principle 7): no gameplay, no coop state.

#pragma once

namespace ue_wrap::font_fallback {

// The run-time UFont for `baseFont` (a UFont the game loaded): its default, fallback and sub-typefaces, then the system's
// faces, its outer the GameInstance. Built once per base font and rooted while the base lives; the same font is returned for
// the same base afterwards, and for a font this call made. Null, so the caller keeps the base font, when `baseFont` is null,
// is no UFont of FontCacheType Runtime with a default typeface, or did not build (each refusal said and cached once); null
// without a cache entry while there is no GameInstance or the spawn failed. Game thread only (it spawns an object and writes
// engine arrays).
void* WithSystemFallback(void* baseFont);

// `fontInfo` is the address of an FSlateFontInfo (a text block's Font, a text box style's Font): its FontObject member is
// replaced by WithSystemFallback of itself when that is non-null. False, with the info untouched, for a null address, a null
// FontObject or a font that did not build. Game thread only.
bool WrapFontInfo(void* fontInfo);

}  // namespace ue_wrap::font_fallback
