// coop/dev/drill_class_pick.cpp -- see coop/dev/drill_class_pick.h.

#include "coop/dev/drill_class_pick.h"

#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/object_index.h"

namespace coop::dev::drill_class_pick {

std::vector<std::wstring> UnloadedPropClasses(size_t max, size_t* registrySize) {
    std::vector<std::wstring> out;
    const std::vector<std::wstring> all = ue_wrap::class_resolve::RegistryClassNames(L"prop_");
    *registrySize = all.size();
    for (const std::wstring& name : all) {
        if (out.size() >= max) break;
        if (!ue_wrap::object_index::ClassByName(name.c_str())) out.push_back(name);
    }
    return out;
}

}  // namespace coop::dev::drill_class_pick
