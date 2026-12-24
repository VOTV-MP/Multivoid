// coop/dev/engine_holes_drill.cpp -- see coop/dev/engine_holes_drill.h.

#include "coop/dev/engine_holes_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/dev/drill_peer.h"
#include "coop/dev/game_window.h"
#include "coop/net/end_reason.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/actors/puppet.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/kismet_timer.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/engine/input_mode.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/world/profile.h"
#include "ue_wrap/world/votv_lib.h"
#include "ui/join_cover.h"
#include "ui/native_dialog.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace coop::dev::engine_holes_drill {
namespace {

namespace DM = coop::dev::drill_marker;
namespace DP = coop::dev::drill_peer;
namespace E  = ue_wrap::engine;
namespace GW = coop::dev::game_window;
namespace IM = ue_wrap::input_mode;
namespace KT = ue_wrap::kismet_timer;
namespace ND = ui::native_dialog;
namespace PF = ue_wrap::profile;
namespace PU = ue_wrap::puppet;
namespace R  = ue_wrap::reflection;
namespace RV = coop::rig_verdict;

constexpr const char* kVerdict = "engine-holes";
constexpr const char* kDialogTag = "engine_holes";
constexpr DM::Tag kMarker = DM::Tag::kEngineHoles;
constexpr int kHostSlot = 0;
constexpr int kGuestSlot = 1;

// The marker's words. A result word carries the four 2-bit answers of the guest's legs in its low byte.
constexpr uint32_t kGo = 1;           // host to guest: both worlds are ready
constexpr uint32_t kAck = 2;          // host to guest: the results are here, quit now
constexpr uint32_t kResults = 0x100;  // guest to host
constexpr uint32_t kNoExit = 0x200;   // guest to host: the game did not quit

// Bounds: each only says INVALID.
constexpr uint64_t kEventBoundMs = 20000;   // a body, a walk, a window
constexpr uint64_t kQuitBoundMs = 30000;    // a game still ticking after its Exit, a game clock standing still
constexpr uint64_t kPeerBoundMs = 300000;   // a peer waiting on the other
constexpr uint64_t kCloseBoundMs = 120000;  // the host waiting for the guest's slot to close

constexpr unsigned kWalkKey = 'W';
constexpr float kWalkCm = 100.f;    // walked before the window goes up
constexpr float kTailSec = 1.f;     // game time after the release before the walk is judged...
constexpr float kReadSec = 2.f;     // ...and the game time it is read to
constexpr float kStillCm = 20.f;    // moved more than this in the judged second: still walking

enum Leg { kSettings, kTimers, kSlotLeg, kHeld, kExit, kLegs };
constexpr const char* kLegName[kLegs] = {"settings", "timers", "slot", "held", "exit"};
enum class Answer : uint8_t { None, Pass, Fail, Invalid };

const char* Word(Answer a) {
    return a == Answer::Pass ? "PASS" : a == Answer::Fail ? "FAIL" : a == Answer::Invalid ? "INVALID" : "NONE";
}

// The five looping timers a mainPlayer's BeginPlay arms (mainPlayer.cpp:3318,3325,3387,3444,3451).
struct Timer { const wchar_t* function; const char* name; };
constexpr Timer kTimerNames[] = {{L"breathTimer", "breathTimer"}, {L"cough", "cough"}, {L"scubaTimer", "scubaTimer"},
                                 {L"hungerSound", "hungerSound"}, {L"tooHotObject", "tooHotObject"}};

// The Yes button's body of the game's exit confirm (ui_exitConfirm.cpp: it calls QuitGame).
constexpr const wchar_t* kYesBody =
    L"BndEvt__button_okay_K2Node_ComponentBoundEvent_1_OnButtonClickedEvent__DelegateSignature";

enum class Step : uint8_t {
    Start,
    // guest
    Body, Held, Send, AwaitAck, Exiting,
    // host
    AwaitResults, AwaitClose,
    Done,
};

struct Held {
    int sub = 0;
    uint64_t at = 0;
    ue_wrap::FVector start{}, release{}, mid{};
    float t0 = 0.f, midAt = 0.f;
    float walked = 0.f, input = 0.f;
    bool haveMid = false;
};

struct State {
    Step step = Step::Start;
    uint64_t at = 0;           // when the step began
    Answer answers[kLegs] = {};
    Held held;
    uint32_t read = 0;         // host: markers consumed
    uint64_t mark = 0;         // host: the log's size when the guest's results arrived
    uint64_t resultsAt = 0;    // host: when they arrived
};
State g;

bool On() {
    static const bool on = coop::config::ResolveEnum(::coop::config_registry::rows::engine_holes_drill) == "on";
    return on;
}

uint64_t Now() { return ::GetTickCount64(); }
void Go(Step step) {
    g.step = step;
    g.at = Now();
}
bool Late(uint64_t since, uint64_t bound) { return Now() - since > bound; }
void* Local() { return coop::players::Registry::Get().Local(); }

void Report(Leg leg, Answer a, const std::string& numbers) {
    g.answers[leg] = a;
    if (a == Answer::Pass) UE_LOGI("engine-holes: %s PASS %s", kLegName[leg], numbers.c_str());
    else UE_LOGW("engine-holes: %s %s %s", kLegName[leg], Word(a), numbers.c_str());
}

// The host's body on this machine, or null.
void* HostBody() {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(kHostSlot);
    void* const actor = rp ? rp->GetActor() : nullptr;
    return actor && R::IsLive(actor) ? actor : nullptr;
}

// ---- leg 1: a settings apply must leave the other player's bodies alone --------------------------------------------

struct Shown {
    bool visible = false, cast = false, dynamic = false, hidden = false;
    bool operator==(const Shown& o) const {
        return visible == o.visible && cast == o.cast && dynamic == o.dynamic && hidden == o.hidden;
    }
};
struct Bodies { Shown mesh, visibleMesh; };

bool ReadShown(void* component, Shown& s) {
    return E::ReadComponentVisible(component, s.visible) &&
           E::ReadComponentShadowFlags(component, s.cast, s.dynamic, s.hidden);
}

bool ReadBodies(void* actor, Bodies& b) {
    return ReadShown(PU::GetNativeBodyMeshComponent(actor), b.mesh) &&
           ReadShown(PU::GetMeshPlayerVisibleComponent(actor), b.visibleMesh);
}

std::string Text(const Bodies& b) {
    char out[160];
    std::snprintf(out, sizeof(out), "Mesh visible/cast/dynamic/hidden=%d%d%d%d mesh_playerVisible=%d%d%d%d",
                  b.mesh.visible, b.mesh.cast, b.mesh.dynamic, b.mesh.hidden, b.visibleMesh.visible,
                  b.visibleMesh.cast, b.visibleMesh.dynamic, b.visibleMesh.hidden);
    return out;
}

// The player's own setting, put back and applied again on every way out of the leg.
struct SettingBack {
    void* context = nullptr;
    bool old = false, armed = false;
    void Restore() {
        if (!armed) return;
        armed = false;
        const bool written = PF::SetSettingsHidePlayermodel(old);
        const bool applied = ue_wrap::votv_lib::SetSettings(context);
        UE_LOGI("engine-holes: settings restored hidePlayermodel=%d (written=%d applied=%d)", old ? 1 : 0,
                written ? 1 : 0, applied ? 1 : 0);
    }
    ~SettingBack() { Restore(); }
};

void SettingsLeg(void* body) {
    void* const local = Local();
    SettingBack back;
    back.context = E::GetWorldContext();
    Bodies before, after, own;
    if (!body) return Report(kSettings, Answer::Invalid, "no body of the host");
    if (!local || !back.context) return Report(kSettings, Answer::Invalid, "no local player or world");
    if (!PF::ReadSettingsHidePlayermodel(back.old))
        return Report(kSettings, Answer::Invalid, "save_main.settings.hidePlayermodel did not read");
    if (!ReadBodies(body, before)) return Report(kSettings, Answer::Invalid, "the host's body did not read");
    if (!before.visibleMesh.visible)
        return Report(kSettings, Answer::Invalid, "the host's body is hidden before the apply: " + Text(before));
    if (!PF::SetSettingsHidePlayermodel(true))
        return Report(kSettings, Answer::Invalid, "hidePlayermodel could not be written");
    back.armed = true;
    if (!ue_wrap::votv_lib::SetSettings(back.context))
        return Report(kSettings, Answer::Invalid, "lib_C::setSettings did not run");
    const bool read = ReadBodies(body, after) && ReadBodies(local, own);
    back.Restore();
    Bodies restored;
    if (ReadBodies(body, restored))
        UE_LOGI("engine-holes: settings host's body after the restore: %s", Text(restored).c_str());
    if (!read) return Report(kSettings, Answer::Invalid, "a body did not read after the apply");
    // The control: the apply reached this player's own body. Without it an unchanged puppet says nothing.
    if (own.mesh.visible || own.visibleMesh.visible)
        return Report(kSettings, Answer::Invalid, "the apply did not hide this player's own body: " + Text(own));
    const bool same = before.mesh == after.mesh && before.visibleMesh == after.visibleMesh;
    Report(kSettings, same ? Answer::Pass : Answer::Fail,
           "host's body before [" + Text(before) + "] after [" + Text(after) + "]; own body after [" + Text(own) +
               "]; hidePlayermodel was " + (back.old ? "1" : "0"));
}

// ---- leg 2: no BeginPlay timer runs on the other player's body -----------------------------------------------------

void TimersLeg(void* body) {
    void* const local = Local();
    if (!body) return Report(kTimers, Answer::Invalid, "no body of the host");
    if (!local) return Report(kTimers, Answer::Invalid, "no local player");
    std::string numbers = "active on the host's body/on this player's own:";
    bool onBody = false, onOwn = false;
    for (const Timer& t : kTimerNames) {
        bool theirs = false, own = false;
        if (!KT::IsActive(body, t.function, theirs) || !KT::IsActive(local, t.function, own))
            return Report(kTimers, Answer::Invalid, "K2_IsTimerActive did not dispatch");
        onBody = onBody || theirs;
        onOwn = onOwn || own;
        numbers += std::string(" ") + t.name + "=" + (theirs ? "1" : "0") + "/" + (own ? "1" : "0");
    }
    // The control for a PASS: the names find armed timers on the body whose graph runs.
    Report(kTimers, onBody ? Answer::Fail : onOwn ? Answer::Pass : Answer::Invalid, numbers);
}

// ---- leg 3: the other body's Mesh slot refreshes its bones off screen ----------------------------------------------

void SlotLeg(void* body) {
    if (!body) return Report(kSlotLeg, Answer::Invalid, "no body of the host");
    uint8_t slot = 0, visibleMesh = 0;
    if (!E::ReadAnimTickOption(PU::GetNativeBodyMeshComponent(body), slot) ||
        !E::ReadAnimTickOption(PU::GetMeshPlayerVisibleComponent(body), visibleMesh))
        return Report(kSlotLeg, Answer::Invalid, "the host's body did not read");
    char numbers[96];
    std::snprintf(numbers, sizeof(numbers), "VisibilityBasedAnimTickOption Mesh=%u mesh_playerVisible=%u", slot,
                  visibleMesh);
    Report(kSlotLeg, slot == 0 ? Answer::Pass : Answer::Fail, numbers);
}

// ---- leg 4: a key released under a modal window over the world -----------------------------------------------------

float Flat(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    const float x = a.X - b.X, y = a.Y - b.Y;
    return std::sqrt(x * x + y * y);
}

bool OpenDialog() {
    ND::Spec spec;
    spec.tag = kDialogTag;
    spec.title = "Engine holes drill";
    spec.body.push_back({"A window of the mod stands over the world."});
    spec.buttons.push_back({"Back", ND::Role::Back, nullptr});
    spec.enterAnswers = false;
    ND::Open(std::move(spec));
    return ND::IsOpen(kDialogTag);
}

void LetGo() {
    ND::Close(kDialogTag);
    GW::PostKeyUp(kWalkKey);
}

// The leg's end, on every path: the window closed and the key released once more.
void EndHeld(Answer a, const std::string& numbers) {
    LetGo();
    Report(kHeld, a, numbers);
    Go(Step::Send);
}

void HeldSub(int sub) {
    g.held.sub = sub;
    g.held.at = Now();
}

void HeldTick() {
    Held& h = g.held;
    void* const local = Local();
    ue_wrap::FVector at;
    if (!local || !E::TryGetActorLocation(local, at)) return EndHeld(Answer::Invalid, "no local player");
    char numbers[200];
    switch (h.sub) {
    case 0:
        if (ND::IsOpen()) return EndHeld(Answer::Invalid, "a dialog of the mod is already up");
        h.start = at;
        if (!GW::PostKeyDown(kWalkKey)) return EndHeld(Answer::Invalid, "the game window was not found to post to");
        HeldSub(1);
        return;
    case 1:
        h.walked = Flat(h.start, at);
        if (h.walked >= kWalkCm) {
            if (!OpenDialog()) return EndHeld(Answer::Invalid, "the window could not be queued");
            HeldSub(2);
        } else if (Late(h.at, kEventBoundMs)) {
            std::snprintf(numbers, sizeof(numbers), "W held walked %.0f cm of %.0f", h.walked, kWalkCm);
            EndHeld(Answer::Invalid, numbers);
        }
        return;
    case 2: {
        if (!ND::IsShown()) {
            if (Late(h.at, kEventBoundMs)) EndHeld(Answer::Invalid, "the window never stood");
            return;
        }
        void* const pc = E::GetController(local);
        bool cursor = false;
        if (!pc || !IM::CursorShown(pc, cursor) || !cursor)
            return EndHeld(Answer::Invalid, "the window over the world did not take the input (no cursor)");
        if (!E::TryGetWorldTimeSeconds(h.t0)) return EndHeld(Answer::Invalid, "the game clock did not read");
        h.release = at;
        h.walked = Flat(h.start, at);
        if (!GW::PostKeyUp(kWalkKey)) return EndHeld(Answer::Invalid, "the release could not be posted");
        HeldSub(3);
        return;
    }
    default: {
        float now = 0.f;
        if (!E::TryGetWorldTimeSeconds(now)) return EndHeld(Answer::Invalid, "the game clock did not read");
        const float since = now - h.t0;
        if (!h.haveMid) {
            if (since >= kTailSec) {
                h.haveMid = true;
                h.mid = at;
                h.midAt = since;
            }
        } else {
            ue_wrap::FVector input;
            if (!E::TryGetLastMovementInput(local, input))
                return EndHeld(Answer::Invalid, "the movement input did not read");
            h.input = (std::max)(h.input, std::sqrt(input.X * input.X + input.Y * input.Y));
            // A full second past the middle reading, so one long frame cannot close the window on itself.
            if (since >= kReadSec && since >= h.midAt + (kReadSec - kTailSec)) {
                const float tail = Flat(h.mid, at);
                std::snprintf(numbers, sizeof(numbers),
                              "walked %.0f cm before the release; after it %.0f cm in the first %.2f s, then %.0f cm "
                              "in the next %.2f s, movement input %.2f",
                              h.walked, Flat(h.release, h.mid), h.midAt, tail, since - h.midAt, h.input);
                if (tail > kStillCm) return EndHeld(Answer::Fail, numbers);
                if (h.input > 0.01f)
                    return EndHeld(Answer::Invalid,
                                   std::string("still pushing but not moving (something in the way): ") + numbers);
                return EndHeld(Answer::Pass, numbers);
            }
        }
        if (Late(h.at, kQuitBoundMs)) EndHeld(Answer::Invalid, "the game clock did not run through the reading");
        return;
    }
    }
}

// ---- leg 5: the game's own Exit ------------------------------------------------------------------------------------

// Runs the body the game's Exit runs; the pause menu holds its confirm widget. Without it, the call that body makes.
bool RunExit() {
    void* const menu = ue_wrap::ui_menu::PauseMenu();
    void* confirm = nullptr;
    if (menu) {
        const int32_t off = R::FindPropertyOffset(R::ClassOf(menu), L"umg_exitConfirm");
        if (off >= 0) confirm = *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(menu) + off);
    }
    void* const yes =
        confirm && R::IsLive(confirm) ? R::FindFunction(R::ClassOf(confirm), kYesBody) : nullptr;
    if (yes) {
        UE_LOGI("engine-holes: exit running the Yes button's body of the pause menu's ui_exitConfirm widget");
        ue_wrap::log::Flush();
        ue_wrap::ParamFrame frame(yes);
        return ue_wrap::Call(confirm, frame);
    }
    void* const cdo = R::FindClassDefaultObject(L"KismetSystemLibrary");
    void* const cls = R::FindClass(L"KismetSystemLibrary");
    void* const quit = cls ? R::FindFunction(cls, L"QuitGame") : nullptr;
    void* const context = E::GetWorldContext();
    if (!cdo || !quit || !context) return false;
    UE_LOGW("engine-holes: exit found no confirm widget (menu=%p confirm=%p), calling QuitGame itself", menu, confirm);
    ue_wrap::log::Flush();
    ue_wrap::ParamFrame frame(quit);
    frame.Set<void*>(L"WorldContextObject", context);
    frame.Set<void*>(L"SpecificPlayer", nullptr);
    frame.Set<uint8_t>(L"QuitPreference", 0);   // EQuitPreference::Quit
    frame.Set<bool>(L"bIgnorePlatformRestrictions", false);
    return ue_wrap::Call(cdo, frame);
}

