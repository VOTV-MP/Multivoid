// harness/autotest/autotest_saveui.cpp -- autonomous tests for the save-safety UI.
//
// The pair belongs together: both are the client-side half of host-only persistence, and both are
// client-only.
//   - RunAutonomousSaveBlockTest calls the live saveSlot_C's saveToSlot once the join is over and
//     says a verdict: the gate refused the writes and none was made. The host runs nothing. Env
//     VOTVCOOP_RUN_SAVEBLOCK_TEST=1.
//   - RunAutonomousSaveBtnDisableTest drives mainPlayer_C::InpActEvt_Escape, so the pause-menu
//     Save-button grey-out is observable without a real ESC press (a real ESC is impossible
//     autonomously): save_button_disable's observer disables the live pause-menu button_Save and
//     logs the GetIsEnabled read-back; the visual grey needs a human glance. Env
//     VOTVCOOP_RUN_SAVEBTN_TEST=1.

#include "harness/autotest.h"

#include "coop/save/save_block.h"
#include "coop/session/rig_ready.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/engine/save_to_slot_hook.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"

#include <atomic>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace harness::autotest {
namespace {

namespace P = ue_wrap::profile;
namespace R = ue_wrap::reflection;
namespace GT = ue_wrap::game_thread;

// Local copy of harness's ReadEnv (matches autotest.cpp's -- tiny, not worth crossing TUs).
std::string ReadEnv(const char* name) {
    char buf[256] = {};
    const DWORD n = ::GetEnvironmentVariableA(name, buf, sizeof(buf));
    return (n > 0 && n < sizeof(buf)) ? std::string(buf) : std::string();
}

// Set by the milestone the rig waits on; a run where the join never ends is the rig's to stop.
std::atomic<bool> g_joined{false};
void OnMilestone(const char* milestone) {
    if (milestone && std::strcmp(milestone, "joined") == 0) g_joined.store(true, std::memory_order_release);
}

int g_testSavesWritten = 0;   // game thread

void WaitJoined() {
    while (!g_joined.load(std::memory_order_acquire)) ::Sleep(50);
}

}  // namespace

void WatchJoinForSaveTests() { coop::rig_ready::milestones.Add(&OnMilestone); }

// ---- the autonomous client save-block test ---------------------------------
//
// CLIENT-ONLY. Over a short run neither the autosave timer nor a menu save fires, so once the join is over the write path
// is driven by reflection: saveToSlot of the live saveSlot_C, the blueprint funnel closest to the hook, whose body calls
// UGameplayStatics::SaveGameToSlot once per slot and subsave. PASS: the gate refused each and none was written. FAIL: a
// save was written, or the call reached no gate, so a client's save would be. Gated by VOTVCOOP_RUN_SAVEBLOCK_TEST="1".
namespace {

void OnTestSaveWritten(void* /*saveObject*/, const wchar_t* /*slotName*/) { ++g_testSavesWritten; }

void DriveSaveBlock() {
    using RV = coop::rig_verdict::Outcome;
    constexpr const char* kTag = "save-block";
    void* const saveSlot = R::FindObjectByClass(L"saveSlot_C");
    void* const fn = saveSlot ? R::FindFunction(R::ClassOf(saveSlot), L"saveToSlot") : nullptr;
    if (!fn || !ue_wrap::save_to_slot_hook::AddWritten(&OnTestSaveWritten)) {
        coop::rig_verdict::Say(kTag, RV::Invalid, "saveSlot_C=%p, saveToSlot=%p, or no place for a written notice", saveSlot, fn);
        return;
    }
    // saveToSlot(quicksave, overwriteSubsave, isForcedSave): a zeroed frame is a full, unforced save.
    const int32_t frameSize = R::FunctionFrameSize(fn);
    std::vector<uint8_t> frame(frameSize > 0 ? static_cast<size_t>(frameSize) : 0, 0u);
    const unsigned long long before = coop::save_block::BlockedSaves();
    g_testSavesWritten = 0;
    const bool ran = R::CallFunction(saveSlot, fn, frame.empty() ? nullptr : frame.data());
    ue_wrap::save_to_slot_hook::RemoveWritten(&OnTestSaveWritten);
    const unsigned long long blocked = coop::save_block::BlockedSaves() - before;
    if (!ran)
        coop::rig_verdict::Say(kTag, RV::Invalid, "the call of saveToSlot did not run");
    else if (g_testSavesWritten != 0)
        coop::rig_verdict::Say(kTag, RV::Fail, "a client wrote %d world save(s)", g_testSavesWritten);
    else if (blocked == 0)
        coop::rig_verdict::Say(kTag, RV::Fail, "saveToSlot ran and the gate was asked nothing");
    else
        coop::rig_verdict::Say(kTag, RV::Pass, "%llu world save(s) refused, none written", blocked);
}

}  // namespace

