// coop/dev/quit_drill.cpp -- see coop/dev/quit_drill.h.

#include "coop/dev/quit_drill.h"

#include "coop/cheats/cheat_request.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_waits.h"
#include "coop/net/host_alone.h"
#include "coop/net/session.h"
#include "coop/notice/hint_feed.h"
#include "coop/player/death_revive.h"
#include "coop/player/death_screen.h"
#include "coop/player/players_registry.h"
#include "coop/player/run_end_quit.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "harness/autotest.h"  // IsClientRole
#include "harness/autotest/peer_signal.h"
#include "harness/session_runtime.h"

#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/engine/screen_state.h"
#include "ue_wrap/engine/spawn_menu.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/engine/widget_values.h"
#include "ue_wrap/world/game_mode.h"
#include "ue_wrap/world/world_singleton.h"

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace coop::dev::quit_drill {
namespace {

namespace CH  = coop::cheats;
namespace DR  = coop::death_revive;
namespace DS  = coop::death_screen;
namespace E   = ue_wrap::engine;
namespace PS  = harness::autotest::peer_signal;
namespace R   = ue_wrap::reflection;
namespace RQ  = coop::player::run_end_quit;
namespace RV  = coop::rig_verdict;
namespace SM  = ue_wrap::spawn_menu;
using coop::net::CheatReason;

constexpr const char* kTag = "quit";
constexpr int kStepSec  = 120;  // a bound on one step, this peer's or the other's: INVALID only
constexpr int kCloseSec = 180;  // lib_C::End calls itself until the stack ends; the process outlives its game thread by a minute

constexpr const wchar_t* kCatcher    = L"NewBlueprint18_C";  // it flies at the player and ends the run within 50 cm
constexpr const wchar_t* kWalkerPath = L"/Game/objects/misc/NewBlueprint5.NewBlueprint5_C";  // it clears the screen
constexpr const wchar_t* kGun        = L"prop_physgun_s_C";
constexpr const wchar_t* kGunRowName = L"physgun_super";  // the gun's row in the game's list
constexpr const char*    kGunRow     = "physgun_super";
constexpr const wchar_t* kOkayFn     = L"BndEvt__button_okay_K2Node_ComponentBoundEvent_1_OnButtonClickedEvent__DelegateSignature";
constexpr float kWalkerStartCm = 300.f;
constexpr const char* kGuestQuits = "quit drill: this guest's game is to close";  // the rig expects its exit after it

// ---- what the watch said, on the game thread ----

struct Seen {
    void* author;
    int refused;
    int run;
};
std::vector<Seen> g_seen;
bool g_wantRun = false;   // the game's own end is to go on: the check, the guest's Exit, a host alone
bool g_cut = false;       // and is cut short of the quit: a host alone
bool g_markRun = false;   // the guest's check: say that the watch let the end through
bool g_gunAsked = false;  // a super physgun asked for its end here
bool g_failed = false;    // the verdict is said

bool Checking() {
    static const bool on = coop::config::ResolveEnum(::coop::config_registry::rows::quit_drill) == "check";
    return on;
}

const Seen* Find(void* author) {
    for (const Seen& s : g_seen)
        if (s.author == author) return &s;
    return nullptr;
}

template <class... Args>
void Fail(const char* fmt, Args... args) {
    g_failed = true;
    RV::Say(kTag, RV::Outcome::Fail, fmt, args...);
}

// The watch's word on an ask of the game to close itself: judged here, since a game let close runs no later step.
bool SeeEnd(void* author, bool refused) {
    Seen* s = nullptr;
    for (Seen& have : g_seen)
        if (have.author == author) s = &have;
    if (!s) {
        g_seen.push_back({author, 0, 0});
        s = &g_seen.back();
        if (R::NameEquals(R::NameOf(R::ClassOf(author)), kGun)) g_gunAsked = true;
    }
    refused ? ++s->refused : ++s->run;
    if (refused == g_wantRun && !g_failed)
        Fail("an end of the game by %ls was %s", R::ClassNameOf(author).c_str(),
             refused ? "refused, and it is to go on" : "not refused");
    if (!refused && g_markRun) {
        g_markRun = false;
        UE_LOGI("%s", kGuestQuits);
        PS::Mark("check_run");
    }
    return g_cut;
}

// ---- the waits ----

template <class Fn>
void OnGT(Fn&& fn) {
    if (ue_wrap::game_thread::RunAndWait([&fn](std::atomic<int>& d) { fn(); d.store(1); }) != 1)
        UE_LOGE("quit-drill: a game-thread task faulted -- what it was to read stays unread");
}

// Poll `pred` on the game thread every 100 ms. A miss in `seconds` is INVALID, naming `what`. False also once a check has
// failed: no later step runs.
template <class Pred>
bool WaitGT(const char* what, int seconds, Pred pred) {
    static coop::dev::DrillWaits s_waits("quit-drill");
    bool failed = false;
    const bool met = PS::WaitFor(what, seconds, [&] {
        bool ok = false;
        OnGT([&] {
            ok = g_failed || pred();
            failed = g_failed;
            if (ok) s_waits.Over(); else s_waits.For(what);
        });
        return ok;
    });
    return met && !failed;
}

// ---- what the drill makes and reads (game thread) ----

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
void* BirthCatcher(bool marked) {
    void* const cls = R::FindClass(kCatcher);
    ue_wrap::FVector at{};
    if (!cls || !E::TryGetActorLocation(coop::players::Registry::Get().Local(), at)) return nullptr;
    void* const a = E::BeginDeferredSpawn(cls, at, ue_wrap::FRotator{});
    return a && SetBool(a, L"NewVar_0", marked) && E::FinishDeferredSpawn(a, at, ue_wrap::FRotator{}) ? a : nullptr;
}

// The walker 3 m from this player's camera, at the height it walks to, with the mark its spawner sets.
void* BirthWalker() {
    void* const cls = ue_wrap::asset_load::LoadObjectByPath(kWalkerPath);
    ue_wrap::FVector at{};
    ue_wrap::FRotator look{};
    if (!cls || R::FindPropertyOffset(cls, L"NewVar_5") < 0 || !E::TryGetCameraActorPose(at, look)) return nullptr;
    at.X += kWalkerStartCm;
    at.Z -= 155.f;
    void* const a = E::BeginDeferredSpawn(cls, at, ue_wrap::FRotator{});
    return a && SetBool(a, L"NewVar_3", true) && E::FinishDeferredSpawn(a, at, ue_wrap::FRotator{}) ? a : nullptr;
}

// The locker looker 30 cm above the camera with its look on, as its trigger leaves it after its 30 s.
void* SetLooker() {
    void* const cls = ue_wrap::object_index::ClassByName(L"trigger_lockerLooker_C");
    if (!cls) return nullptr;
    void* looker = nullptr;
    ue_wrap::object_index::ForEachInstance(cls, [](void* ctx, void* o, int32_t) {
        if (R::IsLive(o) && !R::NameStartsWith(R::NameOf(o), L"Default__")) *static_cast<void**>(ctx) = o;
    }, &looker);
    ue_wrap::FVector at = E::GetCameraLocation();
    at.Z += 30.f;
    const bool set = looker && E::TeleportTo(looker, at, ue_wrap::FRotator{}) && SetBool(looker, L"run", true) &&
                     E::SetActorTickEnabled(looker, true);
    return set ? looker : nullptr;
}

int LiveGuns() {
    int n = 0;
    for (void* gun : R::FindObjectsByClass(kGun))
        if (gun && R::IsLive(gun) && !R::NameStartsWith(R::NameOf(gun), L"Default__")) ++n;
    return n;
}

// The game is the player's again: not paused, no black screen, the HUD on the viewport.
bool Clear() {
    static R::InstanceOffset sHud{L"playerInterface"};
    void* const gm = ue_wrap::world_singleton::Gamemode();
    const int32_t off = gm ? sHud.Of(gm) : -1;
    void* const hud = off >= 0 ? *reinterpret_cast<void**>(static_cast<uint8_t*>(gm) + off) : nullptr;
    const E::ScreenState s = E::ReadScreenState();
    bool shown = false;
    return !E::IsGamePaused() && s.listed && s.blackOnScreen == 0 && s.blackUnreadable == 0 && hud &&
           ue_wrap::umg::IsInViewport(hud, shown) && shown;
}

// ---- one step ----

// One ending, from `act`, which sets it off and returns its author, to its answer: refused once, the player revived and the
// screen clear, the author ended (`ended`), and on the next pump no second refusal. False: the verdict is said.
template <class Act, class Ended>
bool Caught(const char* what, Act act, Ended ended) {
    void* author = nullptr;
    R::SlotId id{};
    uint32_t cleanups = 0;
    OnGT([&] {
        cleanups = DS::CleanupsEnded();
        author = act();
        if (author) id = R::SlotOf(author);
    });
    if (!author) {
        RV::Say(kTag, RV::Outcome::Invalid, "%s: it could not be set off", what);
        return false;
    }
    if (!WaitGT(what, kStepSec, [&] {
            const Seen* const s = Find(author);
            if (s && s->refused > 1) {
                Fail("%s: its end of the game was asked %d times, so it was not ended", what, s->refused);
                return true;
            }
            return s && s->refused == 1 && DS::CleanupsEnded() > cleanups;
        }))
        return false;
    // The revive has done what it does, so what is not right by now stays so.
    OnGT([&] {
        if (!DR::LastReviveSucceeded()) Fail("%s: the end was refused and the player was not revived", what);
        else if (!Clear()) Fail("%s: the revived player's game is paused, its screen black, or its HUD gone", what);
    });
    if (g_failed) return false;
    OnGT([&] {
        if (!ended(author, id)) Fail("%s: the player is revived and the one that caught is left as it was", what);
    });
    bool passed = false;
    OnGT([&] {
        const Seen* const s = Find(author);
        if (!g_failed && s && s->refused != 1) Fail("%s: the run was ended again", what);
        passed = !g_failed;
    });
    return passed;
}

bool Gone(void* author, R::SlotId id) { return !R::IsLiveAt(author, id); }

// The super physgun made by the drill's own spawn, past the mod's spawner: its end refused once, and no gun stands.
bool GunMade() {
    void* gun = nullptr;
    OnGT([&] {
        ue_wrap::FVector at{};
        if (!E::TryGetActorLocation(coop::players::Registry::Get().Local(), at)) return;
        at.Z += 60.f;
        gun = ue_wrap::item_spawn::Spawn(kGun, at);
    });
    if (!gun) {
        RV::Say(kTag, RV::Outcome::Invalid, "the super physgun could not be made");
        return false;
    }
    return WaitGT("the super physgun's end refused and the gun gone", kStepSec, [&] {
        const Seen* const s = Find(gun);
        if (s && s->refused > 1) {
            Fail("the super physgun's end was refused %d times", s->refused);
            return true;
        }
        return s && s->refused == 1 && LiveGuns() == 0;
    });
}

// ---- the spawner ----

std::atomic<int> g_answer{-1};  // the CheatReason of the ask in hand

void OnResult(const coop::net::CheatResultPayload& p) { g_answer.store(p.reason); }

// The host's own spawn of the gun, by the panel and then by the spawn menu's click: neither may make one.
bool HostAsks() {
    bool read = false, weapons = false;
    OnGT([&] { read = ue_wrap::game_mode::HasWeapon(weapons); });
    if (!read || weapons) {
        RV::Say(kTag, RV::Outcome::Invalid, "the world's mode did not read, or it has weapons");
        return false;
    }
    g_answer.store(-1);
    CH::SpawnItem(kGunRow, 1, coop::net::kCheatInFront, [](CheatReason r) { g_answer.store(static_cast<int>(r)); });
    if (!WaitGT("the answer to the host's own spawn of the gun", kStepSec, [] { return g_answer.load() >= 0; })) return false;
    const auto panel = static_cast<CheatReason>(g_answer.load());
    OnGT([&] {
        if (g_gunAsked || LiveGuns() > 0) Fail("the mod's spawner made a super physgun on the host");
        else if (!CH::LastStatus().modeRefused) {
            if (panel == CheatReason::Ok || panel == CheatReason::Refused)
                Fail("the host's spawn of the gun was answered %d, not by the mode's line", static_cast<int>(panel));
            else {
                g_failed = true;
                RV::Say(kTag, RV::Outcome::Invalid, "the host's spawn of the gun was answered %d", static_cast<int>(panel));
            }
        }
    });
    if (!WaitGT("the spawn menu able to spawn", kStepSec, [] { return SM::SpawnReady(); })) return false;
    std::string line;
    uint64_t seq = 0;
    bool ran = false;
    OnGT([&] {
        line = CH::StatusLine(CH::ModeRefused());
        seq = coop::hint_feed::NewestSeq();
        ran = SM::SpawnRow(ue_wrap::fname_utils::StringToFName(kGunRowName));
        if (g_gunAsked || LiveGuns() > 0) Fail("the spawn menu's click made a super physgun on the host");
    });
    if (!ran) {
        RV::Say(kTag, RV::Outcome::Invalid, "the spawn menu's spawn() could not be driven");
        return false;
    }
    return WaitGT("the line that says why the spawn menu's click made nothing", kStepSec,
                  [&] { return coop::hint_feed::CountEmitted(line, seq) > 0; });
}

// The guest's ask of the host for the gun: answered Refused, and none stands here.
bool GuestAsks() {
    OnGT([] { CH::SetResultObserver(&OnResult); });
    if (!WaitGT("this guest able to ask for a spawn", kStepSec, [] { return CH::CanAsk(); })) return false;
    g_answer.store(-1);
    CH::SpawnItem(kGunRow, 1, coop::net::kCheatInFront);
    if (!WaitGT("the host's answer to the guest's ask for the gun", kStepSec, [] { return g_answer.load() >= 0; }))
        return false;
    const auto r = static_cast<CheatReason>(g_answer.load());
    bool ok = false;
    OnGT([&] {
        CH::SetResultObserver(nullptr);
        const int live = LiveGuns();
        ok = r == CheatReason::Refused && live == 0;
        if (ok) return;
        if (r == CheatReason::Ok || live > 0) Fail("the host made a super physgun for the guest");
        else RV::Say(kTag, RV::Outcome::Invalid, "the guest's ask for the gun was answered %d", static_cast<int>(r));
    });
    return ok;
}

// ---- the host ----

bool ClientThere() { return harness::session_runtime::Session().IsSlotReady(1); }

// The guest's word on a step, or its game gone. A step the guest could not pass has its verdict in the guest's log.
bool GuestSays(const char* step) {
    std::string word;
    bool there = true;
    if (!PS::WaitFor(step, 2 * kStepSec, [&] { return PS::Peek(step, word) || !(there = ClientThere()); })) return false;
    if (word == "ok") return true;
    if (!there) RV::Say(kTag, RV::Outcome::Fail, "%s: the guest's game closed and it left the session", step);
    return false;
}

// A host with nobody else in the session is caught: its end is let through, cut here, and what led to it undone.
bool Alone() {
    void* catcher = nullptr;
    R::SlotId id{};
    OnGT([&] {
        g_wantRun = true;
        g_cut = true;
        catcher = BirthCatcher(/*marked=*/true);
        if (catcher) id = R::SlotOf(catcher);
    });
    if (!catcher) {
        RV::Say(kTag, RV::Outcome::Invalid, "the host alone: the creature was not born");
        return false;
    }
    if (!WaitGT("the host alone's catch asking for the game's own end", kStepSec,
                [&] { return Find(catcher) != nullptr; }))
        return false;
    if (!WaitGT("the host alone's screen clear again", kStepSec, [&] {
            if (R::IsLiveAt(catcher, id)) E::DestroyActor(catcher);
            E::SetGamePaused(false);
            DS::ClearBlackScreen();
            return Clear();
        }))
        return false;
    OnGT([] { g_wantRun = g_cut = false; });
    return true;
}

void RunHost() {
    if (!WaitGT("the host's world settled, the revive ready and nobody else in the session", 360, [] {
            return coop::players::Registry::Get().Local() && coop::host_world_settle::Settled() &&
                   ue_wrap::object_index::IsSeeded() && ue_wrap::object_index::Backlog() == 0 && DR::ReviveAvailable() &&
                   (Checking() || coop::net::HostAlone(harness::session_runtime::Session()));
        }))
        return;
    if (!Checking() && !Alone()) return;
    UE_LOGI("quit drill: the host alone is done");  // the rig launches the guest on this line
    if (!PS::Await("client_ready", 480)) return;
    if (!WaitGT("the client's slot world-ready", kStepSec,
                [] { return harness::session_runtime::Session().IsSlotWorldReady(1); }))
        return;
    if (Checking()) {
        PS::Mark("go");
        std::string word;
        if (!PS::WaitFor("the guest's watch letting its own check through", kCloseSec,
                         [&] { return PS::Peek("check_run", word) || PS::Peek("check_bad", word); }))
            return;
        if (PS::Peek("check_bad", word)) return;
        if (PS::WaitFor("the guest's game closing", kCloseSec, [] { return !ClientThere(); }))
            RV::Say(kTag, RV::Outcome::Pass, "a creature born without its spawner's mark: the guest's end was let through "
                                             "and its game left the session");
        return;
    }
    if (!HostAsks()) return;
    PS::Mark("ask");
    if (!GuestSays("asked")) return;
    bool none = false;
    OnGT([&] {
        none = !g_gunAsked && LiveGuns() == 0;
        if (!none) Fail("the host made a super physgun for the guest");
    });
    if (!none) return;
    PS::Mark("catch");
    if (!GuestSays("caught")) return;
    if (!Caught("the locker looker's end answered", &SetLooker,
                [](void* looker, R::SlotId) { return !ReadBool(looker, L"run"); }))
        return;
    if (!ClientThere()) {
        RV::Say(kTag, RV::Outcome::Fail, "the guest was lost while the locker looker ended the host's run");
        return;
    }
    PS::Mark("gun");
    if (!GuestSays("gunned") || !GunMade()) return;
    PS::Mark("exit");
    if (!PS::Await("pressed", kStepSec)) return;
    if (PS::WaitFor("the guest's game closing by its own Exit", kCloseSec, [] { return !ClientThere(); }))
        RV::Say(kTag, RV::Outcome::Pass, "a host alone got the game's own end; the guest's two catchers, the host's locker "
                                         "looker and the super physgun on both were each refused once; the spawner made no "
                                         "gun; the guest's own Exit closed its game");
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

void RunCheck() {
    if (!PS::Await("go", kStepSec)) return;
    void* born = nullptr;
    OnGT([&] {
        g_wantRun = g_markRun = true;
        born = BirthCatcher(/*marked=*/false);
    });
    if (born) return;  // the watch's word is said from inside the end, as the game closes
    PS::Mark("check_bad");
    RV::Say(kTag, RV::Outcome::Invalid, "check: the creature was not born");
}

void RunClient() {
    if (!WaitGT("this client's join complete", 480, [] {
            return harness::session_runtime::Session().connected() && coop::net_pump::HasAnnouncedWorldReady() &&
                   coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle && DR::ReviveAvailable();
        }))
        return;
    PS::Mark("client_ready");
    if (Checking()) return RunCheck();
    if (!PS::Await("ask", 2 * kStepSec)) return;
    const bool asked = GuestAsks();
    PS::Mark("asked", asked ? "ok" : "no");
    if (!asked || !PS::Await("catch", kStepSec)) return;
    const bool caught = Caught("the flying creature's end answered", [] { return BirthCatcher(/*marked=*/true); }, &Gone) &&
                        Caught("the screen-clearing creature's catch answered", &BirthWalker, &Gone);
    PS::Mark("caught", caught ? "ok" : "no");
    if (!caught || !PS::Await("gun", 2 * kStepSec)) return;
    const bool gunned = GunMade();
    PS::Mark("gunned", gunned ? "ok" : "no");
    if (!gunned || !PS::Await("exit", 2 * kStepSec)) return;
    if (!WaitGT("no super physgun standing on this guest", kStepSec, [] { return LiveGuns() == 0; })) return;
    OnGT([] { g_wantRun = true; });
    UE_LOGI("%s", kGuestQuits);
    PS::Mark("pressed");
    bool pressed = false;
    OnGT([&] { pressed = PressExitOkay(); });
    UE_LOGI("quit-drill: CLIENT the Exit dialog's Okay ran=%d", pressed ? 1 : 0);
}

}  // namespace

DWORD WINAPI Thread(LPVOID /*arg*/) {
    if (!PS::Begin(kTag)) return 0;
    OnGT([] { RQ::SetDrillView(&SeeEnd); });
    if (harness::autotest::IsClientRole()) RunClient();
    else RunHost();
    return 0;
}

}  // namespace coop::dev::quit_drill
