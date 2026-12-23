// coop/dev/quit_drill.cpp -- see coop/dev/quit_drill.h.

#include "coop/dev/quit_drill.h"

#include "harness/autotest.h"  // IsClientRole
#include "harness/autotest/peer_signal.h"
#include "harness/session_runtime.h"

#include "coop/net/session.h"
#include "coop/player/death_revive.h"
#include "coop/player/players_registry.h"
#include "coop/player/run_end_travel.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/screen_state.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/world/world_singleton.h"

#include <atomic>
#include <cstdint>
#include <string>

namespace coop::dev::quit_drill {
namespace {

namespace DR  = coop::death_revive;
namespace E   = ue_wrap::engine;
namespace PS  = harness::autotest::peer_signal;
namespace R   = ue_wrap::reflection;
namespace RET = coop::player::run_end_travel;
namespace RV  = coop::rig_verdict;

constexpr const char* kTag       = "quit";
constexpr int         kStepSec   = 120;  // a bound on the other peer's step: INVALID only
constexpr int         kReviveSec = 60;   // the wisp's ending pauses 5 s before its quit; then the revive and its cleanup

constexpr const wchar_t* kWispPath = L"/Game/objects/wisp_bl.wisp_bl_C";
// The wisp's touch, called with the host's player as its sphere would: a birth on the player raises no overlap.
constexpr const wchar_t* kTouchFn =
    L"BndEvt__wisp_red_Sphere_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature";
constexpr const wchar_t* kOkayFn   = L"BndEvt__button_okay_K2Node_ComponentBoundEvent_1_OnButtonClickedEvent__DelegateSignature";

template <class Fn>
void OnGT(Fn&& fn) {
    if (ue_wrap::game_thread::RunAndWait([&fn](std::atomic<int>& d) { fn(); d.store(1); }) != 1)
        UE_LOGE("quit-drill: a game-thread task faulted -- what it was to read stays unread");
}

// Poll `pred` on the game thread every 100 ms for at most `seconds`. With `judged`, a miss is the caller's to judge.
template <class Pred>
bool WaitGT(const char* what, int seconds, Pred pred, bool judged = false) {
    return PS::WaitFor(what, seconds, [&] {
        bool ok = false;
        OnGT([&] { ok = pred(); });
        return ok;
    }, !judged);
}

// A static function of a library class, with the game mode as the object that asks. A quit that is not refused closes the
// game within the frame.
bool CallAsGamemode(const wchar_t* cls, const wchar_t* fn, const wchar_t* contextParam) {
    void* const cdo = R::FindClassDefaultObject(cls);
    ue_wrap::ParamFrame f(cdo ? R::FindFunction(R::ClassOf(cdo), fn) : nullptr);
    return f.valid() && f.Set<void*>(contextParam, ue_wrap::world_singleton::Gamemode()) && ue_wrap::Call(cdo, f);
}

struct Before {
    unsigned long long refused = 0;
    uint32_t cleanups = 0;
};
Before Now() { return {RET::QuitsRefused(), DR::ScreenCleanupsEnded()}; }

// The quit was refused and answered: a revive that worked, its screen cleanup over, the world running, nothing black.
bool Answered(const Before& b) {
    if (RET::QuitsRefused() <= b.refused || DR::ScreenCleanupsEnded() == b.cleanups || !DR::LastReviveSucceeded()) return false;
    const E::ScreenState s = E::ReadScreenState();
    return !E::IsGamePaused() && s.listed && s.blackOnScreen == 0 && s.blackUnreadable == 0;
}

// ---- the host ----

// A wisp out by day fades within a second, before its quit; one already marked as fading does not start to.
bool KeepByDay(void* wisp) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!R::FindBoolProperty(R::ClassOf(wisp), L"disappearing", off, mask) || off < 0) return false;
    static_cast<uint8_t*>(wisp)[off] |= mask;
    return true;
}

bool ClientThere() { return harness::session_runtime::Session().IsSlotReady(1); }

// The client's word on a step, or its game gone, which is the FAIL.
bool ClientSays(const char* step) {
    std::string word;
    bool there = true;
    if (!PS::WaitFor(step, kStepSec, [&] { return PS::Peek(step, word) || !(there = ClientThere()); })) return false;
    if (word == "ok") return true;
    RV::Say(kTag, RV::Outcome::Fail, "%s: %s", step,
            there ? "the client was not revived" : "the client's game closed and it left the session");
    return false;
}

