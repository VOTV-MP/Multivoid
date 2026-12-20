// ui/mod_settings/mod_settings_objects.cpp -- the lowest file of ui/mod_settings: the objects the section holds across ticks, and the
// check that an object is of the class a raw read or write expects. Everything above (the rows kinds, the section, the stage, the
// watches) reads them; this file calls none of it. Game thread.

#include "mod_settings_detail.h"

#include "ui/native_screen.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"

#include <cstdio>

namespace ui::mod_settings::detail {

namespace R = ue_wrap::reflection;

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

}  // namespace ui::mod_settings::detail