void RunAutonomousSaveBlockTest() {
    if (!IsClientRole()) {
        UE_LOGI("saveblock_test: client-only; the gate lets a host's saves through");
        return;
    }
    WaitJoined();
    GT::Post([] { DriveSaveBlock(); });
}

DWORD WINAPI SaveBlockTestThread(LPVOID /*arg*/) {
    RunAutonomousSaveBlockTest();
    return 0;
}

// ---- the autonomous Save-button grey-out test ------------------------------
//
// CLIENT-ONLY. Proves that the InpActEvt_Escape POST observer in coop/save/save_button_disable.cpp
// actually DISABLES the pause-menu Save button, not merely that it installed. The pause menu is
// input-driven and a real ESC press cannot be produced autonomously, so the hooked input event is
// driven by reflection: take the gamemode's own ui_menu_C, force its isPause flag true so
// the observer treats it as the pause menu without a real PlayerController or SetGamePaused, then
// CallFunction(mainPlayer_C::InpActEvt_Escape), which routes through ProcessEvent and fires
// OnEscapePost exactly as a real ESC does. The module logs its read-back on apply.
//
// The client log shows `save_button_disable: ... INSTALLED` and then, once this drives the event,
// `save_button_disable: greyed button_Save ... GetIsEnabled now=0`. That the button is visibly grey
// and that the ESC menu still OPENS are the two things only a person can see. Gated by
// VOTVCOOP_RUN_SAVEBTN_TEST="1".
void RunAutonomousSaveBtnDisableTest() {
    if (IsClientRole()) {
        UE_LOGI("savebtn_test: starting on client once its join is over");
    } else {
        UE_LOGI("savebtn_test: not client -- this routine is client-only (the host's Save "
                "button stays functional). Returning.");
        return;
    }
    WaitJoined();

    auto done = std::make_shared<std::atomic<int>>(0);  // 0=pending 1=drove -1=resolve-fail
    GT::Post([done] {
        void* menu = ue_wrap::ui_menu::GamemodeMenu();  // the gamemode's own reference
        void* mp = R::FindObjectByClass(P::name::MainPlayerClass);
        if (!menu || !mp) {
            UE_LOGW("savebtn_test: ui_menu_C=%p mainPlayer_C=%p not loaded -- cannot drive", menu, mp);
            done->store(-1, std::memory_order_release);
            return;
        }
        // Force the pause variant so OnEscapePost/OnMenuTickPost treat this instance as the
        // pause menu (the autonomous drive does not go through a real SetGamePaused).
        const int32_t isPauseOff = R::FindPropertyOffset(R::ClassOf(menu), P::name::UiMenuIsPauseProp);
        if (isPauseOff >= 0) *(reinterpret_cast<uint8_t*>(menu) + isPauseOff) = 1;
        void* escFn = R::FindFunction(R::ClassOf(mp), P::name::MainPlayerEscapeFn);
        if (!escFn) {
            UE_LOGW("savebtn_test: InpActEvt_Escape not found on mainPlayer_C -- cannot drive");
            done->store(-1, std::memory_order_release);
            return;
        }
        const int32_t fs = R::FunctionFrameSize(escFn);
        std::vector<uint8_t> frame(fs > 0 ? static_cast<size_t>(fs) : 0, 0u);
        UE_LOGI("savebtn_test: driving mainPlayer_C::InpActEvt_Escape on client (menu=%p, "
                "isPauseOff=%d) -- expect a 'save_button_disable: greyed button_Save' line next",
                menu, isPauseOff);
        R::CallFunction(mp, escFn, frame.empty() ? nullptr : frame.data());
        done->store(1, std::memory_order_release);
    });

    for (int i = 0; i < 1000 && done->load(std::memory_order_acquire) == 0; ++i) ::Sleep(5);
    UE_LOGI("savebtn_test: DONE (code=%d) -- grep this client log for "
            "'save_button_disable: greyed button_Save' (GetIsEnabled now=0 => the disable took)",
            done->load(std::memory_order_acquire));
}

DWORD WINAPI SaveBtnDisableTestThread(LPVOID /*arg*/) {
    RunAutonomousSaveBtnDisableTest();
    return 0;
}

}  // namespace harness::autotest
