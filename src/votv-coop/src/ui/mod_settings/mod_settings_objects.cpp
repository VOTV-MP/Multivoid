// ui/mod_settings/mod_settings_objects.cpp -- the lowest file of ui/mod_settings: the objects the section holds across ticks, and the
// check that an object is of the class a raw read or write expects. Everything above (the rows kinds, the section, the stage, the
// watches) reads them; this file calls none of it. Game thread.

#include "mod_settings_detail.h"

#include "ui/mod_settings/mod_settings.h"   // Built
#include "ui/native_screen.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/umg_build.h"

#include <cstdio>
#include <vector>

namespace ui::mod_settings::detail {

namespace R = ue_wrap::reflection;
namespace U = ue_wrap::umg;
namespace P = ue_wrap::profile;

Section& Sec() {
    static Section s;
    return s;
}

bool AreaExpanded(void* area) {
    static R::BoolOffset expanded{L"bIsExpanded"};
    int32_t off = 0;
    uint8_t mask = 0;
    return area && expanded.Of(area, off, mask) && (*(static_cast<const uint8_t*>(area) + off) & mask) != 0;
}

void* AreaHeader(void* area) { return ui::native_screen::DonorField(area, L"HeaderContent"); }

// An object a raw read or write is about to touch must be of the class the call names: a build whose screen changed shape ends the
// build, naming the member and what it is, and not a write through a foreign layout.
bool ExpectClass(void* obj, const wchar_t* cls, const wchar_t* what, const char** why) {
    static char buf[200];
    if (obj && R::IsLive(obj) && R::ClassNameOf(obj) == cls) return true;
    if (!obj)
        std::snprintf(buf, sizeof(buf), "the game's %ls is missing (wanted a %ls): the screen changed shape", what, cls);
    else
        std::snprintf(buf, sizeof(buf), "the game's %ls is a %ls, not a %ls: the screen changed shape", what,
                      R::ClassNameOf(obj).c_str(), cls);
    *why = buf;
    return false;
}

// A struct property of the donor copied whole onto the same property of `dst`, both read from the live class: its offset and size
// are the engine's own. A brush inside it (the property itself, or a member of FSlateBrush's size) has its unreflected handle
// zeroed by the style helper.
bool CloneProp(void* dst, void* src, const wchar_t* prop) {
    void* cls = R::ClassOf(dst);
    const int32_t off = R::FindPropertyOffset(cls, prop);
    void* type = R::PropertyInnerStruct(cls, prop);
    const int32_t size = type ? R::StructSize(type) : 0;
    if (off < 0 || size <= 0 || R::FindPropertyOffset(R::ClassOf(src), prop) != off) return false;
    std::vector<size_t> brushes;
    if (static_cast<size_t>(size) == P::off::FSlateBrush_Size) brushes.push_back(0);
    for (const auto& f : R::EnumerateStructFields(type))
        if (static_cast<size_t>(f.size) == P::off::FSlateBrush_Size) brushes.push_back(static_cast<size_t>(f.offset));
    return U::CloneStyle(dst, static_cast<size_t>(off), src, static_cast<size_t>(off), static_cast<size_t>(size),
                         brushes.data(), static_cast<int>(brushes.size()));
}

}  // namespace ui::mod_settings::detail

namespace ui::mod_settings {

bool Built() { return detail::Sec().built && detail::Sec().settings.Get(); }

}  // namespace ui::mod_settings
