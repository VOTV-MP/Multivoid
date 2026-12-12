// ue_wrap/engine/save_level.cpp -- see ue_wrap/engine/save_level.h.

#include "ue_wrap/engine/save_level.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/world/map_assets.h"
#include "ue_wrap/world/world_singleton.h"

#include <cstdint>
#include <cstring>
#include <cwctype>

namespace ue_wrap::save_level {
namespace {

namespace R = ue_wrap::reflection;
namespace P = ue_wrap::profile;

// FNames compare without case: "Nevada" and "nevada" are one map, as the game's own tables spell them both ways.
bool SameName(const std::wstring& a, const wchar_t* b) {
    size_t i = 0;
    for (; i < a.size() && b[i]; ++i)
        if (std::towlower(a[i]) != std::towlower(b[i])) return false;
    return i == a.size() && b[i] == L'\0';
}

// A saveSlot_C FName member, as text: false when the member does not resolve.
bool ReadName(void* save, const wchar_t* member, std::wstring& out) {
    const int32_t off = R::FindPropertyOffset(R::ClassOf(save), member);
    if (off < 0) return false;
    R::FName name{};
    std::memcpy(&name, static_cast<const uint8_t*>(save) + off, sizeof(name));
    out = R::ToString(name);
    return true;
}

bool NoLevel(const std::wstring& n) { return n.empty() || SameName(n, L"None"); }

// lib_C::isSublevelAllowed(level): the game's own answer to whether a save may sit on that level; `known` says the
// call was made, so a refusal is told from a call that could not be asked.
bool SublevelAllowed(const std::wstring& level, bool& known) {
    known = false;
    void* const lib = R::FindClassDefaultObject(L"lib_C");
    void* const fn = lib ? R::FindFunction(R::ClassOf(lib), L"isSublevelAllowed") : nullptr;
    if (!fn) return false;
    ParamFrame f(fn);
    if (!f.valid()) return false;
    const R::FName name = fname_utils::StringToFName(level);
    f.Set<R::FName>(L"level", name);
    f.Set<void*>(L"__WorldContext", world_singleton::GameInstance());
    if (!Call(lib, f)) return false;
    known = true;
    return f.Get<bool>(L"canSave");
}

}  // namespace

bool Resolve(void* save, Opening& out, std::wstring& refusal) {
    out = Opening{};
    refusal.clear();
    std::wstring saved, mainMap;
    if (!save || !ReadName(save, L"level", saved) || !ReadName(save, L"mainMap", mainMap)) {
        refusal = L"the save's level and mainMap members do not resolve";
        return false;
    }

    std::wstring target;
    if (NoLevel(saved) || SameName(saved, P::name::GameplayLevel)) {
        if (NoLevel(mainMap)) {
            refusal = L"the save is on the main level and names no map (mainMap '" + mainMap + L"')";
            return false;
        }
        target = mainMap;
        out.why = L"saved level '" + saved + L"' is the main level: the save's mainMap";
    } else {
        bool known = false;
        const bool allowed = SublevelAllowed(saved, known);
        if (!known) {
            refusal = L"lib_C::isSublevelAllowed could not be asked about the saved level '" + saved + L"'";
            return false;
        }
        if (!allowed) {
            refusal = L"the saved level '" + saved + L"' is not one the game lets a save sit on (lib_C::isSublevelAllowed)";
            return false;
        }
        target = saved;
        out.why = L"saved level '" + saved + L"' is a sub-level the game allows: the saved level itself";
    }

    out.level = target;
    // The main level is the one the game always ships and the boot has always opened by its short name; every other map is
    // opened by the package the registry holds it under, so a name two packages share cannot be misread.
    if (SameName(target, P::name::GameplayLevel)) {
        out.command = std::wstring(L"open ") + P::name::GameplayLevel;
        return true;
    }
    std::wstring package;
    switch (map_assets::Find(target, package)) {
    case map_assets::Lookup::Found:
        out.command = L"open " + package;
        out.why += L"; the asset registry holds it as " + package;
        return true;
    case map_assets::Lookup::Absent:
        refusal = L"the level '" + target + L"' is not a map the game ships (the asset registry holds no World of that name)";
        return false;
    case map_assets::Lookup::Unreachable:
        break;
    }
    refusal = L"the level '" + target + L"' could not be verified: the asset registry is not reachable";
    return false;
}

}  // namespace ue_wrap::save_level
