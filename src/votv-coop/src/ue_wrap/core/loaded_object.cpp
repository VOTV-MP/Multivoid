// ue_wrap/core/loaded_object.cpp -- see ue_wrap/core/loaded_object.h.

#include "ue_wrap/core/loaded_object.h"

#include "ue_wrap/core/reflection.h"

#include <cstdint>
#include <cwctype>
#include <vector>

namespace ue_wrap::loaded_object {
namespace {

namespace R = ue_wrap::reflection;

constexpr int kMaxOuterDepth = 32;

bool IsPackage(void* o) { return o && R::ClassNameOf(o) == L"Package"; }

// The engine's GetPathName: the outer chain from the package down, each name joined by '.', except that the first level
// below an object that is itself in a package joins with ':'.
std::wstring PathOf(void* object) {
    std::vector<void*> chain;
    for (void* p = object; p && static_cast<int>(chain.size()) < kMaxOuterDepth; p = R::OuterOf(p)) chain.push_back(p);
    std::wstring path;
    for (size_t i = chain.size(); i-- > 0;) {
        if (!path.empty()) {
            void* const outer = chain[i + 1];
            void* const outerOuter = i + 2 < chain.size() ? chain[i + 2] : nullptr;
            path += (!IsPackage(outer) && IsPackage(outerOuter)) ? L':' : L'.';
        }
        path += R::ToString(R::NameOf(chain[i]));
    }
    return path;
}

bool SameText(const std::wstring& a, const std::wstring& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (std::towlower(a[i]) != std::towlower(b[i])) return false;
    return true;
}

}  // namespace

bool IsHeld(const std::wstring& rawPath) {
    // "Class /Pkg.Obj" as the engine prints a full name: the path is what follows the space.
    const size_t space = rawPath.find(L' ');
    const std::wstring path = space == std::wstring::npos ? rawPath : rawPath.substr(space + 1);
    const size_t cut = path.find_last_of(L".:");
    const std::wstring leaf = cut == std::wstring::npos ? path : path.substr(cut + 1);
    if (leaf.empty()) return false;
    const int32_t n = R::NumObjects();
    for (int32_t i = 0; i < n; ++i) {
        void* const o = R::ObjectAt(i);
        if (!o || !R::IsLiveByIndex(o, i)) continue;
        if (!R::NameEquals(R::NameOf(o), leaf.c_str())) continue;
        if (SameText(PathOf(o), path)) return true;
    }
    return false;
}

}  // namespace ue_wrap::loaded_object