void RunHost() {
    if (!WaitGT("the host's world settled and the object index caught up", 360, [] {
            return coop::players::Registry::Get().Local() && coop::host_world_settle::Settled() &&
                   ue_wrap::object_index::IsSeeded() && ue_wrap::object_index::Backlog() == 0;
        }))
        return;
    if (!PS::Await("client_ready", 480)) return;
    if (!WaitGT("the client's slot world-ready", kStepSec,
                [] { return harness::session_runtime::Session().IsSlotWorldReady(1); }))
        return;
    PS::Mark("go");
    if (!ClientSays("end") || !ClientSays("quitgame")) return;

    Before before;
    void* wisp = nullptr;
    bool touched = false;
    OnGT([&] {
        before = Now();
        void* const cls = ue_wrap::asset_load::LoadObjectByPath(kWispPath);
        ue_wrap::FVector at{};
        void* const me = coop::players::Registry::Get().Local();
        if (cls && E::TryGetActorLocation(me, at)) wisp = E::SpawnActor(cls, at);
        ue_wrap::ParamFrame f(wisp && KeepByDay(wisp) ? R::FindFunction(R::ClassOf(wisp), kTouchFn) : nullptr);
        touched = f.valid() && f.Set<void*>(L"OtherActor", me) && ue_wrap::Call(wisp, f);
    });
    if (!touched) {
        RV::Say(kTag, RV::Outcome::Invalid, "the black wisp could not be born or its touch did not run");
        return;
    }
    const bool answered = WaitGT("the host's revive", kReviveSec, [&] { return Answered(before); }, true);
    unsigned long long refused = 0;
    OnGT([&] {
        refused = RET::QuitsRefused() - before.refused;
        if (R::IsLive(wisp)) E::DestroyActor(wisp);
    });
    if (!answered) {
        if (refused == 0) RV::Say(kTag, RV::Outcome::Invalid, "the black wisp never asked to close the host's game");
        else RV::Say(kTag, RV::Outcome::Fail, "the black wisp's quit was refused and the host was not revived clean");
        return;
    }
    if (!ClientThere()) {
        RV::Say(kTag, RV::Outcome::Fail, "the client was lost while the black wisp ended the host's run");
        return;
    }
    PS::Mark("exit");
    if (!PS::Await("pressed", kStepSec)) return;
    if (PS::WaitFor("the client leaving", kReviveSec, [] { return !ClientThere(); }, false))
        RV::Say(kTag, RV::Outcome::Pass, "End, QuitGame and the black wisp's quit were refused and answered with a revive; the "
                                         "client's own Exit closed its game");
    else
        RV::Say(kTag, RV::Outcome::Fail, "the client pressed Exit and its game did not close");
}

// ---- the client ----

void ClientStep(const char* step, bool (*act)()) {
    Before before;
    OnGT([&] {
        before = Now();
        UE_LOGI("quit-drill: CLIENT %s", step);
        act();
    });
    const bool ok = WaitGT(step, kReviveSec, [&] { return Answered(before); }, true);
    UE_LOGI("quit-drill: CLIENT %s -- %s", step, ok ? "refused, and revived" : "NOT answered");
    PS::Mark(step, ok ? "ok" : "-");
}

// The dialog the pause menu's Exit button raises, and its Okay.
bool PressExitOkay() {
    void* const menu = ue_wrap::ui_menu::PauseMenu();
    const int32_t off = menu ? R::FindPropertyOffset(R::ClassOf(menu), L"umg_exitConfirm") : -1;
    void* const dialog = off >= 0 ? *reinterpret_cast<void**>(static_cast<uint8_t*>(menu) + off) : nullptr;
    ue_wrap::ParamFrame f(dialog ? R::FindFunction(R::ClassOf(dialog), kOkayFn) : nullptr);
    return f.valid() && ue_wrap::Call(dialog, f);
}

void RunClient() {
    if (!WaitGT("this client's join complete", 480, [] {
            return harness::session_runtime::Session().connected() && coop::net_pump::HasAnnouncedWorldReady() &&
                   coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle && DR::ReviveAvailable();
        }))
        return;
    PS::Mark("client_ready");
    if (!PS::Await("go", kStepSec)) return;
    ClientStep("end", [] { return CallAsGamemode(L"lib_C", L"End", L"__WorldContext"); });
    ClientStep("quitgame", [] { return CallAsGamemode(L"KismetSystemLibrary", L"QuitGame", L"WorldContextObject"); });
    if (!PS::Await("exit", 2 * kStepSec)) return;
    PS::Mark("pressed");
    bool pressed = false;
    OnGT([&] { pressed = PressExitOkay(); });
    UE_LOGI("quit-drill: CLIENT the Exit dialog's Okay ran=%d", pressed ? 1 : 0);
}

}  // namespace

DWORD WINAPI Thread(LPVOID /*arg*/) {
    if (!PS::Begin(kTag)) return 0;
    if (harness::autotest::IsClientRole()) RunClient();
    else RunHost();
    return 0;
}

}  // namespace coop::dev::quit_drill
