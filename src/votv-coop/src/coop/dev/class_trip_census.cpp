// coop/dev/class_trip_census.cpp -- see coop/dev/class_trip_census.h.

#include "coop/dev/class_trip_census.h"

#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"

#include <cstdint>
#include <cwchar>
#include <iterator>
#include <string>
#include <vector>

namespace coop::dev::class_trip_census {
namespace {

namespace OI = ue_wrap::object_index;
namespace R = ue_wrap::reflection;

struct Row {
    const wchar_t* cls;
    const wchar_t* fn;
};

// The Blueprint functions a wrapper resolves once and keeps, with the class each is found on.
constexpr Row kRows[] = {
    {L"kerfurOmega_C", L"actionName"},
    {L"mainPlayer_C", L"ragdollMode"},
    {L"mainPlayer_C", L"forceGetUp"},
    {L"mainPlayer_C", L"forceWakeup"},
    {L"mainPlayer_C", L"Add Player Damage"},
    {L"mainPlayer_C", L"updateStrAgl"},
    {L"prop_C", L"GetKey"},
    {L"actorChipPile_C", L"init"},
    {L"prop_garbageClump_C", L"setTex"},
    {L"ATV_C", L"updTires"},
    {L"ATV_C", L"unscrewPanel"},
    {L"baseWindow_C", L"setClean"},
    {L"cord_C", L"connect"},
    {L"grime_C", L"applyMaterial"},
    {L"trigger_lightRoot_C", L"SetActive"},
    {L"lightswitch_C", L"use"},
    {L"passwordLock_C", L"inputNumber"},
    {L"d_window_C", L"Canvas"},
    {L"killerwisp_C", L"moveToTarg"},
    {L"ui_UI_C", L"updateSlotInv"},
    {L"lib_C", L"processSaveNameIntoSubsave"},
    {L"lib_C", L"getEvent"},
    {L"mainGamemode_C", L"getObjectFromKey"},
    {L"save_main_C", L"progressAchievement"},
};
// The red: a function of a class that every new world loads anew, kept as if a wrapper kept it. Last, and noted only when asked.
constexpr Row kRedRow = {kRedClass, L"driveDetached"};
constexpr size_t kNotes = std::size(kRows) + 1;
const Row& RowAt(size_t i) { return i < std::size(kRows) ? kRows[i] : kRedRow; }

struct ClassNote {
    std::wstring name;
    void*        cls;
    uint64_t     listing;
};
struct FnNote {
    void*     fn = nullptr;
    R::SlotId slot;
};

std::vector<ClassNote> g_classes;
FnNote                 g_fns[kNotes];

enum Answer { kSame, kAnewSameAddress, kAnewElsewhere, kGone, kAnswers };
const char* const kAnswerText[kAnswers] = {"same", "anew at the old address", "anew elsewhere", "gone"};

bool IsBlueprint(const wchar_t* name) {
    const size_t n = std::wcslen(name);
    return n > 2 && name[n - 2] == L'_' && name[n - 1] == L'C';
}

Answer Judge(const ClassNote& c) {
    if (OI::ClassListingId(c.cls) == c.listing) return kSame;
    void* const now = OI::ClassByName(c.name.c_str());
    return !now ? kGone : now == c.cls ? kAnewSameAddress : kAnewElsewhere;
}

}  // namespace

void Before(bool keepRed) {
    UE_ASSERT_GAME_THREAD("class_trip_census::Before");
    g_classes.clear();
    for (size_t i = 0, n = OI::ClassLogSize(); i < n; ++i) {
        bool        loaded = false;
        void* const cls = OI::ClassLogAt(i, &loaded);
        const wchar_t* const name = cls && loaded ? OI::ClassListedName(cls) : nullptr;
        if (name && IsBlueprint(name)) g_classes.push_back({name, cls, OI::ClassListingId(cls)});
    }
    for (size_t i = 0; i < kNotes; ++i) {
        g_fns[i] = FnNote{};
        if (i == std::size(kRows) && !keepRed) continue;
        void* const cls = OI::ClassByName(RowAt(i).cls);
        void* const fn = cls ? R::FindFunction(cls, RowAt(i).fn) : nullptr;
        if (!fn) {
            UE_LOGW("class-trip: before: %ls::%ls not found (class %p)", RowAt(i).cls, RowAt(i).fn, cls);
            continue;
        }
        g_fns[i].fn = fn;
        g_fns[i].slot = R::SlotOf(fn);
    }
    UE_LOGI("class-trip: before: %zu Blueprint classes loaded", g_classes.size());
}

size_t After(std::wstring& deadNames) {
    UE_ASSERT_GAME_THREAD("class_trip_census::After");
    size_t dead = 0, noted = 0;
    for (size_t i = 0; i < kNotes; ++i) {
        const FnNote& f = g_fns[i];
        if (!f.fn) continue;
        ++noted;
        const bool  held = R::IsLiveAt(f.fn, f.slot);
        void* const cls = OI::ClassByName(RowAt(i).cls);
        void* const now = cls ? R::FindFunction(cls, RowAt(i).fn) : nullptr;
        if (!held) {
            ++dead;
            deadNames += std::wstring(L" ") + RowAt(i).cls + L"::" + RowAt(i).fn;
        }
        UE_LOGI("class-trip: %ls::%ls a kept pointer is %s (%p slot %d serial %d -> found now %p)", RowAt(i).cls, RowAt(i).fn,
                held ? "ALIVE" : now == f.fn ? "DEAD, a new one stands at its address" : "DEAD", f.fn, f.slot.index,
                f.slot.serial, now);
    }
    size_t       count[kAnswers] = {};
    std::wstring line[kAnswers];
    size_t       inLine[kAnswers] = {};
    const auto flush = [&](int a) {
        if (inLine[a] == 0) return;
        UE_LOGI("class-trip: %s:%ls", kAnswerText[a], line[a].c_str());
        line[a].clear();
        inLine[a] = 0;
    };
    for (const ClassNote& c : g_classes) {
        const Answer a = Judge(c);
        ++count[a];
        line[a] += L' ';
        line[a] += c.name;
        if (++inLine[a] == 12) flush(a);
    }
    for (int a = 0; a < kAnswers; ++a) flush(a);
    UE_LOGI("class-trip: totals: %zu classes: %zu same, %zu anew at the old address, %zu anew elsewhere, %zu gone; %zu of %zu "
            "kept functions dead", g_classes.size(), count[kSame], count[kAnewSameAddress], count[kAnewElsewhere], count[kGone],
            dead, noted);
    return dead;
}

}  // namespace coop::dev::class_trip_census
