// coop/dev/quit_drill.cpp -- see coop/dev/quit_drill.h.

#include "coop/dev/quit_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "harness/autotest.h"  // IsClientRole
#include "harness/autotest/peer_signal.h"
#include "harness/session_runtime.h"

#include "coop/net/session.h"
#include "coop/player/death_revive.h"
#include "coop/player/players_registry.h"
#include "coop/player/run_end_quit.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/engine/screen_state.h"
#include "ue_wrap/engine/ui_menu.h"

#include <atomic>
#include <cstdint>
#include <string>

namespace coop::dev::quit_drill {
namespace {

namespace DR  = coop::death_revive;
namespace E   = ue_wrap::engine;
namespace PS  = harness::autotest::peer_signal;
namespace R   = ue_wrap::reflection;
namespace RQ  = coop::player::run_end_quit;
namespace RV  = coop::rig_verdict;

constexpr const char* kTag       = "quit";
constexpr int         kStepSec   = 120;  // a bound on the other peer's step: INVALID only
constexpr int         kReviveSec = 60;   // the looker's ending waits 3 s before its quit; then the revive and its cleanup
constexpr int         kQuietMs   = 5000; // after an answered ending: a creature left standing ends the run again within it

constexpr int         kCloseSec  = 180;  // lib_C::End calls itself until the stack ends; the process outlives its game thread by a minute

constexpr const wchar_t* kCatcher = L"NewBlueprint18_C";  // it flies at the player and ends the run within 50 cm
constexpr const wchar_t* kOkayFn   = L"BndEvt__button_okay_K2Node_ComponentBoundEvent_1_OnButtonClickedEvent__DelegateSignature";

bool Checking() {
    static const bool on = coop::config::ResolveEnum(::coop::config_registry::rows::quit_drill) == "check";
    return on;
}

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

// The bool `name` of `obj`, by its class's own property.
bool SetBool(void* obj, const wchar_t* name, bool on) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!obj || !R::FindBoolProperty(R::ClassOf(obj), name, off, mask) || off < 0) return false;
    uint8_t& b = static_cast<uint8_t*>(obj)[off];
    b = on ? static_cast<uint8_t>(b | mask) : static_cast<uint8_t>(b & ~mask);
    return true;
}
bool ReadBool(void* obj, const wchar_t* name) {
    int32_t off = -1;
    uint8_t mask = 0;
    return obj && R::IsLive(obj) && R::FindBoolProperty(R::ClassOf(obj), name, off, mask) && off >= 0 &&
           (static_cast<const uint8_t*>(obj)[off] & mask) != 0;
}

// The catcher on this machine's player; `marked` as its spawner in the main map makes it.
bool BirthCatcher(bool marked) {
    void* const cls = R::FindClass(kCatcher);
    ue_wrap::FVector at{};
    if (!cls || !E::TryGetActorLocation(coop::players::Registry::Get().Local(), at)) return false;
    void* const a = E::BeginDeferredSpawn(cls, at, ue_wrap::FRotator{});
    return a && SetBool(a, L"NewVar_0", marked) && E::FinishDeferredSpawn(a, at, ue_wrap::FRotator{});
}

// The one ending of this machine's run was answered: a revive that worked, the world running, nothing black.
bool Answered() {
    if (RQ::EndingsRefused() == 0 || !DR::LastReviveSucceeded()) return false;
    const E::ScreenState s = E::ReadScreenState();
    return !E::IsGamePaused() && s.listed && s.blackOnScreen == 0 && s.blackUnreadable == 0;
}

// What became of the ending `act` sets off on this machine: "ok", or why not.
template <class Act>
std::string Caught(const char* what, Act act) {
    bool set = false;
    OnGT([&] { set = RQ::EndingsRefused() == 0 && act(); });
    if (!set) return "invalid: it could not be set up";
    const bool answered = WaitGT(what, kReviveSec, [] { return Answered(); }, true);
    unsigned long long endings = 0;
    OnGT([&] { endings = RQ::EndingsRefused(); });
    if (endings == 0) return "invalid: no ending was asked for";
    if (!answered) return "refused, and the player was not revived clean";
    ::Sleep(kQuietMs);
    bool still = false;
    OnGT([&] { endings = RQ::EndingsRefused(); still = Answered(); });
    if (endings != 1) return "the run was ended again " + std::to_string(endings - 1) + " times";
    return still ? "ok" : "the revived player's screen or game did not stay clear";
}

