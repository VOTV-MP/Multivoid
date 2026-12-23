// ue_wrap/engine/text_box_style.cpp -- see ue_wrap/engine/text_box_style.h.

#include "ue_wrap/engine/text_box_style.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/font_fallback.h"
#include "ue_wrap/engine/umg_build.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

namespace ue_wrap::text_box_style {
namespace {

namespace R = ue_wrap::reflection;
namespace U = ue_wrap::umg;
namespace P = ue_wrap::profile;

// The one brush at the start of the member being copied: CloneStyle zeroes its unreflected handle.
constexpr size_t kOneBrush[1] = {0};

// A member that is plain data or a bare object pointer: copied by its own size, which touches no shared pointer.
bool IsPlain(const std::wstring& cls) {
    static const wchar_t* const kPlain[] = {L"FloatProperty",  L"DoubleProperty", L"IntProperty",   L"Int64Property",
                                            L"UInt32Property", L"UInt16Property", L"Int16Property", L"Int8Property",
                                            L"ByteProperty",   L"EnumProperty",   L"BoolProperty",  L"NameProperty",
                                            L"ObjectProperty", L"ClassProperty"};
    for (const wchar_t* p : kPlain)
        if (cls == p) return true;
    return false;
}

// Every REFLECTED member of `st` from `src` to `dst` (both the struct's base). A brush goes through CloneStyle,
// which zeroes its unreflected handle; a nested struct is walked, so the font's own members are written one by one
// and the font's shared pointer is never read or written; anything that holds a refcount (text, string, array) is
// left as the box built it, and named.
void CopyMembers(void* st, uint8_t* dst, uint8_t* src, int depth, bool inFont, CopyStats& c) {
    for (const R::StructFieldInfo& f : R::EnumerateStructFields(st)) {
        int32_t off = -1;
        std::wstring cls;
        R::PropertyOffsetAndClass(st, f.name.c_str(), off, cls);
        const size_t at = static_cast<size_t>(f.offset);
        if (cls == L"StructProperty") {
            void* inner = R::PropertyInnerStruct(st, f.name.c_str());
            const std::wstring in = inner ? R::ToString(R::NameOf(inner)) : std::wstring();
            if (in == L"SlateBrush" && static_cast<size_t>(f.size) == P::off::FSlateBrush_Size) {
                U::CloneStyle(dst, at, src, at, P::off::FSlateBrush_Size, kOneBrush, 1);
                ++c.brushes;
            } else if (inner && depth < kStructDepth) {
                ++c.nested;
                CopyMembers(inner, dst + at, src + at, depth + 1, inFont || in == L"SlateFontInfo", c);
            } else {
                c.skipped += std::string(" ") + std::to_string(f.offset) + "(struct)";
            }
        } else if (IsPlain(cls) && f.size > 0) {
            std::memcpy(dst + at, src + at, static_cast<size_t>(f.size));
            // The font object just copied is the donor's: the same font with the system's faces behind it.
            if (inFont && f.name == L"FontObject") ue_wrap::font_fallback::WrapFontInfo(dst + at);
            ++c.plain;
            if (inFont) ++c.fontPlain;
        } else {
            c.skipped += std::string(" ") + std::to_string(f.offset) + "(" +
                         std::string(cls.begin(), cls.end()) + ")";
        }
    }
}

// The struct member `srcName` of `srcSt` written over the struct member `dstName` of `dstSt`, member by member as
// CopyMembers does. False when either does not resolve or they are not one struct.
bool CopyMember(void* dstSt, uint8_t* dst, const wchar_t* dstName, void* srcSt, uint8_t* src, const wchar_t* srcName,
                bool isFont, CopyStats& c) {
    int32_t dstOff = -1, srcOff = -1;
    std::wstring dstCls, srcCls;
    if (!R::PropertyOffsetAndClass(dstSt, dstName, dstOff, dstCls) || dstOff < 0) return false;
    if (!R::PropertyOffsetAndClass(srcSt, srcName, srcOff, srcCls) || srcOff < 0) return false;
    void* const inner = R::PropertyInnerStruct(dstSt, dstName);
    if (!inner || inner != R::PropertyInnerStruct(srcSt, srcName)) return false;
    CopyMembers(inner, dst + dstOff, src + srcOff, 1, isFont, c);
    return true;
}

}  // namespace

bool CopyTextBoxStyle(void* dst, void* donor, CopyStats* stats) {
    if (!dst || !donor) return false;
    void* cls = R::ClassOf(dst);
    const int32_t off = R::FindPropertyOffset(cls, L"WidgetStyle");
    void* st = R::PropertyInnerStruct(cls, L"WidgetStyle");
    if (off < 0 || !st) {
        UE_LOGE("[text_box_style] WidgetStyle offset=%d struct=%s: the style cannot be copied", off,
                st ? "resolved" : "NOT resolved");
        return false;
    }
    void* const donorCls = R::ClassOf(donor);
    const int32_t donorOff = R::FindPropertyOffset(donorCls, L"WidgetStyle");
    if (donorOff < 0 || R::PropertyInnerStruct(donorCls, L"WidgetStyle") != st) {
        UE_LOGE("[text_box_style] the donor's WidgetStyle (offset %d) is not the box's struct: the style is not copied",
                donorOff);
        return false;
    }
    CopyStats local;
    CopyStats& c = stats ? *stats : local;
    CopyMembers(st, static_cast<uint8_t*>(dst) + off, static_cast<uint8_t*>(donor) + donorOff, 0, false, c);
    return true;
}

bool CopyTextStyle(void* dst, void* donor) {
    if (!dst || !donor) return false;
    void* const cls = R::ClassOf(dst);
    void* const donorCls = R::ClassOf(donor);
    const int32_t textOff = R::FindPropertyOffset(cls, L"TextStyle");
    void* const text = R::PropertyInnerStruct(cls, L"TextStyle");
    const int32_t styleOff = R::FindPropertyOffset(donorCls, L"WidgetStyle");
    void* const style = R::PropertyInnerStruct(donorCls, L"WidgetStyle");
    if (textOff < 0 || !text || styleOff < 0 || !style) {
        UE_LOGE("[text_box_style] TextStyle offset=%d, the donor's WidgetStyle offset=%d: the text style is not written",
                textOff, styleOff);
        return false;
    }
    uint8_t* const to = static_cast<uint8_t*>(dst) + textOff;
    uint8_t* const from = static_cast<uint8_t*>(donor) + styleOff;
    CopyStats c;
    const bool font = CopyMember(text, to, L"Font", style, from, L"Font", /*isFont=*/true, c);
    const bool colour = CopyMember(text, to, L"ColorAndOpacity", style, from, L"ForegroundColor", false, c);
    if (!font || !colour)
        UE_LOGE("[text_box_style] TextStyle: font written=%d colour written=%d", font ? 1 : 0, colour ? 1 : 0);
    return font && colour;
}

bool SetForeground(void* box, const ue_wrap::FLinearColor& color) {
    if (!box) return false;
    void* cls = R::ClassOf(box);
    const int32_t styleOff = R::FindPropertyOffset(cls, L"WidgetStyle");
    void* style = R::PropertyInnerStruct(cls, L"WidgetStyle");
    if (styleOff < 0 || !style) {
        UE_LOGE("[text_box_style] WidgetStyle offset=%d struct=%s: the foreground cannot be written", styleOff,
                style ? "resolved" : "NOT resolved");
        return false;
    }
    int written = 0;
    for (const wchar_t* member : {L"ForegroundColor", L"FocusedForegroundColor"}) {
        int32_t off = -1, colorOff = -1, ruleOff = -1;
        std::wstring cls1, cls2, cls3;
        void* slateColor = R::PropertyOffsetAndClass(style, member, off, cls1) && off >= 0
                               ? R::PropertyInnerStruct(style, member) : nullptr;
        if (!slateColor || !R::PropertyOffsetAndClass(slateColor, L"SpecifiedColor", colorOff, cls2) || colorOff < 0)
            continue;
        uint8_t* at = static_cast<uint8_t*>(box) + styleOff + off;
        std::memcpy(at + colorOff, &color, sizeof(color));
        // ESlateColorStylingMode::UseColor_Specified: the written colour is the one drawn.
        if (R::PropertyOffsetAndClass(slateColor, L"ColorUseRule", ruleOff, cls3) && ruleOff >= 0) at[ruleOff] = 0;
        ++written;
    }
    if (!written) UE_LOGE("[text_box_style] the style has no ForegroundColor with a SpecifiedColor: the foreground is not written");
    return written > 0;
}

}  // namespace ue_wrap::text_box_style
