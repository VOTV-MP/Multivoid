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
    const int32_t donorOff = R::FindPropertyOffset(R::ClassOf(donor), L"WidgetStyle");
    if (donorOff != off) {
        UE_LOGE("[text_box_style] the donor's WidgetStyle sits at %d, the box's at %d: the style is not copied",
                donorOff, off);
        return false;
    }
    CopyStats local;
    CopyStats& c = stats ? *stats : local;
    CopyMembers(st, static_cast<uint8_t*>(dst) + off, static_cast<uint8_t*>(donor) + off, 0, false, c);
    return true;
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