void NoExit(coop::net::Session& s, const char* why) {
    Report(kExit, Answer::Invalid, why);
    DM::Send(s, kMarker, kNoExit);
    Go(Step::Done);
}

void GuestTick(coop::net::Session& s) {
    switch (g.step) {
    case Step::Start:
        // Both worlds ready (the host's word), this one settled and its cover gone.
        if (DM::Last(kMarker) != kGo || !DP::ClientSettled() || ui::join_cover::Up()) return;
        Go(Step::Body);
        return;
    case Step::Body: {
        void* const body = HostBody();
        if (!body && !Late(g.at, kEventBoundMs)) return;
        SettingsLeg(body);
        TimersLeg(body);
        SlotLeg(body);
        g.held = Held{};
        Go(Step::Held);
        return;
    }
    case Step::Held:
        HeldTick();
        return;
    case Step::Send: {
        uint32_t word = kResults;
        for (int leg = 0; leg < kExit; ++leg) word |= static_cast<uint32_t>(g.answers[leg]) << (2 * leg);
        if (DM::Send(s, kMarker, word)) Go(Step::AwaitAck);
        else if (Late(g.at, kEventBoundMs)) NoExit(s, "the results could not be sent to the host");
        return;
    }
    case Step::AwaitAck:
        // The host has the results: a slot's queued messages die with its close, so the quit waits for this word.
        if (DM::Last(kMarker) == kAck) {
            if (!RunExit()) return NoExit(s, "neither the Yes body nor QuitGame could be called");
            Go(Step::Exiting);
        } else if (Late(g.at, kPeerBoundMs)) {
            NoExit(s, "the host never took the results");
        }
        return;
    case Step::Exiting:
        if (Late(g.at, kQuitBoundMs)) NoExit(s, "the game did not quit");
        return;
    default:
        return;
    }
}

