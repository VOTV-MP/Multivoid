// coop/dev/hs_drill_newsave.cpp -- the new-save arm of the host-start drill (see coop/dev/hs_drill.h): the game's own create form,
// and what coop/save/new_save_forget does to the profile files a deleted save of the same name left behind.
//
// Two legs on the slot screen the walk stands on. Leg 0 creates a save of a fresh name with a stale player profile standing in that
// name's profile folder: the profile must be gone after the confirm. Leg 1 confirms the same name again, which the game refuses as
// taken, with the stale profile stood again: it must stay. Each leg opens the form through the game's own button stub, types the
// name into the form's box and confirms through the confirm button's stub, as the walk presses the slot row. The arm deletes the
// save it made and the files it stood, whatever the end.

#include "hs_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/player/player_profile_store.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/native_screen.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/bound_event.h"
#include "ue_wrap/engine/save_browser.h"
#include "ue_wrap/engine/save_slots_screen.h"

#include <windows.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

namespace coop::dev::hs_drill::detail {
namespace {

namespace NS  = ui::native_screen;
namespace SSS = ue_wrap::save_slots_screen;
namespace fs  = std::filesystem;

constexpr uint64_t kFormBoundMs = 3000;   // the form is given this long to open after its button's stub ran (INVALID past it)
constexpr int      kFormPage = 1;         // WidgetSwitcher_308's page of the create form
// A profile file's name is 32 hex digits and `.json` (player_profile_store): this is one, of no player.
constexpr const wchar_t* kStaleFile = L"0123456789abcdef0123456789abcdef.json";

enum class Phase { Open, AwaitForm, Fill };
Phase        g_phase = Phase::Open;
int          g_leg = 0;
uint64_t     g_phaseMs = 0;
std::wstring g_full;            // the slot's full name, as the confirm writes it
fs::path     g_staleDir;        // where the stale profile stands now
bool         g_made = false;    // the arm's own save exists and is deleted at the end

bool Red() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::hs_drill_newsave_red);
    return s;
}

// The arm's end: its files and its save go, then the answer.
ArmResult End(ArmEnd end, const std::string& reason) {
    std::error_code ec;
    if (!g_staleDir.empty()) {
        fs::remove(g_staleDir / kStaleFile, ec);
        fs::remove(g_staleDir, ec);   // only an empty folder goes: a folder the game's own profiles stand in stays
    }
    if (g_made && !g_full.empty()) {
        const bool deleted = ue_wrap::save_browser::DeleteSlot(g_full);
        UE_LOGI("hs_drill: new-save: the save '%ls' the arm made is %s", g_full.c_str(), deleted ? "deleted" : "NOT deleted");
    }
    g_staleDir.clear();
    g_made = false;
    ArmResult r;
    r.end = end;
    r.reason = reason;
    return r;
}

ArmResult Invalid(const std::string& reason) { return End(ArmEnd::Invalid, reason); }

// Presses a stub of the slot screen through the game's own bound event.
bool Press(void* screen, const wchar_t* prefix, const char* label, std::string& why) {
    std::wstring stub, wwhy;
    if (!FindStub(screen, prefix, L"_OnButtonClickedEvent", label, stub, wwhy)) {
        why = ui::mod_settings::calls::Narrow(wwhy);
        return false;
    }
    const bool called = ue_wrap::engine::CallBoundEvent(screen, stub.c_str());
    UE_LOGI("hs_drill: new-save: %s pressed by the bound event '%ls' (the call returned %s)", label, stub.c_str(), called ? "true" : "FALSE");
    if (!called) why = std::string("the bound event of ") + label + " could not be called";
    return called;
}

