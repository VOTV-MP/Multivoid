// coop/dev/pc_parts_drill_host.cpp -- the run arm's host: it names each step, acts in its own, judges what only it can
// read and ends the run; see coop/dev/pc_parts_drill.h.

#include "pc_parts_drill_detail.h"

#include "coop/dev/director/aimed_grab.h"  // Grabbing
#include "coop/dev/game_window.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_drive_host.h"  // ContextOf: whether a part's row is open
#include "coop/props/prop_drive_stream.h"  // IsParked: a guest's row moves a part here
#include "coop/props/prop_snapshot.h"
#include "coop/props/remote_prop.h"  // IsActorUnderAnyDrive
#include "coop/props/remover_request.h"  // AnsweredFor
#include "coop/save/join_window_baseline.h"  // IsLateWindowOpen
#include "coop/session/net_pump.h"           // SubscribeSlotDeparted

#include "ue_wrap/actors/prop.h"  // GetStaticMesh
#include "ue_wrap/core/log.h"
#include "ue_wrap/devices/laptop.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"  // IsActorRootSimulatingPhysics, ReadActorRootBodyAwake
#include "ue_wrap/engine/engine_physics.h"  // WakeComponentBodies, SetComponentLinearVelocity

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <string>

namespace coop::dev::pc_parts_drill::detail::host {
namespace {

namespace E  = ue_wrap::engine;
namespace L  = ue_wrap::laptop;
namespace PD = coop::prop_drive_host;
namespace RR = coop::remover_request;
namespace RV = coop::rig_verdict;
using Reason = coop::net::RemoverReason;

constexpr float kFellCm = 20.f;  // a mouse this far below the hand that held it is a free body
constexpr float kMovedCm = 20.f;    // a carry or a throw moved the part at least this far
// The alone step's case starts its reset farther from home than this. No farther is asked: the game ties the case to the
// computer with a cable's constraint, which pulls a let-go one back.
constexpr float kCarriedOffCm = 30.f;
constexpr int   kAwakeStillTicks = 90;     // the mouse step: the mouse stood still this long, reading awake
constexpr uint64_t kRowCloseMs = 3000;     // and its row is watched this long for a close before the client is told to act
constexpr float kKickCmS = 150.f, kKickUpCmS = 250.f;  // the woken arm's keyboard flies away from the host's player and up
constexpr uint32_t kReasons = static_cast<uint32_t>(Reason::Count);
constexpr const char* kReasonName[] = {"Removed", "NotReady", "Gone", "Unsupported",
                                       "NoRight", "Held",     "OutOfSight", "Failed"};
static_assert(sizeof(kReasonName) / sizeof(kReasonName[0]) == kReasons, "a name for each RemoverReason");

Step     g_step = Step::Measure;
int      g_phase = 0;
uint64_t g_since = 0;
bool     g_ready = false;
uint32_t g_acted = 0;     // the last step the client said it acted in
uint32_t g_judged = 0;    // the last step the client judged
bool     g_same = false;
bool     g_judging = false;
bool     g_viewSent = false;
coop::dev::drill_ground::Settle g_mouse;  // the mouse step: the mouse's own stillness
Act      g_act;
Rest     g_rest;
ue_wrap::FVector g_home[kParts];
uint32_t g_reached = 0;     // the parts that stood home at any moment since a reset was asked
uint32_t g_guestMoved = 0;  // and those of them a guest's stream has moved since
std::wstring     g_keys[kParts];
// Read before the client is told to press its remover: the host's answers to it per reason, and the host's keyboard.
uint32_t g_answered[kReasons] = {};
ue_wrap::CachedObjRef g_keyboard;
uint32_t g_keyboardEid = 0;
int      g_round = 0;              // the resets and rest arms: resets judged alike
constexpr uint64_t kSleepMs = 10000;
uint64_t g_restedAt = 0;           // when the host's five first stood still in this phase, 0 before
int      g_closedRounds = 0;       // the rest arm: those of them whose rows had closed by the judging
ue_wrap::FVector g_leftAt{};       // the host's mouse in the guest's hand, last read before the guest was gone
bool     g_guestDeparted = false;  // the guest's whole departure ran: their puppet, then every lane's own end
ue_wrap::FVector g_wokeFrom{};     // the woken arm: the host's keyboard when its body was set moving
uint8_t          g_wokeGen = 0;    // and the generation of the last row opened on it before that
bool             g_wokeRow = false;  // a row of the part wake's opened on it since

void Phase(int p) {
    g_phase = p;
    g_since = ::GetTickCount64();
    g_restedAt = 0;
    g_rest.Restart();
}

void Next(Step s) {
    g_step = s;
    g_acted = g_judged = 0;
    g_judging = false;
    Phase(0);
    UE_LOGI("pc-parts-drill: host step %s", NameOf(s));
}

void Overdue(const char* what, uint64_t boundMs = BoundMs()) {
    if (::GetTickCount64() - g_since > boundMs)
        Finish(RV::Outcome::Invalid, "step %s: %s did not come", NameOf(g_step), what);
}

// Whether no part has a row open.
bool RowsClosed() {
    for (int i = 0; i < kParts; ++i) {
        Part p;
        if (ReadPart(i, p) && PD::ContextOf(p.actor, p.eid).open) return false;
    }
    return true;
}

// The client compares its copies once these rest.
void Judge() {
    g_judging = true;
    g_viewSent = false;
    Phase(g_phase);
}

void StepPassed(const char* what) { UE_LOGI("pc-parts-drill: run PASS: %s: %s", NameOf(g_step), what); }

void TickJudge(coop::net::Session& s) {
    if (!g_viewSent) {
        if (!g_rest.Tick()) return Overdue("the rest of the host's copies", RestMs());
        // The five fall asleep a second or two after they stand still, or not for minutes: they are given a while to, and
        // the round is judged either way, by the lock at rest or by the rows.
        const bool home = ArmNow() == Arm::Rest && g_step == Step::ClientResets;
        if (g_restedAt == 0) g_restedAt = ::GetTickCount64();
        if (home && !RowsClosed() && ::GetTickCount64() - g_restedAt < kSleepMs) return;
        if (!SendView(s)) return Finish(RV::Outcome::Invalid, "step %s: a part does not read", NameOf(g_step));
        uint32_t closed = 0;
        if (home) {
            if (RowsClosed()) {
                ++g_closedRounds;
                closed = kRowsClosedBit;
            } else {
                SaySpeeds("home with a row still open");  // which body the game keeps awake
            }
        }
        SendWord(s, Word::Judge, static_cast<uint32_t>(g_step) | closed);
        g_viewSent = true;
        g_since = ::GetTickCount64();
        return;
    }
    if (g_judged != static_cast<uint32_t>(g_step)) return Overdue("the client's judgement", PeerMs());
    if (!g_same)
        return Finish(RV::Outcome::Fail, "step %s: the client's copies are not the host's", NameOf(g_step));
    StepPassed("the client's copies are the host's");
    if (ArmNow() == Arm::Rest) {
        if (g_step == Step::ClientResets && ++g_round == kRestRounds) {
            if (g_closedRounds == 0)
                return Finish(RV::Outcome::Invalid, "the host's rows closed after none of the %d resets", kRestRounds);
            return Finish(RV::Outcome::Pass,
                          "every part put down or thrown rested alike in each of %d rounds, and in %d the lock held the five "
                          "with no row", kRestRounds, g_closedRounds);
        }
        // The guest has the mouse before the keyboard's carry, whose cable pulls it off the desk to where no aim finds it.
        return Next(g_step == Step::HostCase        ? Step::ClientCarries
                    : g_step == Step::ClientCarries ? Step::ClientThrows
                    : g_step == Step::ClientThrows  ? Step::HostCarries
                    : g_step == Step::HostCarries   ? Step::ClientResets
                                                    : Step::HostCase);
    }
    if (ArmNow() == Arm::Held) return Next(Step::HostCase);
    if (ArmNow() == Arm::Woken) {
        if (g_step == Step::Measure) return Next(Step::HostWakes);
        if (!g_wokeRow)
            return Finish(RV::Outcome::Fail, "step %s: the copies agree but no row was opened for the woken keyboard",
                          NameOf(g_step));
        return Finish(RV::Outcome::Pass, "a row was opened on the woken keyboard and both copies agree at rest");
    }
    if (ArmNow() != Arm::Resets) return Next(static_cast<Step>(static_cast<uint8_t>(g_step) + 1));
    if (g_step == Step::HostCase) return Next(Step::ClientResets);
    if (g_step == Step::ClientResets && ++g_round == kResetRounds)
        return Finish(RV::Outcome::Pass, "the copies were the host's after each of %d resets", kResetRounds);
    Next(Step::HostCase);
}

void StartAct(Act::Kind kind, int part);

// The part of the act is hidden on every side, as by another part that lies before it: the next of the four takes its place.
bool CarryAnother() {
    constexpr int kOrder[] = {kKeyboard, kZip, kSpeaker, kCase};
    const int* const at = std::find(std::begin(kOrder), std::end(kOrder), g_act.PartIndex());
    if (!g_act.Hidden() || at == std::end(kOrder) || at + 1 == std::end(kOrder)) return false;
    UE_LOGI("pc-parts-drill: %ls is hidden on every side, the host carries %ls in its place", L::PartComponent(*at),
            L::PartComponent(at[1]));
    StartAct(Act::Kind::Carry, at[1]);
    return true;
}

// The host's own act, then its rest; true once both are done, `moved` how far the part ended from where it began. `any`: the
// act may be another part's when its own is hidden.
bool ActedHere(float* moved, bool any = false) {
    if (g_phase == 1) {
        const Act::State st = g_act.Tick();
        if (st == Act::State::Failed && any && CarryAnother()) return false;
        if (st == Act::State::Failed)
            Finish(RV::Outcome::Invalid, "step %s: %s", NameOf(g_step), g_act.Why());
        else if (st == Act::State::Done) Phase(2);
        else Overdue("the host's act");
        return false;
    }
    if (!g_rest.Tick()) {
        Overdue("the rest after the host's act", RestMs());
        return false;
    }
    Part p;
    if (!ReadPart(g_act.PartIndex(), p)) {
        Finish(RV::Outcome::Invalid, "step %s: the part does not read", NameOf(g_step));
        return false;
    }
    *moved = Cm(p.at, g_act.From());
    UE_LOGI("pc-parts-drill: host moved %ls %.0f cm", L::PartComponent(g_act.PartIndex()), *moved);
    return true;
}

void StartAct(Act::Kind kind, int part) {
    g_act.Begin(kind, part);
    Phase(1);
}

void TickMeasure(coop::net::Session& s) {
    if (g_phase == 0) {   // the join is the rig's to bound
        if (g_ready && s.IsSlotWorldReady(1) && coop::prop_snapshot::IsBracketClosed(1) &&
            !coop::join_window_baseline::IsLateWindowOpen(1))
            Phase(1);
        return;
    }
    if (!g_rest.Tick()) return Overdue("the rest of the five before the first step");
    for (int i = 0; i < kParts; ++i) {
        Part p;
        if (!ReadPart(i, p)) return Finish(RV::Outcome::Invalid, "%ls does not read", L::PartComponent(i));
        g_home[i] = p.at;
        g_keys[i] = p.key;
    }
    SayMeasure("host");
    Judge();
}

// The client acts and says so; then both copies are compared.
void TickClientActs(coop::net::Session& s) {
    if (g_phase == 0) {
        SendWord(s, Word::Act, static_cast<uint32_t>(g_step));
        Phase(1);
    } else if (g_acted == static_cast<uint32_t>(g_step)) {
        Judge();
    } else {
        Overdue("the client's act", PeerMs());
    }
}

void TickHostCarries(int part) {
    float moved = 0.f;
    if (g_phase == 0) return StartAct(Act::Kind::Carry, part);
    if (!ActedHere(&moved)) return;
    if (moved < kMovedCm)
        return Finish(RV::Outcome::Invalid, "the host's carry moved %ls %.0f cm", L::PartComponent(part), moved);
    Judge();
}

// The held arm: the case stays in the host's hand, which keeps the rows of what is tied to it open, and the client takes the
// mouse and walks off with it.
void TickHeld(coop::net::Session& s) {
    if (g_phase == 0) return StartAct(Act::Kind::HoldClear, kCase);
    if (g_phase == 1) {
        const Act::State st = g_act.Tick();
        if (st == Act::State::Failed) return Finish(RV::Outcome::Invalid, "step %s: %s", NameOf(g_step), g_act.Why());
        if (st != Act::State::Done) return Overdue("the host's act");
        SendWord(s, Word::Act, static_cast<uint32_t>(Step::ClientCarries));
        return Phase(2);
    }
    // The drill does not let the case go, so with an empty hand the arm has not measured what it asks. The window's state is
    // said because a press that was not the drill's once threw the case; the game also drops a held thing pulled too far off.
    void* const me = coop::players::Registry::Get().Local();
    Part box;
    if (!me || !ReadPart(kCase, box) || coop::director::Grabbing(me) != box.actor) {
        const HWND win = coop::dev::game_window::GameWindow();
        return Finish(RV::Outcome::Invalid, "the host's hand lost the case and the drill did not let it go: its window is %s, "
                      "%s real input, the left button is %s", win && ::GetForegroundWindow() == win ? "in front" : "not in front",
                      win && ::IsWindowEnabled(win) ? "takes" : "takes no",
                      (::GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0 ? "down" : "up");
    }
    if (g_acted != static_cast<uint32_t>(Step::ClientCarries)) return Overdue("the client's act");
    Finish(RV::Outcome::Pass, "the client took the mouse out of an open row while the host held the case");
}

// The woken arm: the keyboard rests with no row, and the host's body is set moving with no hand and no claim, as a thing
// thrown at it or a support that leaves wakes it. The velocity is as prop_syncer_drill's kick, so it lands elsewhere.
void TickHostWakes() {
    Part p;
    if (!ReadPart(kKeyboard, p))
        return Finish(RV::Outcome::Invalid, "step %s: the keyboard does not read", NameOf(g_step));
    const PD::DriveContext drive = PD::ContextOf(p.actor, p.eid);
    if (g_phase == 0) {
        if (drive.open) return Overdue("the close of the keyboard's row");
        void* const me = coop::players::Registry::Get().Local();
        ue_wrap::FVector at{};
        if (!me || !E::TryGetActorLocation(me, at))
            return Finish(RV::Outcome::Invalid, "step %s: the player does not read", NameOf(g_step));
        float dx = p.at.X - at.X, dy = p.at.Y - at.Y;
        const float len = std::hypot(dx, dy);
        if (len < 1.f) { dx = 1.f; dy = 0.f; } else { dx /= len; dy /= len; }
        void* const mesh = ue_wrap::prop::GetStaticMesh(p.actor);
        if (!E::WakeComponentBodies(mesh) || !E::SetComponentLinearVelocity(mesh, dx * kKickCmS, dy * kKickCmS, kKickUpCmS))
            return Finish(RV::Outcome::Invalid, "step %s: the keyboard took no velocity", NameOf(g_step));
        g_wokeGen = drive.gen;
        g_wokeFrom = p.at;
        UE_LOGI("pc-parts-drill: woken: the host set its keyboard moving from (%.1f,%.1f,%.1f) with no hand", p.at.X, p.at.Y,
                p.at.Z);
        return Phase(1);
    }
    if (!g_rest.Tick()) return Overdue("the rest of the woken keyboard", RestMs());
    const float moved = Cm(p.at, g_wokeFrom);
    if (moved < kMovedCm)
        return Finish(RV::Outcome::Invalid, "step %s: the velocity moved the host's keyboard %.0f cm", NameOf(g_step), moved);
    PD::CoastCause cause{};
    g_wokeRow = drive.gen != g_wokeGen && PD::LastOpenCause(p.eid, cause) && cause == PD::CoastCause::Woken;
    UE_LOGI("pc-parts-drill: woken: the host's keyboard moved %.0f cm, a row %s for it", moved,
            g_wokeRow ? "was opened" : "was not opened");
    Judge();
}

// From the client's reset to its grab the mouse's body is kept awake, as one that leans on another stays by itself for a
// minute or more: the row the reset opened is then closed on an awake body or, in the red, never. False when the mouse does
// not read (the drill has finished).
bool KeepMouseAwake() {
    Part mouse;
    if (!ReadPart(kMouse, mouse)) {
        Finish(RV::Outcome::Invalid, "step %s: the mouse does not read", NameOf(g_step));
        return false;
    }
    ue_wrap::engine::WakeComponentBodies(ue_wrap::prop::GetStaticMesh(mouse.actor));
    return true;
}

void ResetAsked() { g_reached = g_guestMoved = 0; }

void NoteReached() {
    for (int i = 0; i < kParts; ++i) {
        Part p;
        if (!ReadPart(i, p)) continue;
        if (Cm(p.at, g_home[i]) <= kHomeCm) g_reached |= Bit(i);
        if ((g_reached & Bit(i)) &&
            (coop::prop_drive_stream::IsParked(p.actor) || coop::remote_prop::IsActorUnderAnyDrive(p.actor)))
            g_guestMoved |= Bit(i);
    }
}

// A reset puts each part home and leaves it to the host's own physics, which now and then tips the case off its place: a
// host alone sees that too (the alone arm). So each part must have stood home and no guest may have moved it since; where
// it rests is said, and is the copies' to match. The part of `skipMask`, in the guest's hand, is left out.
bool JudgeReset(uint32_t skipMask) {
    for (int i = 0; i < kParts; ++i) {
        if (skipMask & Bit(i)) continue;
        const bool reached = (g_reached & Bit(i)) != 0;
        if (reached && !(g_guestMoved & Bit(i))) continue;
        Finish(RV::Outcome::Fail, "step %s: %s the host's %ls %s", NameOf(g_step),
               reached ? "a guest moved" : "the reset never put", L::PartComponent(i),
               reached ? "after the reset had put it home" : "home");
        return false;
    }
    char why[200];
    const bool home = Home(g_home, skipMask, why, sizeof(why));
    UE_LOGI("pc-parts-drill: at rest after the reset: %s", home ? "every part is home" : why);
    return true;
}

void TickClientResets(coop::net::Session& s) {
    if (g_phase == 0) {
        SaySpeeds("before the reset");
        ResetAsked();
        SendWord(s, Word::Act, static_cast<uint32_t>(g_step));
        Phase(1);
    } else if (g_phase == 1) {
        // The client's request is ahead of its answer on the ordered stream, and its run opens drives: the rest that
        // follows covers both.
        // Where the parts stand counts from here, the reset asked and run: one that stood home before it proves nothing.
        if (g_acted != static_cast<uint32_t>(g_step)) return Overdue("the client's reset");
        NoteReached();
        Phase(2);
    } else {
        NoteReached();
        if (!g_rest.Tick()) return Overdue("the rest after the client's reset", RestMs());
        if (!JudgeReset(0)) return;
        Judge();
    }
}

// The client presses its remover on its keyboard. The host's answer is read off the lane's own counts, one for each
// RemoverResult it sends: the client has no reader of that message but its notice.
void TickClientRemoves(coop::net::Session& s) {
    if (g_phase == 0) {
        Part p;
        if (!ReadPart(kKeyboard, p))
            return Finish(RV::Outcome::Invalid, "step %s: the keyboard does not read", NameOf(g_step));
        g_keyboard.Set(p.actor);
        g_keyboardEid = p.eid;
        for (uint32_t r = 0; r < kReasons; ++r) g_answered[r] = RR::AnsweredFor(1, static_cast<Reason>(r));
        SendWord(s, Word::Act, static_cast<uint32_t>(g_step));
        Phase(1);
        return;
    }
    uint32_t r = 0;
    while (r < kReasons && RR::AnsweredFor(1, static_cast<Reason>(r)) == g_answered[r]) ++r;
    if (r == kReasons) return Overdue("the host's answer to the client's remover");
    Part p;
    const bool stands = g_keyboard.Alive() && ReadPart(kKeyboard, p) && p.actor == g_keyboard.Raw() &&
                        p.key == g_keys[kKeyboard] && p.eid == g_keyboardEid;
    if (r != static_cast<uint32_t>(Reason::Unsupported) || !stands)
        return Finish(RV::Outcome::Fail, "step %s: the remover on the keyboard was answered %s and the host's keyboard %s",
                      NameOf(g_step), kReasonName[r], stands ? "stands" : "is gone or changed");
    StepPassed("the remover was refused and the host's keyboard stands under its key and id");
    Next(Step::HostResets);
}

// The mouse step's staging: the client's act is asked with the host's places ahead of it.
void AskGrab(coop::net::Session& s) {
    if (!SendView(s)) return Finish(RV::Outcome::Invalid, "step %s: a part does not read", NameOf(g_step));
    SendWord(s, Word::Act, static_cast<uint32_t>(g_step));
    Phase(5);
}

// The client takes the still, awake mouse with the host's row on it open.
void TickHostResets(coop::net::Session& s) {
    float moved = 0.f;
    Part mouse;
    if (g_acted != static_cast<uint32_t>(g_step) && !ReadPart(kMouse, mouse)) return;
    switch (g_phase) {
    case 0:  // something for the reset to put back
        return StartAct(Act::Kind::Carry, kKeyboard);
    case 1:
    case 2:
        if (!ActedHere(&moved, /*any=*/true)) return;
        if (moved < kMovedCm)
            return Finish(RV::Outcome::Invalid, "the host's carry moved %ls %.0f cm", L::PartComponent(g_act.PartIndex()), moved);
        coop::dev::drill_ground::Restart(g_mouse);
        Phase(3);
        return;
    case 3:  // the precondition: still, and reading awake
        if (!coop::dev::drill_ground::Stable(g_mouse, mouse.at, ue_wrap::engine::ReadActorRootBodyAwake(mouse.actor) == 1,
                                             kAwakeStillTicks))
            return Overdue("a mouse that stands still and reads awake");
        Phase(4);
        return;
    case 4: {
        const bool open = PD::ContextOf(mouse.actor, mouse.eid).open;
        if (open && ::GetTickCount64() - g_since < kRowCloseMs) return;
        if (!open) return Finish(RV::Outcome::Invalid, "the mouse's row closed as asleep: this step has nothing to measure");
        UE_LOGI("pc-parts-drill: the row stands open on a still, awake mouse");
        return AskGrab(s);
    }
    case 5:
        if (g_acted == static_cast<uint32_t>(g_step)) Phase(6);
        else Overdue("the client's grab of the mouse");
        return;
    case 6: {
        if (!g_rest.Tick()) return Overdue("the rest with the mouse in the client's hand", RestMs());
        if (!L::CallResetParts(L::Instance()))
            return Finish(RV::Outcome::Invalid, "the host's reset did not run");
        ResetAsked();
        NoteReached();
        UE_LOGI("pc-parts-drill: host reset the computer with the mouse in the client's hand");
        Phase(7);
        return;
    }
    default: {
        NoteReached();
        if (!g_rest.Tick()) return Overdue("the rest after the host's reset", RestMs());
        if (!JudgeReset(HandRed() ? 0u : Bit(kMouse))) return;
        Judge();
        return;
    }
    }
}

void TickGuestLeaves(coop::net::Session& s) {
    if (g_phase == 0) {
        g_guestDeparted = false;
        if (!coop::net_pump::SubscribeSlotDeparted([](int slot, const std::string&) { g_guestDeparted |= slot == 1; }))
            return Finish(RV::Outcome::Invalid, "the guest's departure cannot be heard");
        SendWord(s, Word::Leave, 0);
        Phase(1);
        return;
    }
    if (g_phase == 1) {
        Part held;
        if (ReadPart(kMouse, held)) g_leftAt = held.at;
        if (g_guestDeparted) Phase(2);
        else Overdue("the client's leave");
        return;
    }
    for (int i = 0; i < kParts; ++i) {
        Part p;
        if (!ReadPart(i, p))
            return Finish(RV::Outcome::Fail, "%ls is gone after the guest left", L::PartComponent(i));
        if (KeyTag(p.key) == 0 || p.key != g_keys[i])
            return Finish(RV::Outcome::Fail, "%ls holds key '%ls' after the guest left (was '%ls')",
                          L::PartComponent(i), p.key.c_str(), g_keys[i].c_str());
    }
    // The departure ends the leaver's hold, so a hold that outlived it never ends. A copy that is no free body hangs
    // where it is and reads as still, so it is no rest.
    Part mouse;
    if (!ReadPart(kMouse, mouse)) return Finish(RV::Outcome::Fail, "the mouse is gone after the guest left");
    if (coop::remote_prop::IsActorUnderAnyDrive(mouse.actor))
        return Finish(RV::Outcome::Fail, "the mouse is still under the leaver's hand drive");
    // On the floor a stretched cable can draw it along for longer than any bound, so its fall ends the wait too.
    if (!ue_wrap::engine::IsActorRootSimulatingPhysics(mouse.actor)) g_rest.Restart();
    const bool fell = g_leftAt.Z - mouse.at.Z >= kFellCm;
    if (!g_rest.Tick() && !fell) return Overdue("the host's mouse's fall or rest after the leave", RestMs());
    UE_LOGI("pc-parts-drill: after the leave the mouse fell %.0f cm", g_leftAt.Z - mouse.at.Z);
    StepPassed("the mouse is a free body again and the five keep their keys");
    Next(Step::AloneResets);
}

void TickAloneResets() {
    float moved = 0.f;
    if (g_phase == 0) return StartAct(Act::Kind::Carry, kCase);
    if (g_phase < 3) {
        if (!ActedHere(&moved)) return;
        Part p;
        if (!ReadPart(kCase, p) || Cm(p.at, g_home[kCase]) <= kCarriedOffCm)
            return Finish(RV::Outcome::Invalid, "the carry did not take the case more than %.0f cm from home",
                          kCarriedOffCm);
        if (!L::CallResetParts(L::Instance()))
            return Finish(RV::Outcome::Invalid, "the host's reset did not run");
        ResetAsked();
        NoteReached();
        Phase(3);
        return;
    }
    NoteReached();
    if (!g_rest.Tick()) return Overdue("the rest after the reset", RestMs());
    if (!JudgeReset(0)) return;
    StepPassed("the reset put all five home");
    Finish(RV::Outcome::Pass, "every step held");
}

}  // namespace

void Tick(coop::net::Session& s) {
    // Ahead of the judging, which lasts seconds: a mouse left alone that long falls asleep. The rest arm leaves it be.
    if (ArmNow() != Arm::Rest && g_step >= Step::ClientResets && g_step <= Step::HostResets &&
        g_acted != static_cast<uint32_t>(Step::HostResets) && !KeepMouseAwake())
        return;
    if (ArmNow() == Arm::Resets) WatchStack();
    if (ArmNow() == Arm::Rest) WatchWakes();
    if (g_judging) return TickJudge(s);
    switch (g_step) {
    case Step::Measure:       return TickMeasure(s);
    case Step::ClientCarries:
    case Step::ClientThrows:  return TickClientActs(s);
    case Step::HostCarries:   return TickHostCarries(kKeyboard);
    case Step::HostCase:      return ArmNow() == Arm::Held ? TickHeld(s) : TickHostCarries(kCase);
    case Step::ClientResets:  return TickClientResets(s);
    case Step::ClientRemoves: return TickClientRemoves(s);
    case Step::HostResets:    return TickHostResets(s);
    case Step::GuestLeaves:   return TickGuestLeaves(s);
    case Step::AloneResets:   return TickAloneResets();
    case Step::Late:          return;
    case Step::HostWakes:     return TickHostWakes();
    }
}

void OnWord(Word word, uint32_t arg) {
    if (word == Word::Ready) g_ready = true;
    else if (word == Word::Acted) g_acted = arg;
    else if (word == Word::Judged) {
        g_judged = arg >> 1;
        g_same = (arg & 1) != 0;
    }
}

}  // namespace coop::dev::pc_parts_drill::detail::host