// ---- the host ------------------------------------------------------------------------------------------------------

// The one verdict: a leg that failed wins, then a leg that was not measured.
void Verdict() {
    bool failed = false, unmeasured = false;
    for (const Answer a : g.answers) {
        failed = failed || a == Answer::Fail;
        unmeasured = unmeasured || a == Answer::Invalid || a == Answer::None;
    }
    const RV::Outcome how = failed ? RV::Outcome::Fail : unmeasured ? RV::Outcome::Invalid : RV::Outcome::Pass;
    RV::Say(kVerdict, how, "settings=%s timers=%s slot=%s held=%s exit=%s", Word(g.answers[kSettings]),
            Word(g.answers[kTimers]), Word(g.answers[kSlotLeg]), Word(g.answers[kHeld]), Word(g.answers[kExit]));
    Go(Step::Done);
}

void Unjudged(const char* why) {
    Report(kExit, Answer::Invalid, why);
    Verdict();
}

// The guest's slot is empty: the transport's own end reason, read from the line the close logged.
void JudgeClose() {
    const unsigned long long ms = Now() - g.resultsAt;
    std::string line;
    if (!DP::LineSince(g.mark, "net: peer slot 1 closed (", line))
        return Unjudged("the guest's slot emptied with no close line");
    const size_t at = line.find("end=");
    if (at == std::string::npos) return Unjudged("the close line names no end reason");
    const coop::net::EndReason why = coop::net::FromTransportEnd(std::atoi(line.c_str() + at + 4));
    const bool left = why == coop::net::EndReason::LeftSession;
    const bool lost = why >= coop::net::EndReason::kTransportFirst && why <= coop::net::EndReason::kTransportLast;
    char numbers[320];
    std::snprintf(numbers, sizeof(numbers), "%s [%s] %llu ms after the guest's marker: %.200s",
                  left ? "left" : lost ? "lost connection" : "neither left nor a lost connection",
                  coop::net::Describe(why).id, ms, line.c_str() + at);
    Report(kExit, left ? Answer::Pass : lost ? Answer::Fail : Answer::Invalid, numbers);
    Verdict();
}