// ---- the host ----

bool ClientThere() { return harness::session_runtime::Session().IsSlotReady(1); }

// The guest's word on a step, or its game gone.
bool GuestSays(const char* step) {
    std::string word;
    bool there = true;
    if (!PS::WaitFor(step, kStepSec, [&] { return PS::Peek(step, word) || !(there = ClientThere()); })) return false;
    if (word == "ok") return true;
    const bool invalid = there && word.rfind("invalid", 0) == 0;
    RV::Say(kTag, invalid ? RV::Outcome::Invalid : RV::Outcome::Fail, "%s: %s", step,
            there ? word.c_str() : "the guest's game closed and it left the session");
    return false;
}

void* g_looker = nullptr;  // part of the level: it lives as long as the world

// The locker looker 30 cm above the camera with its look on, as its trigger leaves it after its 30 s.
bool SetLooker() {
    void* const cls = ue_wrap::object_index::ClassByName(L"trigger_lockerLooker_C");
    if (!cls) return false;
    ue_wrap::object_index::ForEachInstance(cls, [](void*, void* o, int32_t) {
        if (R::IsLive(o) && !R::NameStartsWith(R::NameOf(o), L"Default__")) g_looker = o;
    }, nullptr);
    ue_wrap::FVector at = E::GetCameraLocation();
    at.Z += 30.f;
    return g_looker && E::TeleportTo(g_looker, at, ue_wrap::FRotator{}) && SetBool(g_looker, L"run", true) &&
           E::SetActorTickEnabled(g_looker, true);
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
    if (Checking()) {
        std::string word;
        if (!PS::WaitFor("the guest's game closing", kCloseSec, [&] { return !ClientThere() || PS::Peek("check", word); })) return;
        if (!ClientThere())
            RV::Say(kTag, RV::Outcome::Pass, "a creature born without its spawner's mark still closed the guest's game");
        else
            RV::Say(kTag, word.rfind("invalid", 0) == 0 ? RV::Outcome::Invalid : RV::Outcome::Fail, "check: %s", word.c_str());
        return;
    }
    if (!GuestSays("caught")) return;
    const std::string mine = Caught("the host's revive", &SetLooker);
    bool looking = true;
    OnGT([&] { looking = ReadBool(g_looker, L"run"); });
    if (mine != "ok" || looking) {
        RV::Say(kTag, mine.rfind("invalid", 0) == 0 ? RV::Outcome::Invalid : RV::Outcome::Fail, "the locker looker: %s",
                mine != "ok" ? mine.c_str() : "it still looks");
        return;
    }
    if (!ClientThere()) {
        RV::Say(kTag, RV::Outcome::Fail, "the guest was lost while the locker looker ended the host's run");
        return;
    }
    PS::Mark("exit");
    if (!PS::Await("pressed", kStepSec)) return;
    if (PS::WaitFor("the client leaving", kReviveSec, [] { return !ClientThere(); }, false))
        RV::Say(kTag, RV::Outcome::Pass, "the guest's catcher and the host's locker looker were each refused once and answered with a "
                                         "revive; the guest's own Exit closed its game");
    else
        RV::Say(kTag, RV::Outcome::Fail, "the guest pressed Exit and its game did not close");
}

// ---- the client ----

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
    if (Checking()) {
        bool born = false;
        OnGT([&] { born = BirthCatcher(/*marked=*/false); });
        ::Sleep(kQuietMs);
        // Said only by a game that still runs: a closing one stops its game thread first.
        bool running = false;
        OnGT([&] { running = true; });
        if (running)
            PS::Mark("check", born ? "the game's own check did not close the guest's game" : "invalid: the creature was not born");
        return;
    }
    const std::string word = Caught("this guest's revive", [] { return BirthCatcher(/*marked=*/true); });
    UE_LOGI("quit-drill: CLIENT caught -- %s", word.c_str());
    PS::Mark("caught", word);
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
