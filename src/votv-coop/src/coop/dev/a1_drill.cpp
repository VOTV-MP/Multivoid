// coop/dev/a1_drill.cpp -- see coop/dev/a1_drill.h.

#include "coop/dev/a1_drill.h"

#include "harness/autotest.h"  // IsClientRole
#include "harness/autotest/peer_signal.h"
#include "harness/session_runtime.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/notice/hint_feed.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/run_end_travel.h"
#include "coop/player/skin_registry.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/player_handshake.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/weather_fog.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/sdk_profile_names.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace coop::dev::a1_drill {
namespace {

namespace PS  = harness::autotest::peer_signal;
namespace RV  = coop::rig_verdict;
namespace R   = ue_wrap::reflection;
namespace P   = ue_wrap::profile;
namespace sg  = ue_wrap::script_gate;
namespace WF  = coop::weather_fog;
namespace PH  = coop::player_handshake;
namespace RET = coop::player::run_end_travel;
namespace CR  = coop::config_registry;

constexpr int kStepSec = 120;             // a bound on the other peer's step or an effect's arrival: INVALID only
constexpr int kJoinSec = 480;             // a bound on a join
constexpr float kFogTimeTol = 2.0f;       // the noise time's allowed gap: its own drift over a second is below 0.01, a client's own roll is -1000..1000
constexpr int kDeepCancelDepth = 257;     // the watched body the recursion is cancelled at: the gate names a loop at 256 below it
constexpr int kDeepTag = 0x41314431;      // 'A1D1'
constexpr unsigned long kDeepVerdictMs = 2500;   // the verdict reaches the log before the unwinding recursion quits the game
constexpr const wchar_t* kTripLevel = L"sl_a1drill";        // a sub-level no session may enter, and no map the game has
constexpr const char* kClosedLine = "closed while playing together";   // the refusal's hint row, as an English UI says it

// The row the recursion's watch stands on: lib_C::end calls itself, then QuitGame.
UE_FACT_FN(kRowEnd, "dev.a1_drill", L"lib_C", L"end", Declared);

std::string Arm() { return coop::config::ResolveEnum(CR::rows::a1_drill); }
std::string Tag(const std::string& arm) { return "a1-" + arm; }

template <class Fn>
void OnGT(Fn&& fn) {
    if (ue_wrap::game_thread::RunAndWait([&fn](std::atomic<int>& d) { fn(); d.store(1); }) != 1)
        UE_LOGE("a1-drill: a game-thread task faulted -- what it was to read stays unread");
}

// Poll `pred` on the game thread every 100 ms for at most `seconds`; a bound passing is an INVALID verdict (named).
template <class Pred>
bool WaitGT(const char* what, int seconds, Pred pred) {
    return PS::WaitFor(what, seconds, [&] {
        bool ok = false;
        OnGT([&] { ok = pred(); });
        return ok;
    });
}

// HOST: its player stands and its world has settled.
bool HostWorldUp() {
    return WaitGT("the host's world settled and the object index caught up", 360, [] {
        return coop::players::Registry::Get().Local() && coop::host_world_settle::Settled() &&
               ue_wrap::object_index::IsSeeded() && ue_wrap::object_index::Backlog() == 0;
    });
}

// HOST: the client in slot 1 reports its world ready.
bool ClientWorldReady() {
    return WaitGT("the client's slot world-ready", kStepSec,
                  [] { return harness::session_runtime::Session().IsSlotWorldReady(1); });
}

// CLIENT: its join is over and the host's puppet stands here.
bool ClientJoined() {
    return WaitGT("this client's join complete", kJoinSec, [] {
        coop::RemotePlayer* const host = coop::players::Registry::Get().Puppet(0);
        return harness::session_runtime::Session().connected() && coop::net_pump::HasAnnouncedWorldReady() &&
               coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle && host && host->valid();
    });
}

// A client's FAIL: its result for the host to read, and the verdict said where it was decided.
void ClientFails(const std::string& tag, const char* markName, const char* why) {
    PS::Mark(markName, "F");
    RV::Say(tag.c_str(), RV::Outcome::Fail, "%s", why);
}

// ---- deep (#253): the gate names a loop ----

std::atomic<bool> g_deepCut{false};

// Every body of the recursion passes here, nested one deeper each. At the 257th the gate has named the loop (it does so
// before the pre callbacks of that call) or never will; the verdict is said, then the recursion is cancelled and the game's
// own QuitGame ends the run as each level returns.
sg::Verdict OnEndPre(const sg::Call& call) {
    if (call.depth < kDeepCancelDepth) return sg::Verdict::Run;
    if (!g_deepCut.exchange(true)) {
        if (sg::NamedLoop())
            RV::Say("a1-deep", RV::Outcome::Pass, "the gate named the loop with %d watched bodies nested", call.depth - 1);
        else
            RV::Say("a1-deep", RV::Outcome::Fail, "%d watched bodies were nested and the gate named no loop", call.depth - 1);
        ::Sleep(kDeepVerdictMs);
    }
    return sg::Verdict::Cancel;
}

// The call lib_C::end makes on itself, started through reflection with the gamemode as its world context.
void DriveEnd() {
    void* const cdo = R::FindClassDefaultObject(L"lib_C");
    void* const fn = cdo ? R::FindFunction(R::ClassOf(cdo), L"end") : nullptr;
    void* const gm = R::FindObjectByClass(P::name::GamemodeClass);
    ue_wrap::ParamFrame f(fn);
    if (!f.valid() || !gm || !f.SetRaw(L"__WorldContext", &gm, sizeof(gm))) {
        RV::Say("a1-deep", RV::Outcome::Invalid, "lib_C::end could not be built as a call (cdo %p fn %p gamemode %p)", cdo, fn, gm);
        g_deepCut.store(true);
        return;
    }
    UE_LOGI("a1-drill: HOST calling lib_C::end: the recursion is cancelled at %d watched bodies", kDeepCancelDepth);
    ue_wrap::Call(cdo, f);
}

void RunDeep() {
    if (harness::autotest::IsClientRole()) return;
    if (!HostWorldUp()) return;
    sg::Acquire("the a1 drill");
    // a1_deep_red: the gate's depth for naming a loop is raised past reach, so it says nothing.
    if (coop::config::ResolveFlag(CR::rows::a1_deep_red)) sg::DevSetLoopNestDepth(1000000);
    if (!sg::WatchName(kRowEnd, kDeepTag, &OnEndPre, nullptr)) {
        RV::Say("a1-deep", RV::Outcome::Invalid, "the watch on lib_C::end was refused");
        return;
    }
    if (!sg::NameWatchLive(kRowEnd, kDeepTag)) {
        RV::Say("a1-deep", RV::Outcome::Invalid, "the watch on lib_C::end is dead (see the gate's line)");
        return;
    }
    ue_wrap::game_thread::Post([] { DriveEnd(); });
    PS::WaitFor("the recursion reaching the cancel depth", 60, [] { return g_deepCut.load(); });
}

// ---- fog, fogjoin (#266): the client's noise is the host's ----

std::string FogText(float t) {
    char b[48];
    std::snprintf(b, sizeof(b), "%.3f", static_cast<double>(t));
    return b;
}

void RunFogHost(const std::string& tag, bool beforeJoin) {
    if (!HostWorldUp()) return;
    if (!beforeJoin && (!PS::Await("client_ready", kJoinSec) || !ClientWorldReady())) return;
    bool spawned = false;
    WF::DevFog d;
    if (!WaitGT("the host's rolling fog actor", kStepSec, [&] {
            if (!spawned) spawned = WF::DevSpawnFog();
            d = WF::DevRead();
            return d.live && d.hostRolled;   // the gate saw the actor roll its noise time, 0.2 s after the spawn call returns
        }))
        return;
    UE_LOGI("a1-drill: HOST rolling fog started (noise time %.3f, pace %.0f, duration %.0f)%s", static_cast<double>(d.time),
            static_cast<double>(d.phase), static_cast<double>(d.duration), beforeJoin ? ", before the client's join" : "");
    // The host's own noise time, marked once a second until the client has judged: its drift is far below the tolerance, but
    // a join can come minutes after the start.
    std::string done;
    unsigned long long lastMark = 0;
    if (!PS::WaitFor("the client's fog verdict", kJoinSec, [&] {
            const unsigned long long now = ::GetTickCount64();
            if (now - lastMark >= 1000) {
                lastMark = now;
                OnGT([&] { d = WF::DevRead(); });
                if (d.live && d.hostRolled) PS::Mark("fog", FogText(d.time));
            }
            return PS::Peek("client_done", done);
        }))
        return;
    if (done[0] == 'P')
        RV::Say(tag.c_str(), RV::Outcome::Pass, "the client's fog noise time stood within %.1f of the host's after its own roll over the first host state%s",
                static_cast<double>(kFogTimeTol), beforeJoin ? ", the fog having started before its join" : "");
}

void RunFogClient(const std::string& tag) {
    if (!ClientJoined()) return;
    PS::Mark("client_ready");
    std::string text;
    if (!PS::AwaitText("fog", text, kJoinSec)) return;
    WF::DevFog d;
    float hostTime = 0.f;
    // The host announces its fog once its noise is rolled, so the FIRST state this client gets carries the time that stays.
    // A mirror made by that state rolls its own time 0.2 s later; what it holds right after that roll is judged, with no later
    // state to correct it. An actor the client already had keeps the first state's write: that is what it held then.
    if (!WaitGT("this client's fog mirror rolled over the host's first state", kStepSec, [&] {
            d = WF::DevRead();
            std::string t;
            if (d.snaps < 1 || (d.firstMirrored && (!d.rolled || d.rolledSnaps < 1)) || !PS::Peek("fog", t)) return false;
            hostTime = std::strtof(t.c_str(), nullptr);
            return true;
        }))
        return;
    const float held = d.firstMirrored ? d.rolledTime : d.firstTime;
    const float gap = std::fabs(held - hostTime);
    UE_LOGI("a1-drill: CLIENT noise time %.3f after its own roll, the host's %.3f (gap %.3f), %u host state(s) written by then",
            static_cast<double>(held), static_cast<double>(hostTime), static_cast<double>(gap), d.rolledSnaps);
    if (gap > kFogTimeTol) {
        char why[200];
        std::snprintf(why, sizeof(why), "the client's fog noise time %.2f after its own roll is %.2f from the host's %.2f",
                      static_cast<double>(held), static_cast<double>(gap), static_cast<double>(hostTime));
        ClientFails(tag, "client_done", why);
        return;
    }
    PS::Mark("client_done", "P");
}

// ---- skin, skinjoin (#267): a skin line follows the host's setting and the player's own ----

std::string Nm(const char* base, int life) { return std::string(base) + "_" + std::to_string(life); }

// HOST: this session's chat.skin_changes, not written to the ini. False when the row refused it.
bool SetHostSwitch(const char* value) {
    bool ok = false;
    OnGT([&] { ok = coop::config::SetForSession(CR::rows::chat_skin_changes, value) != coop::config::SetResult::Refused; });
    return ok;
}

void AnnounceSkin() {
    OnGT([] {
        const coop::net::SkinRecord stock = coop::skins::RecordOf(coop::skins::kNativeSkinName, {});
        PH::AnnounceLocalSkin(harness::session_runtime::Session(), stock);
    });
}

// HOST: one phase's announce, once the client has armed its read; the client's answer is its mark's first byte.
bool HostPhase(const char* armed, const char* answer, int life) {
    if (!PS::Await(Nm(armed, life).c_str(), kStepSec)) return false;
    AnnounceSkin();
    std::string r;
    if (!PS::AwaitText(Nm(answer, life).c_str(), r, kStepSec)) return false;
    return r[0] == 'P';
}

void RunSkinHost(const std::string& tag, int lives) {
    if (!WaitGT("the host's session running", 360, [] { return harness::session_runtime::Session().running(); })) return;
    // Off before any client joins: what the client's first line meets is the host's switch as the join gave it.
    if (!SetHostSwitch("0")) {
        RV::Say(tag.c_str(), RV::Outcome::Invalid, "the host's chat.skin_changes could not be set for this session");
        return;
    }
    std::string lastReady;
    for (int life = 1; life <= lives; ++life) {
        std::string ready;
        if (!PS::WaitFor("a client life's ready mark", kJoinSec, [&] { return PS::Peek("client_ready", ready) && ready != lastReady; }))
            return;
        lastReady = ready;
        if (!ClientWorldReady()) return;
        // Named by the client life's own token: a rejoined client reads this run's marks since its first life, and the
        // life-1 go must not answer it.
        PS::Mark(("go_" + ready).c_str(), std::to_string(life));
        if (!HostPhase("armed1", "p1", life)) return;            // the host's switch is off: the line is held back
        if (life == 1) {
            if (!SetHostSwitch("1")) return;                           // switched on live, the client's own choice off
            PS::Mark("host_on");
            if (!HostPhase("armed2", "p2", life)) return;
            if (!HostPhase("armed3", "p3", life)) return;         // both on: shown
        }
        if (life < lives && !SetHostSwitch("0")) return;               // the next join meets the switch off again
    }
    RV::Say(tag.c_str(), RV::Outcome::Pass, "a client's skin line followed the host's switch at its join%s, the host's switch on live, and its own choice",
            lives > 1 ? " and again at a rejoin" : "");
}

// The skin lines this peer has decided, from the feed's count of the Skin kind: shown (popup or chat) or held (hidden by the
// player or silenced by the host). Game thread.
struct SkinLines {
    uint64_t shown;
    uint64_t held;
};

SkinLines ReadSkinLines() {
    const coop::hint_feed::Totals t = coop::hint_feed::Read();
    const coop::hint_feed::KindTally& k = t.byKind[static_cast<size_t>(coop::hint_feed::Kind::Skin)];
    return {k.popup + k.chat, k.hidden + k.silenced};
}

// The place the feed gives the skin line, waited for after a setting changes: the wiring learns of it on a later tick.
bool SkinPlaceIs(coop::hint_feed::Place place) {
    return coop::hint_feed::PlaceNow(coop::hint_feed::Kind::Skin) == place;
}

// CLIENT: waits for the next decision on a skin line and judges it; its answer marks the phase.
bool ClientDecide(const std::string& tag, SkinLines& base, bool wantShown, const char* phase, const char* answer, int life) {
    SkinLines c{};
    if (!WaitGT("a skin line's decision", kStepSec, [&] {
            c = ReadSkinLines();
            return c.shown + c.held > base.shown + base.held;
        })) {
        return false;
    }
    const bool shown = c.shown > base.shown;
    base = c;
    if (shown != wantShown) {
        char why[200];
        std::snprintf(why, sizeof(why), "%s: the skin line was %s, and the settings say it is %s", phase, shown ? "shown" : "held back",
                      wantShown ? "shown" : "held back");
        ClientFails(tag, Nm(answer, life).c_str(), why);
        return false;
    }
    PS::Mark(Nm(answer, life).c_str(), "P");
    return true;
}

void RunSkinClient(const std::string& tag) {
    if (!ClientJoined()) return;
    const std::string token = std::to_string(::GetTickCount64());
    PS::Mark("client_ready", token);
    std::string goText;
    if (!PS::AwaitText(("go_" + token).c_str(), goText, kJoinSec)) return;
    const int life = std::atoi(goText.c_str());
    SkinLines base{};
    OnGT([&] { base = ReadSkinLines(); });
    PS::Mark(Nm("armed1", life).c_str());
    if (!ClientDecide(tag, base, false, "the host's switch off at the join", "p1", life)) return;
    if (life == 1) {
        // The host's switch comes on live; this player's own goes off.
        std::string ignored;
        if (!PS::AwaitText("host_on", ignored, kStepSec)) return;
        if (!WaitGT("the host's switch on, arrived", kStepSec, [] { return SkinPlaceIs(coop::hint_feed::Place::Popup); })) return;
        OnGT([] { coop::config::SetValue(CR::rows::ui_messages_skins, "off"); });
        if (!WaitGT("this player's choice off, learnt", kStepSec, [] { return SkinPlaceIs(coop::hint_feed::Place::Hidden); }))
            return;
        OnGT([&] { base = ReadSkinLines(); });
        PS::Mark(Nm("armed2", life).c_str());
        if (!ClientDecide(tag, base, false, "this player's own choice off", "p2", life)) return;
        OnGT([] { coop::config::ResetValue(CR::rows::ui_messages_skins); });
        if (!WaitGT("this player's choice a popup again, learnt", kStepSec,
                    [] { return SkinPlaceIs(coop::hint_feed::Place::Popup); }))
            return;
        OnGT([&] { base = ReadSkinLines(); });
        PS::Mark(Nm("armed3", life).c_str());
        if (!ClientDecide(tag, base, true, "both showing", "p3", life)) return;
    }
    UE_LOGI("[A1-DRILL] c1 %s LIFE %d DONE", tag.c_str() + 3, life);
}

// ---- travel (#257): a session refuses a trip to a sub-level ----

// One trip, from this peer: dispatches lib_C::loadLevel to a sub-level and reads whether the seam cancelled it, with the
// session standing and the player told. False when the verdict is said or a bound passed.
bool OneTrip(const std::string& tag, const char* who) {
    bool called = false;
    unsigned long long before = 0, after = 0;
    bool standing = false;
    uint64_t hintsFrom = 0;   // the hint feed's newest row at the start: the closed-way line is one raised after it
    OnGT([&] {
        hintsFrom = coop::hint_feed::NewestSeq();
        void* const cdo = R::FindClassDefaultObject(L"lib_C");
        void* const fn = cdo ? R::FindFunction(R::ClassOf(cdo), L"loadLevel") : nullptr;
        void* const gm = R::FindObjectByClass(P::name::GamemodeClass);
        ue_wrap::ParamFrame f(fn);
        const R::FName level = ue_wrap::fname_utils::StringToFName(kTripLevel);
        if (!f.valid() || !gm || (level.ComparisonIndex == 0 && level.Number == 0)) return;
        if (!f.SetRaw(L"level", &level, sizeof(level)) || !f.Set<bool>(L"clearSubArea", true) ||
            !f.SetRaw(L"__WorldContext", &gm, sizeof(gm)))
            return;
        before = RET::TravelsCancelled();
        called = ue_wrap::Call(cdo, f);
        after = RET::TravelsCancelled();
        standing = harness::session_runtime::Session().connected();
    });
    if (!called) {
        RV::Say(tag.c_str(), RV::Outcome::Invalid, "%s: lib_C::loadLevel could not be called", who);
        return false;
    }
    if (after == before) {
        RV::Say(tag.c_str(), RV::Outcome::Fail, "%s: loadLevel(sl_a1drill) was not cancelled in a running session", who);
        return false;
    }
    if (!standing) {
        RV::Say(tag.c_str(), RV::Outcome::Fail, "%s: the session is gone after the refused trip", who);
        return false;
    }
    UE_LOGI("a1-drill: %s the trip was cancelled and the session stands", who);
    return WaitGT("the player's line about the closed way", kStepSec,
                  [&] { return coop::hint_feed::CountEmitted(kClosedLine, hintsFrom) > 0; });
}

void RunTravelHost(const std::string& tag) {
    if (!HostWorldUp() || !PS::Await("client_ready", kJoinSec) || !ClientWorldReady()) return;
    if (!OneTrip(tag, "HOST")) return;
    PS::Mark("host_done");
    std::string done;
    if (!PS::AwaitText("client_done", done, kStepSec) || done[0] != 'P') return;
    bool ready = false;
    OnGT([&] { ready = harness::session_runtime::Session().IsSlotReady(1); });
    if (!ready) {
        RV::Say(tag.c_str(), RV::Outcome::Fail, "the client's slot left the session after its refused trip");
        return;
    }
    RV::Say(tag.c_str(), RV::Outcome::Pass, "each peer's trip to a sub-level was cancelled, its player told, and both stayed in the session");
}

void RunTravelClient(const std::string& tag) {
    if (!ClientJoined()) return;
    PS::Mark("client_ready");
    if (!PS::Await("host_done", kStepSec)) return;
    if (!OneTrip(tag, "CLIENT")) {
        PS::Mark("client_done", "F");
        return;
    }
    PS::Mark("client_done", "P");
}

}  // namespace

DWORD WINAPI Thread(LPVOID /*arg*/) {
    const std::string arm = Arm();
    const std::string tag = Tag(arm);
    if (!PS::Begin(tag.c_str())) return 0;
    const bool client = harness::autotest::IsClientRole();
    if (arm == "deep") RunDeep();
    else if (arm == "fog" || arm == "fogjoin") {
        if (client) RunFogClient(tag);
        else RunFogHost(tag, arm == "fogjoin");
    } else if (arm == "skin" || arm == "skinjoin") {
        const int lives = arm == "skinjoin" ? 2 : 1;
        if (client) RunSkinClient(tag);
        else RunSkinHost(tag, lives);
    } else if (arm == "travel") {
        if (client) RunTravelClient(tag);
        else RunTravelHost(tag);
    }
    return 0;
}

}  // namespace coop::dev::a1_drill