void HostTick(coop::net::Session& s) {
    switch (g.step) {
    case Step::Start:
        if (!s.IsSlotWorldReady(kGuestSlot) || !DM::SendToSlot(s, kGuestSlot, kMarker, kGo)) return;
        UE_LOGI("engine-holes: host sent go to the guest in slot %d", kGuestSlot);
        Go(Step::AwaitResults);
        return;
    case Step::AwaitResults:
        if (DM::Count(kMarker) > g.read) {
            const uint32_t word = DM::TokenAt(kMarker, g.read++);
            if (word == kNoExit) return Unjudged("the guest could not send its results");
            if (!(word & kResults)) return;
            for (int leg = 0; leg < kExit; ++leg) g.answers[leg] = static_cast<Answer>((word >> (2 * leg)) & 3u);
            UE_LOGI("engine-holes: host has the guest's legs settings=%s timers=%s slot=%s held=%s",
                    Word(g.answers[kSettings]), Word(g.answers[kTimers]), Word(g.answers[kSlotLeg]),
                    Word(g.answers[kHeld]));
            g.mark = DP::LogSize();
            g.resultsAt = Now();
            DM::SendToSlot(s, kGuestSlot, kMarker, kAck);
            Go(Step::AwaitClose);
        } else if (!s.IsSlotConnected(kGuestSlot)) {
            Unjudged("the guest left before it reported its legs");
        } else if (Late(g.at, kPeerBoundMs)) {
            Unjudged("the guest never reported its legs");
        }
        return;
    case Step::AwaitClose:
        if (!s.IsSlotConnected(kGuestSlot)) return JudgeClose();
        if (DM::Count(kMarker) > g.read && DM::TokenAt(kMarker, g.read++) == kNoExit)
            return Unjudged("the guest's game did not quit (its own line says why)");
        if (Late(g.at, kCloseBoundMs)) Unjudged("the guest's slot never closed");
        return;
    default:
        return;
    }
}

}  // namespace

void Install() {
    if (On()) DM::Enable();
}

void Tick(coop::net::Session* session) {
    if (!On() || g.step == Step::Done || !session || !session->running()) return;
    if (session->role() == coop::net::Role::Host) HostTick(*session);
    else GuestTick(*session);
}

void OnDisconnect() {
    if (g.step != Step::Held) return;
    LetGo();
    Report(kHeld, Answer::Invalid, "the session ended under the leg");
    Go(Step::Done);
}

}  // namespace coop::dev::engine_holes_drill
