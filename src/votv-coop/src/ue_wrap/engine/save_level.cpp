// ue_wrap/engine/save_level.cpp -- see ue_wrap/engine/save_level.h.

#include "ue_wrap/engine/save_level.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/map_assets.h"
#include "ue_wrap/world/world_singleton.h"

#include <cstdint>
#include <cstring>
#include <cwctype>

namespace ue_wrap::save_level {
namespace {

namespace R = ue_wrap::reflection;
namespace P = ue_wrap::profile;

UE_FACT_FN(kRowLoadLevel, "engine_save", L"lib_C", L"loadLevel", Declared);

// The `option` every game caller of lib_C::loadLevel passes (ui_saveSlots.cpp:103-128 for the Load button; ui_menu.cpp,
// mainPlayer.cpp, the trigger_openLevel family the same). The verb stamps it into GameInstance.NewVar_1, and mainGamemode's
// begin play (mainGamemode.cpp:1335-1405) lets a level outside its short list stand only when NewVar_1 holds it. It is a
// game fact no row of ours checks yet: a row's fingerprint covers the bytecode of its own function, and this literal sits
// in each CALLER's bytecode, not in loadLevel's. A row on a caller (ui_saveSlots_C's event graph) would carry it, but a
// row needs a table entry generated from a game capture, which a code change cannot make (tracker: a game-fact row for
// loadLevel's option literal).
constexpr wchar_t kLoadLevelOption[] = L"PQXYyeofZ8cr5rJD4YXLVw";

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

bool OpenLevelAsTheGameDoes(const std::wstring& level, void* author) {
    // The function library's CDO and the verb, resolved once and again only when the CDO is gone.
    static CachedObjRef s_lib;
    static void* s_fn = nullptr;
    // One latch per failure, so one said does not hide another; each clears when its step works again.
    static bool s_saidUnresolved = false, s_saidNoGamemode = false, s_saidNoName = false, s_saidParams = false;
    if (!s_lib.Alive() || !s_fn) {
        s_fn = nullptr;
        void* const cdo = R::FindClassDefaultObject(L"lib_C");
        const facts::Resolved row = facts::Resolve(kRowLoadLevel);
        if (!cdo || !row) {
            if (!s_saidUnresolved) UE_LOGE("engine_save: lib_C::loadLevel does not resolve (cdo=%p fn=%p); the level '%ls' is "
                                           "NOT opened, and no console open stands in for it", cdo, row.Fn(), level.c_str());
            s_saidUnresolved = true;
            return false;
        }
        s_saidUnresolved = false;
        s_lib.Set(cdo);
        s_fn = row.Fn();
    }
    void* const gamemode = world_singleton::Gamemode();
    if (!gamemode) {
        if (!s_saidNoGamemode) UE_LOGW("engine_save: no live mainGamemode_C to be loadLevel's world context; the level "
                                       "'%ls' waits", level.c_str());
        s_saidNoGamemode = true;
        return false;
    }
    s_saidNoGamemode = false;
    const R::FName name = fname_utils::StringToFName(level);
    if (name.ComparisonIndex == 0 && name.Number == 0) {
        if (!s_saidNoName) UE_LOGE("engine_save: the level name '%ls' has no FName; not opened", level.c_str());
        s_saidNoName = true;
        return false;
    }
    s_saidNoName = false;
    void* const context = author ? author : gamemode;
    wchar_t option[sizeof(kLoadLevelOption) / sizeof(wchar_t)];
    std::memcpy(option, kLoadLevelOption, sizeof(option));
    R::FString fs{};
    fs.Data = option;
    fs.Num = static_cast<int32_t>(sizeof(option) / sizeof(wchar_t));  // FString::Num counts the null
    fs.Max = fs.Num;
    void* const lib = s_lib.Get();
    ParamFrame f(s_fn);
    if (!f.valid() || !f.SetRaw(L"level", &name, sizeof(name)) || !f.SetRaw(L"option", &fs, sizeof(fs)) ||
        !f.Set<bool>(L"clearSubArea", true) || !f.SetRaw(L"__WorldContext", &context, sizeof(context))) {
        if (!s_saidParams) UE_LOGE("engine_save: lib_C::loadLevel's parameters did not resolve; the level '%ls' is not "
                                   "opened", level.c_str());
        s_saidParams = true;
        return false;
    }
    s_saidParams = false;
    return Call(lib, f);
}

Result Resolve(void* save, Opening& out, std::wstring& refusal) {
    out = Opening{};
    refusal.clear();
    std::wstring saved, mainMap;
    if (!save || !ReadName(save, L"level", saved) || !ReadName(save, L"mainMap", mainMap)) {
        refusal = L"the save's level and mainMap members do not resolve";
        return Result::Refused;
    }

    std::wstring target;
    if (NoLevel(saved) || SameName(saved, P::name::GameplayLevel)) {
        if (NoLevel(mainMap)) {
            refusal = L"the save is on the main level and names no map (mainMap '" + mainMap + L"')";
            return Result::Refused;
        }
        target = mainMap;
        out.why = L"saved level '" + saved + L"' is the main level: the save's mainMap";
    } else {
        bool known = false;
        const bool allowed = SublevelAllowed(saved, known);
        if (!known) {
            // The function library is not loaded yet, or the call did not dispatch: not an answer, so the poll asks again.
            refusal = L"lib_C::isSublevelAllowed could not be asked about the saved level '" + saved + L"'";
            return Result::Retry;
        }
        if (!allowed) {
            refusal = L"the saved level '" + saved + L"' is not one the game lets a save sit on (lib_C::isSublevelAllowed)";
            return Result::Refused;
        }
        target = saved;
        out.why = L"saved level '" + saved + L"' is a sub-level the game allows: the saved level itself";
    }

    out.level = target;
    // The main level is the one the game always ships; every other map must be one the registry holds. The name that is
    // opened is the save's own, as the game passes it to loadLevel; the registry only says the map exists.
    if (SameName(target, P::name::GameplayLevel)) return Result::Resolved;
    std::wstring package;
    switch (map_assets::Find(target, package)) {
    case map_assets::Lookup::Found:
        out.why += L"; the asset registry holds it as " + package;
        return Result::Resolved;
    case map_assets::Lookup::Absent:
        refusal = L"the level '" + target + L"' is not a map the game ships (the asset registry holds no World of that name)";
        return Result::Refused;
    case map_assets::Lookup::Unreachable:
        break;
    }
    // The registry is not ready (or not reachable yet): nothing is known, and the next poll asks again.
    refusal = L"the level '" + target + L"' could not be verified: the asset registry is not reachable";
    return Result::Retry;
}

}  // namespace ue_wrap::save_level
