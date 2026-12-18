// ue_wrap/core/class_name_key.h -- a class's short name as a map key: hashed and compared without case, as the engine compares
// names, and looked up by a view of the name with no allocation (heterogeneous lookup).
#pragma once

#include <cstddef>
#include <cwctype>
#include <string_view>

namespace ue_wrap {

struct ClassNameHash {
    using is_transparent = void;
    size_t operator()(std::wstring_view s) const noexcept {
        size_t h = 1469598103934665603ull;
        for (wchar_t c : s) { h ^= static_cast<size_t>(::towlower(c)); h *= 1099511628211ull; }
        return h;
    }
};

struct ClassNameEq {
    using is_transparent = void;
    bool operator()(std::wstring_view a, std::wstring_view b) const noexcept {
        if (a.size() != b.size()) return false;
        for (size_t i = 0; i < a.size(); ++i)
            if (::towlower(a[i]) != ::towlower(b[i])) return false;
        return true;
    }
};

}  // namespace ue_wrap