// Stands the stale profile where leg `g_leg` expects the forget to reach it (the red: beside it, where no forget of the new name goes).
bool Plant() {
    const std::wstring slot = Red() && g_leg == 0 ? g_full + L"_elsewhere" : g_full;
    const std::wstring dir = coop::player_profile_store::ProfileDirOf(slot);
    if (dir.empty()) return false;
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (ec) return false;
    g_staleDir = dir;
    std::ofstream file(g_staleDir / kStaleFile, std::ios::binary | std::ios::trunc);
    file << "{}";
    return static_cast<bool>(file);
}

bool StaleStands() {
    std::error_code ec;
    return !g_staleDir.empty() && fs::exists(g_staleDir / kStaleFile, ec);
}

}  // namespace

bool NewSaveOn() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::hs_drill_newsave);
    return s;
}

ArmResult NewSaveTick(void* menu) {
    void* const screen = NS::DonorField(menu, L"umg_saveSlots");
    if (!screen) return Invalid("the slot screen is gone");
    const uint64_t now = ::GetTickCount64();
    std::string why;
    switch (g_phase) {
        case Phase::Open:
            if (!Press(screen, L"BndEvt__button_create_K2Node_ComponentBoundEvent_", "the create form's button", why)) return Invalid(why);
            g_phase = Phase::AwaitForm;
            g_phaseMs = now;
            return {};
        case Phase::AwaitForm:
            if (SwitcherIndex(NS::DonorField(screen, L"WidgetSwitcher_308")) == kFormPage) {
                g_phase = Phase::Fill;
                return {};
            }
            if (now - g_phaseMs >= kFormBoundMs) return Invalid("the create form did not open after its button's event ran");
            return {};
        case Phase::Fill:
            break;
    }
    // The name: fresh per process, so a run that died before its cleanup does not leave a name the next run finds taken.
    const std::wstring typed = L"rig_ns_" + std::to_wstring(::GetCurrentProcessId());
    void* const box = NS::DonorField(screen, L"ETB_slotName");
    if (!box || !ui::mod_settings::calls::SetText(box, L"EditableTextBox", L"SetText", L"InText", typed.c_str()))
        return Invalid("the create form's name box could not be written");
    g_full = SSS::NewSlotFullName(screen);
    if (g_full.empty()) return Invalid("the full slot name of the typed text could not be read");
    const bool existed = ue_wrap::save_browser::SlotExists(g_full);
    if (existed != (g_leg == 1)) return Invalid(existed ? "the fresh name is taken already" : "the save of leg 0 is gone before leg 1");
    if (!Plant()) return Invalid("the stale profile could not be stood in the profile folder");
    UE_LOGI("hs_drill: new-save: leg %d: '%ls' typed, full name '%ls', stale profile stands in '%ls'%s", g_leg, typed.c_str(),
            g_full.c_str(), g_staleDir.c_str(), Red() && g_leg == 0 ? " (the red: beside the folder a forget reaches)" : "");
    if (!Press(screen, L"BndEvt__umg_saveSlots_button_create_1_K2Node_ComponentBoundEvent_", "the create form's confirm", why))
        return Invalid(why);
    const bool exists = ue_wrap::save_browser::SlotExists(g_full);
    g_made = g_made || (exists && !existed);
    const bool stale = StaleStands();
    UE_LOGI("hs_drill: new-save: leg %d: after the confirm the save %s, the stale profile %s", g_leg, exists ? "stands" : "does not stand",
            stale ? "STANDS" : "is gone");
    if (g_leg == 0) {
        if (!exists) return Invalid("the game wrote no save for a fresh name");
        if (stale) return End(ArmEnd::Fail, "the stale profile of a new save was not removed");
        g_leg = 1;
        g_phase = Phase::Open;
        return {};
    }
    if (!exists) return Invalid("the save is gone after the duplicate's confirm");
    if (!stale) return End(ArmEnd::Fail, "a refused duplicate removed the stale profile of the save that stands");
    return End(ArmEnd::Pass, "a new save's stale profile was removed and a refused duplicate's was kept");
}

}  // namespace coop::dev::hs_drill::detail
