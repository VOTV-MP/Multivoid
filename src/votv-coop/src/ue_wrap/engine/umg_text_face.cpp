// ue_wrap/engine/umg_text_face.cpp -- a text block's styling: its face (the menu font, the HUD's terminal font) and its drop shadow;
// see ue_wrap/engine/umg_build.h.

#include "ue_wrap/engine/umg_build.h"

#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/font_fallback.h"

#include <cstring>

namespace ue_wrap::umg {

namespace P = profile;
namespace R = reflection;

void* FaceFont(FontFace face) {
    if (face != FontFace::Terminal) return nullptr;
    // The HUD's font is resident only while the HUD is: the main menu has none. A font held here is revalidated by its slot
    // serial, so one the collector took is found or loaded again. A load that failed with the loader there is latched, since the
    // load is a package read; with no loader the next build asks again (the callers build, they do not run per frame).
    static CachedObjRef sFont;
    static bool sFailed = false;
    if (void* const live = sFont.Get()) return live;
    if (sFailed) return nullptr;
    void* font = R::FindObject(P::name::TerminalFontName, P::name::FontClassName);
    if (!font && !asset_load::Available()) return nullptr;
    if (!font) font = asset_load::LoadObjectByPath(P::name::TerminalFontPath);
    if (!font) {
        sFailed = true;
        UE_LOGW("umg: font '%ls' is not loaded and did not load by path -- terminal-face text uses the UI font",
                P::name::TerminalFontName);
        return nullptr;
    }
    sFont.Set(font);
    return font;
}

bool SetTextShadow(void* textBlock, float dx, float dy, const FLinearColor& colour) {
    if (!textBlock) return false;
    static void* const sOffset = [] {
        void* const c = R::FindClass(P::name::TextBlockClass);
        return c ? R::FindFunction(c, L"SetShadowOffset") : nullptr;
    }();
    static void* const sColour = [] {
        void* const c = R::FindClass(P::name::TextBlockClass);
        return c ? R::FindFunction(c, L"SetShadowColorAndOpacity") : nullptr;
    }();
    if (!sOffset || !sColour) return false;
    ParamFrame offset(sOffset);
    ParamFrame shade(sColour);
    if (!offset.Set(L"InShadowOffset", FVector2D{dx, dy}) || !shade.Set(L"InShadowColorAndOpacity", colour)) return false;
    return Call(textBlock, offset) && Call(textBlock, shade);
}

bool TextColour(void* textBlock, FLinearColor& out) {
    static const int32_t at = [] {
        void* const c = R::FindClass(P::name::TextBlockClass);
        return c ? R::FindPropertyOffset(c, L"ColorAndOpacity") : -1;
    }();
    if (!textBlock || at < 0) return false;
    // An FSlateColor begins with its specified colour.
    std::memcpy(&out, static_cast<const uint8_t*>(textBlock) + at, sizeof(out));
    return true;
}

bool StyleTextBlock(void* textBlock, int32_t fontSize, const FLinearColor& color,
                    uint8_t justify, FontFace face) {
    if (!textBlock) return false;
    void* const faceFont = FaceFont(face);
    // A bounded retry, neither a plain null check nor a hard once-latch: a font is an asset,
    // absent on one call and present on a later one, so the negative cannot be latched forever,
    // but the object find is an uncached walk of the whole object array rendering every name, and
    // this runs several times per row, so an unbounded retry on a long list is hundreds of full
    // walks in a frame. The attempts span several frames of widget building, long enough for a
    // late-loading font and short enough to be free, then it says so once.
    static CachedObjRef sFont;
    static int   sFontTries = 0;
    if (!faceFont && !sFont.Alive() && sFontTries < 16) {
        sFont.Set(R::FindObject(P::name::MenuFontName, P::name::FontClassName));
        if (sFont.Alive()) sFontTries = 0;   // one the collector takes later is looked for afresh
        else if (++sFontTries == 16)
            UE_LOGW("umg: font '%ls' not found after %d attempts -- text blocks keep whatever "
                    "face they already carry, and this stops looking (the lookup is a full "
                    "object-array walk and runs 5x per row)",
                    P::name::MenuFontName, sFontTries);
    }
    auto* d = reinterpret_cast<uint8_t*>(textBlock);
    auto* font = d + P::off::UTextBlock_Font;
    // The menu font is loaded whenever the menu is up; if it is not, the block keeps the font it
    // has (a wrong font is a visible defect, a default one a silent one). Whichever font the
    // block carries then gets the system's faces behind it.
    if (faceFont) *reinterpret_cast<void**>(font) = faceFont;
    else if (void* const menuFont = sFont.Get()) *reinterpret_cast<void**>(font) = menuFont;
    ue_wrap::font_fallback::WrapFontInfo(font);
    *reinterpret_cast<int32_t*>(font + P::off::FSlateFontInfo_Size) = fontSize;
    *reinterpret_cast<int32_t*>(font + P::off::FSlateFontInfo_OutlineSettings +
                                P::off::FFontOutlineSettings_OutlineSize) = 0;
    *reinterpret_cast<FLinearColor*>(d + P::off::UTextBlock_ColorAndOpacity) = color;
    *(d + P::off::UTextBlock_ColorAndOpacity + P::off::FSlateColor_ColorUseRule) = 0;
    *(d + P::off::UTextLayoutWidget_Justification) = justify;
    *reinterpret_cast<FVector2D*>(d + P::off::UTextBlock_ShadowOffset) =
        FVector2D{0.f, 0.f};
    *reinterpret_cast<FLinearColor*>(d + P::off::UTextBlock_ShadowColorAndOpacity) =
        FLinearColor{0.f, 0.f, 0.f, 0.f};
    return true;
}

}  // namespace ue_wrap::umg
