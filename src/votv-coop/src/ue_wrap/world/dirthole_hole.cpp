// ue_wrap/world/dirthole_hole.cpp -- see ue_wrap/world/dirthole_hole.h.

#include "ue_wrap/world/dirthole_hole.h"

#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/reflection.h"

namespace ue_wrap::dirthole_hole {
namespace {

namespace R = ue_wrap::reflection;

const wchar_t* const kClassNames[kClassCount] = {L"dirthole_C", L"dirthole_rake_C"};

// The two class names as the engine's own FNames, made once: a class compares by its name's index, so a world that reloads the class at a
// new address still matches, and no comparison renders a name.
R::FName g_names[kClassCount] = {};
bool g_namesMade = false;

bool MakeNames() {
    if (g_namesMade) return true;
    if (!ue_wrap::fname_utils::Resolved()) return false;
    for (int i = 0; i < kClassCount; ++i) g_names[i] = ue_wrap::fname_utils::StringToFName(kClassNames[i]);
    g_namesMade = true;
    return true;
}

int ClassIndexOfClass(void* cls) {
    if (!cls || !MakeNames()) return -1;
    const R::FName& n = R::NameOf(cls);
    for (int i = 0; i < kClassCount; ++i)
        if (n.ComparisonIndex == g_names[i].ComparisonIndex && n.Number == g_names[i].Number) return i;
    return -1;
}

}  // namespace

const wchar_t* ClassName(int index) { return index >= 0 && index < kClassCount ? kClassNames[index] : nullptr; }

int ClassIndexOf(void* actor) { return actor ? ClassIndexOfClass(R::ClassOf(actor)) : -1; }

}  // namespace ue_wrap::dirthole_hole
