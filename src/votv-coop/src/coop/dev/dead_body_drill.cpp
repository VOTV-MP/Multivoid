// coop/dev/dead_body_drill.cpp -- see coop/dev/dead_body_drill.h.
//
// The words ride the drill marker, one token each: the word in the low byte, the sender's slot above it. A client's marker
// reaches the host only, so the host passes on to every client what a viewer needs: that slot 1 lies, is upright, is dead or
// stands. A verdict is said once, with no step after it.

#include "coop/dev/dead_body_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/body_trace_probe.h"
#include "coop/dev/drill_marker.h"
#include "coop/net/session.h"
#include "coop/player/death_revive.h"
#include "coop/player/players_registry.h"
#include "coop/player/puppet_drive.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_snapshot.h"
#include "coop/save/join_window_baseline.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/actors/puppet.h"
#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_bones.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_player_verbs.h"

#include <windows.h>

#include <atomic>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <string>

namespace coop::dev::dead_body_drill {
namespace {

namespace DM = coop::dev::drill_marker;
namespace E  = ue_wrap::engine;
namespace PL = coop::players;
namespace RV = coop::rig_verdict;

enum class Arm : uint8_t { Off, Green, Red, LifeRed, Late };
// Slot 1's steps: ready to be told, then (green) down and up again, then dead until its revive.
enum class Victim : uint8_t { Arm, Await, GoingDown, Lies, GettingUp, Dead, Done };
// The host's steps: gathering the players, then (green) the down leg and the get-up, (late) the rejoin, then the death.
enum class Stage : uint8_t { Gather, Down, Up, Rejoin, Dead };
enum class View : uint8_t { AwaitDeath, Lying, Rising, Passed };

constexpr const char* kTag = "dead-body";
constexpr int      kVictim = 1;            // the slot that dies
constexpr int      kLate = 2;              // the late arm's guest, who leaves and joins again while slot 1 dies
constexpr int      kStandTicks = 60;       // from the first pose of the standing body to its judgement: the stand settles
constexpr uint64_t kBoundMs = 90000;       // a wait that ends on no event says INVALID after this
constexpr float    kStandHeadCm = 30.f;    // a standing head over the body's middle, at the least

constexpr uint32_t kReady = 1;       // slot 1 to host: its revive can answer a death
constexpr uint32_t kDie = 2;         // host to slot 1
constexpr uint32_t kStanding = 3;    // slot 1 to host, host to every client: revived, neither fallen nor dead
constexpr uint32_t kPassed = 4;      // a viewing client to host
constexpr uint32_t kStoodDead = 5;   // a viewing client to host: FAIL, the body stood while dead
constexpr uint32_t kNotUp = 6;       // a viewing client to host: FAIL, the body did not stand once awake
constexpr uint32_t kUnmeasured = 7;  // a client to host: INVALID, its own line says why
constexpr uint32_t kEnded = 8;       // host to every client: the verdict is said, stop
constexpr uint32_t kDown = 9;        // host to slot 1: lie down, alive
constexpr uint32_t kLies = 10;       // slot 1 to host, host to every client: it lies, alive
constexpr uint32_t kSawDown = 11;    // a viewing client to host: the fall is shown, slot 1 reads alive
constexpr uint32_t kUp = 12;         // host to slot 1: get up
constexpr uint32_t kUpright = 13;    // slot 1 to host, host to every client: it is up
constexpr uint32_t kSawUp = 14;      // a viewing client to host: the body stands again
constexpr uint32_t kDead = 15;       // slot 1 to host, host to every client: killed
constexpr uint32_t kBack = 16;       // host to the late guest: it is in the world again, slot 1 is dead
constexpr uint32_t kSawDead = 17;    // the late guest to host: it reads slot 1 dead and lying
constexpr uint32_t kRelease = 18;    // host to slot 1: the revive may run
constexpr uint32_t kFailed = 19;     // a viewing client to host: FAIL, its own line says why

Arm CurrentArm() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::dead_body_drill);
        return v == "green"      ? Arm::Green
               : v == "red"      ? Arm::Red
               : v == "life_red" ? Arm::LifeRed
               : v == "late"     ? Arm::Late
                                 : Arm::Off;
    }();
    return arm;
}

coop::net::Session* g_session = nullptr;
bool     g_started = false, g_ended = false, g_isHost = false;
uint32_t g_markBase = 0, g_read = 0;
uint64_t g_since = 0;                  // the start of the current wait; 0 = none yet

// SLOT 1
Victim   g_victim = Victim::Arm;
bool     g_downAsked = false, g_upAsked = false, g_die = false;
std::atomic<bool> g_holdsRevive{false};  // the late arm; read off the game thread by the revive's watchdog

// HOST
Stage    g_stage = Stage::Gather;
uint64_t g_hostSince = 0;                // the start of the host's current stage
bool     g_ready = false, g_selfPassed = false, g_backSaid = false, g_released = false;
uint32_t g_viewers = 0, g_answered = 0;  // the viewing clients, and those that passed; a bit per slot
uint32_t g_seen = 0;                     // who reported the current leg; a bit per slot, the host's is bit 0
uint32_t g_leftGen = 0;                  // the late guest's occupancy before it left

// A VIEWER
View     g_view = View::AwaitDeath;
bool     g_stood = false;              // the body's middle was read while slot 1 was alive
float    g_stoodZ = 0.f;
bool     g_standing = false;           // STANDING arrived
int      g_standTicks = -1;            // -1 until this viewer reads slot 1 alive after STANDING, then down to 0
bool     g_lies = false, g_upright = false, g_sawDown = false, g_sawUp = false;
int      g_upTicks = -1;               // -1 until the fall is over after UPRIGHT, then down to 0
bool     g_deadSaid = false, g_judged = false;  // slot 1 said DEAD; this viewer judged the life it reads then
bool     g_firstRead = false, g_firstDead = false, g_back = false;  // the late guest's first read of slot 1

uint32_t Token(uint32_t word) { return word | (static_cast<uint32_t>(PL::Registry::Get().LocalPeerId()) << 8); }

// To the host from a client, to every client from the host.
void Send(uint32_t word) {
    if (g_session && !DM::Send(*g_session, DM::Tag::kDeadBody, Token(word)))
        UE_LOGW("[DEAD-BODY] word %u refused by the send", word);
}

// Nothing runs after this, and the revive is free.
void Stop() {
    g_ended = true;
    g_holdsRevive.store(false, std::memory_order_release);
}

// The verdict said, the other peers told, nothing after it. A client's word goes to the host; the host's is kEnded.
void End(RV::Outcome outcome, uint32_t clientWord, const char* fmt, ...) {
    char buf[300];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    RV::Say(kTag, outcome, "%s", buf);
    Send(g_isHost ? kEnded : clientWord);
    Stop();
}

void Invalid(const char* why) { End(RV::Outcome::Invalid, kUnmeasured, "%s", why); }

// The host's word to one slot; a refused send measures nothing.
bool Tell(int slot, uint32_t word) {
    if (DM::SendToSlot(*g_session, slot, DM::Tag::kDeadBody, Token(word))) return true;
    Invalid("a word to one player was refused by the send");
    return false;
}

bool PastJoin(int slot) {
    return g_session->IsSlotWorldReady(slot) && coop::prop_snapshot::IsBracketClosed(slot) &&
           !coop::join_window_baseline::IsLateWindowOpen(slot);
}

bool ClientMayStart() {
    return coop::net_pump::HasAnnouncedWorldReady() &&
           coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle;
}

void HostMayPass() {
    if (!g_selfPassed || (g_answered & g_viewers) != g_viewers) return;
    int clients = 0;
    for (uint32_t m = g_viewers; m; m &= m - 1) ++clients;
    End(RV::Outcome::Pass, kEnded, "the body lay while dead and stood once awake, on the host and %d viewing client(s)%s",
        clients, CurrentArm() == Arm::Late ? ", slot 2 joined while it lay" : "");
}

void HostNext(Stage stage) {
    g_stage = stage;
    g_seen = 0;
    g_hostSince = g_since = ::GetTickCount64();
}

void SayDie() {
    HostNext(Stage::Dead);
    if (Tell(kVictim, kDie)) UE_LOGI("[DEAD-BODY] the host tells slot %d to die", kVictim);
}

// One viewer reported the current leg; the next step once every viewer has.
void HostSaw(Stage leg, int slot) {
    if (g_stage != leg) return;
    g_seen |= 1u << (slot & 31);
    const uint32_t all = g_viewers | 1u;
    if ((g_seen & all) != all) return;
    if (leg == Stage::Down) {
        HostNext(Stage::Up);
        Tell(kVictim, kUp);
    } else {
        SayDie();
    }
}

// The late guest reads the body: slot 1 may wake.
void HostRelease() {
    if (g_released) return;
    g_released = true;
    g_since = g_hostSince = ::GetTickCount64();
    Tell(kVictim, kRelease);
}

void OnWord(uint32_t word, int slot) {
    // What a viewer is told, the host from slot 1 and a client from the host.
    switch (word) {
    case kLies: g_lies = true; g_since = ::GetTickCount64(); break;
    case kUpright: g_upright = true; g_since = ::GetTickCount64(); break;
    case kDead: g_deadSaid = true; break;
    case kStanding: g_standing = true; break;
    default: break;
    }
    if (!g_isHost) {
        if (word == kDown) g_downAsked = true;
        else if (word == kUp) g_upAsked = true;
        else if (word == kDie) g_die = true;
        else if (word == kBack) g_back = true;
        else if (word == kRelease) {
            g_holdsRevive.store(false, std::memory_order_release);
            g_since = ::GetTickCount64();
        } else if (word == kEnded) Stop();
        return;
    }
    switch (word) {
    case kReady: g_ready = true; return;
    case kLies:
    case kUpright:
    case kDead:
    case kStanding: Send(word); return;
    case kSawDown: HostSaw(Stage::Down, slot); return;
    case kSawUp: HostSaw(Stage::Up, slot); return;
    case kSawDead: HostRelease(); return;
    case kPassed:
        g_answered |= 1u << (slot & 31);
        HostMayPass();
        return;
    case kStoodDead:
        End(RV::Outcome::Fail, kEnded, "the viewer in slot %d: the body STOOD while dead", slot);
        return;
    case kNotUp:
        End(RV::Outcome::Fail, kEnded, "the viewer in slot %d: the body did NOT stand once awake", slot);
        return;
    case kFailed:
        End(RV::Outcome::Fail, kEnded, "the viewer in slot %d failed; its own line says why", slot);
        return;
    case kUnmeasured:
        End(RV::Outcome::Invalid, kEnded, "slot %d could not measure; its own line says why", slot);
        return;
    default: return;
    }
}

void ReadWords() {
    while (!g_ended && DM::Count(DM::Tag::kDeadBody) - g_markBase > g_read) {
        const uint32_t token = DM::TokenAt(DM::Tag::kDeadBody, g_markBase + g_read);
        ++g_read;
        OnWord(token & 0xFFu, static_cast<int>((token >> 8) & 0xFFu));
    }
}

// ---- SLOT 1 ------------------------------------------------------------------------------------

void VictimNext(Victim step) {
    g_victim = step;
    g_since = ::GetTickCount64();
}

// The game's own death, the one a killer wisp deals too: dead, with the health left where it was.
void Die(void* local) {
    // Held before the death: the run-ending travel, whose cancel starts the revive, comes after it.
    if (CurrentArm() == Arm::Late) g_holdsRevive.store(true, std::memory_order_release);
    float health = 0.f;
    bool ragdoll = false, dead = false;
    if (!E::InvokeMainPlayerKill(local) || !E::ReadMainPlayerRagdollState(local, ragdoll, dead) || !dead ||
        !ue_wrap::vitals::Read(ue_wrap::vitals::Field::Health, &health) || health <= 0.f) {
        Invalid("the game's own kill did not leave a dead player with health above 0");
        return;
    }
    VictimNext(Victim::Dead);
    UE_LOGI("[DEAD-BODY] slot %d is dead, fallen=%d, health %.0f", kVictim, ragdoll ? 1 : 0, static_cast<double>(health));
    Send(kDead);
}

void VictimTick() {
    void* const local = PL::Registry::Get().Local();
    if (!local) return;
    bool ragdoll = false, dead = false;
    switch (g_victim) {
    case Victim::Arm: {
        bool invinc = true;
        if (!coop::net_pump::IsWorldSettled() || coop::death_revive::ArmReadyAfterPawnMs() < 0 ||
            !E::ReadMainPlayerStartInvinc(local, invinc) || invinc)
            return;
        Send(kReady);
        VictimNext(Victim::Await);
        UE_LOGI("[DEAD-BODY] slot %d: its revive can answer a death", kVictim);
        return;
    }
    case Victim::Await:
        if (g_downAsked) {
            g_downAsked = false;
            if (!E::SetMainPlayerRagdollMode(local, true, false, false)) {
                Invalid("slot 1 could not be laid down");
                return;
            }
            VictimNext(Victim::GoingDown);
        } else if (g_die) {
            g_die = false;
            Die(local);
        }
        return;
    case Victim::GoingDown:
        if (!E::ReadMainPlayerRagdollState(local, ragdoll, dead)) return;
        if (dead) {
            Invalid("slot 1 died when it was only to lie down");
        } else if (ragdoll) {
            VictimNext(Victim::Lies);
            UE_LOGI("[DEAD-BODY] slot %d lies, alive", kVictim);
            Send(kLies);
        }
        return;
    case Victim::Lies:
        if (!g_upAsked) return;
        if (!E::ForceMainPlayerGetUp(local)) {
            Invalid("slot 1 could not be told to get up");
            return;
        }
        VictimNext(Victim::GettingUp);
        return;
    case Victim::GettingUp:
        if (!E::ReadMainPlayerRagdollState(local, ragdoll, dead) || ragdoll || dead) return;
        VictimNext(Victim::Await);
        UE_LOGI("[DEAD-BODY] slot %d is up again", kVictim);
        Send(kUpright);
        return;
    case Victim::Dead:
        if (!E::ReadMainPlayerRagdollState(local, ragdoll, dead) || ragdoll || dead) return;
        Send(kStanding);
        VictimNext(Victim::Done);
        UE_LOGI("[DEAD-BODY] slot %d is revived and stands", kVictim);
        return;
    case Victim::Done: return;
    }
}

void VictimBound() {
    if (g_victim == Victim::Done || ::GetTickCount64() - g_since <= kBoundMs) return;
    // The late arm waits here for a guest's relaunch, which only the host sees; its bounds cover it.
    if (g_victim == Victim::Await && CurrentArm() == Arm::Late) return;
    Invalid(g_victim == Victim::Arm         ? "slot 1's revive was never able to answer a death"
            : g_victim == Victim::Await     ? "slot 1 was never told to die"
            : g_victim == Victim::GoingDown ? "slot 1 did not go down"
            : g_victim == Victim::Lies      ? "slot 1 was never told to get up"
            : g_victim == Victim::GettingUp ? "slot 1 never got up"
                                            : "slot 1 never woke");
}

// ---- A VIEWER ----------------------------------------------------------------------------------

// The body slot 1's puppet shows here: the falling one while a fall is displayed, else its skin's.
void* ShownMesh(const coop::RemotePlayer& puppet) {
    void* const flop = puppet.FlopComponent();
    return flop ? flop : ue_wrap::puppet::GetSkeletalMeshComponent(puppet.GetActor());
}

// On the green arm's host: what a sight line meets at slot 1's body in this pose.
void SayTraces(const char* pose, const coop::RemotePlayer& puppet) {
    if (g_isHost && CurrentArm() == Arm::Green)
        coop::dev::body_trace_probe::Say(pose, puppet.GetActor(), ShownMesh(puppet), PL::Registry::Get().Local());
}

bool HeadOf(const coop::RemotePlayer& puppet, ue_wrap::FVector& out) {
    void* const mesh = ShownMesh(puppet);
    return mesh && ue_wrap::reflection::IsLive(mesh) && E::GetBoneWorldLocationByName(mesh, L"head", out);
}

// The body stands: no fall shown, the head over its middle.
bool StandsHere(const coop::RemotePlayer& puppet, bool read, const ue_wrap::FVector& body) {
    ue_wrap::FVector head{};
    const bool gotHead = read && HeadOf(puppet, head);
    const bool shown = puppet.IsRagdollDisplayed();
    const float over = gotHead ? head.Z - body.Z : 0.f;
    UE_LOGI("[DEAD-BODY] slot %d: head read=%d, %.0f cm over the middle, fall shown=%d", kVictim, gotHead ? 1 : 0,
            static_cast<double>(over), shown ? 1 : 0);
    return gotHead && !shown && over >= kStandHeadCm;
}

// This viewer's own leg is done well: the host notes it, a client tells the host.
void ViewerPassed() {
    g_view = View::Passed;
    if (g_isHost) {
        g_selfPassed = true;
        g_since = ::GetTickCount64();
        HostMayPass();
        return;
    }
    Send(kPassed);
    Stop();
}

// Green's first leg: slot 1 only down, alive, and up again.
void DownLeg(const coop::RemotePlayer& puppet, PL::PuppetLife life, bool read, const ue_wrap::FVector& body) {
    ue_wrap::FVector head{};
    if (g_lies && !g_upright && life == PL::PuppetLife::Dead) {
        End(RV::Outcome::Fail, kFailed, "read dead while only down");
        return;
    }
    if (g_lies && !g_sawDown && read && g_stood && life == PL::PuppetLife::Alive && puppet.IsRagdollDisplayed() &&
        HeadOf(puppet, head) && head.Z < g_stoodZ) {
        g_sawDown = true;
        UE_LOGI("[DEAD-BODY] slot %d is shown down here, and alive", kVictim);
        SayTraces("lying alive", puppet);
        if (g_isHost) HostSaw(Stage::Down, 0);
        else Send(kSawDown);
        return;
    }
    if (!g_upright || g_sawUp || !read) return;
    // The word is reliable and the poses are not: the settle begins once the fall is over here.
    if (g_upTicks < 0) {
        if (!puppet.IsRagdollDisplayed()) g_upTicks = kStandTicks;
        return;
    }
    if (--g_upTicks > 0) return;
    if (!StandsHere(puppet, read, body)) {
        End(RV::Outcome::Fail, kFailed, "the body did NOT stand after getting up");
        return;
    }
    g_sawUp = true;
    if (g_isHost) HostSaw(Stage::Up, 0);
    else Send(kSawUp);
}

void ViewerTick() {
    const PL::PuppetLife life = PL::Registry::Get().LifeOf(kVictim);
    const coop::RemotePlayer& puppet = coop::puppet_drive::Puppet(kVictim);
    ue_wrap::FVector body{}, head{};
    const bool read = life != PL::PuppetLife::None && puppet.HasPose() &&
                      E::TryGetActorLocation(puppet.GetActor(), body);
    const bool lateGuest = !g_isHost && CurrentArm() == Arm::Late;
    if (read && !g_firstRead) {
        g_firstRead = true;
        g_firstDead = life == PL::PuppetLife::Dead;
    }
    if (lateGuest && g_back && g_firstRead && !g_firstDead) {
        End(RV::Outcome::Fail, kFailed, "the guest that joined while slot 1 was dead first read it alive");
        return;
    }
    // Slot 1 said it is dead and its fall is shown: the life read here is judged once.
    if (g_deadSaid && !g_judged && read && puppet.IsRagdollDisplayed()) {
        g_judged = true;
        if (life != PL::PuppetLife::Dead) {
            End(RV::Outcome::Fail, kFailed, "read alive while dead");
            return;
        }
    }
    switch (g_view) {
    case View::AwaitDeath:
        if (read && life == PL::PuppetLife::Alive && !puppet.IsRagdollDisplayed()) {
            g_stoodZ = body.Z;
            g_stood = true;
        }
        if (!g_deadSaid) DownLeg(puppet, life, read, body);
        if (g_ended || !read || life != PL::PuppetLife::Dead) return;
        if (!g_stood && !lateGuest) {
            Invalid("this viewer never read slot 1 alive before its death");
            return;
        }
        g_view = View::Lying;
        g_since = ::GetTickCount64();
        UE_LOGI("[DEAD-BODY] slot %d is dead here; it was %s", kVictim,
                g_stood ? "read standing before" : "dead at this viewer's first read");
        return;
    case View::Lying:
        if (life == PL::PuppetLife::Alive) {
            End(RV::Outcome::Fail, kStoodDead, "the body STOOD while dead");
            return;
        }
        // A viewer that never saw it stand has only the middle as it is now, a lying body's own: its head is level with it.
        if (!read || !puppet.IsRagdollDisplayed() || !HeadOf(puppet, head) ||
            head.Z >= (g_stood ? g_stoodZ : body.Z + kStandHeadCm))
            return;
        UE_LOGI("[DEAD-BODY] slot %d lies here: the head is %.0f cm from the middle", kVictim,
                static_cast<double>(head.Z - (g_stood ? g_stoodZ : body.Z)));
        SayTraces("lying dead", puppet);
        g_view = View::Rising;
        g_since = ::GetTickCount64();
        if (lateGuest) Send(kSawDead);
        return;
    case View::Rising:
        // The word is reliable and the poses are not, so the settle begins at the first pose that carries the living body: its
        // health and its ragdoll bit come in one packet.
        if (g_standTicks < 0) {
            if (g_standing && read && life == PL::PuppetLife::Alive) g_standTicks = kStandTicks;
            return;
        }
        if (--g_standTicks > 0) return;
        if (StandsHere(puppet, read, body)) ViewerPassed();
        else End(RV::Outcome::Fail, kNotUp, "the body did NOT stand once awake");
        return;
    case View::Passed: return;
    }
}

void ViewerBound() {
    if (g_view == View::Passed || ::GetTickCount64() - g_since <= kBoundMs) return;
    Invalid(g_view == View::AwaitDeath ? "slot 1 never died here"
            : g_view == View::Lying    ? "slot 1's body neither lay down nor woke"
                                       : "slot 1 never said it stands, or was never read alive again");
}

// ---- HOST --------------------------------------------------------------------------------------

// Once slot 1 is ready, the run's other players are in the world past their join, and this host has read slot 1 standing:
// green lays slot 1 down first, late says slot 2 may go, the others say DIE.
void HostGather() {
    static const int wanted = static_cast<int>(coop::config::ResolveInt(::coop::config_registry::rows::dead_body_viewers));
    if (!g_ready || !g_stood || !coop::host_world_settle::Settled() || !PastJoin(kVictim)) return;
    if (CurrentArm() == Arm::Late) {
        if (!PastJoin(kLate)) return;
        g_leftGen = g_session->peerGenerationForSlot(kLate);
        HostNext(Stage::Rejoin);
        UE_LOGI("[DEAD-BODY] slot 2 may go");  // the rig's rejoin marker
        return;
    }
    uint32_t clients = 0;
    int count = 1;  // the host
    for (int slot = 1; slot < PL::kMaxPeers; ++slot) {
        if (slot == kVictim || !PastJoin(slot)) continue;
        clients |= 1u << slot;
        ++count;
    }
    if (count < wanted) return;
    g_viewers = clients;
    UE_LOGI("[DEAD-BODY] slot %d and its %d viewer(s) are in the world", kVictim, count);
    if (CurrentArm() != Arm::Green) {
        SayDie();
        return;
    }
    const coop::RemotePlayer& puppet = coop::puppet_drive::Puppet(kVictim);
    void* const local = PL::Registry::Get().Local();
    SayTraces("standing", puppet);
    coop::dev::body_trace_probe::Say("the host's own, standing", local, ue_wrap::puppet::GetSkeletalMeshComponent(local),
                                     puppet.GetActor());
    HostNext(Stage::Down);
    Tell(kVictim, kDown);
}

// DIE goes out while slot 2 is between its connection and its world.
void HostAwaitRejoin() {
    const uint32_t gen = g_session->peerGenerationForSlot(kLate);
    if (!gen || gen == g_leftGen) return;
    if (g_session->IsSlotWorldReady(kLate)) {
        Invalid("slot 2 was in the world before the word to die");
        return;
    }
    g_viewers = 1u << kLate;
    SayDie();
}

void HostTick() {
    ViewerTick();
    if (g_ended) return;
    const bool stale = ::GetTickCount64() - g_hostSince > kBoundMs;
    switch (g_stage) {
    case Stage::Gather:
        HostGather();
        if (!g_ended && g_stage == Stage::Gather && stale) Invalid("slot 1 and the viewers were not all ready");
        return;
    case Stage::Down:
        if (stale) Invalid("not every viewer saw slot 1 down");
        return;
    case Stage::Up:
        if (stale) Invalid("not every viewer saw slot 1 stand after getting up");
        return;
    case Stage::Rejoin:
        HostAwaitRejoin();
        if (!g_ended && g_stage == Stage::Rejoin && stale) Invalid("slot 2 never left and came back");
        return;
    case Stage::Dead:
        if (CurrentArm() == Arm::Late) {
            if (!g_backSaid && g_session->IsSlotWorldReady(kLate)) {
                g_backSaid = true;
                if (!Tell(kLate, kBack)) return;
            }
            if (!g_released) {
                if (stale) Invalid("slot 2 never saw the body");
                return;
            }
        }
        if (!g_selfPassed) ViewerBound();
        else if (::GetTickCount64() - g_since > kBoundMs) Invalid("a viewing client never answered");
        return;
    }
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (CurrentArm() == Arm::Off || !session || g_ended) return;
    g_session = session;
    g_isHost = session->role() == coop::net::Role::Host;
    if (!g_started) {
        g_started = true;
        DM::Enable();
        g_markBase = DM::Count(DM::Tag::kDeadBody);
    }
    // No wait runs before there is a peer, or before a client's world is up.
    if (!session->connected() || (!g_isHost && !ClientMayStart())) return;
    if (g_since == 0) g_since = g_hostSince = ::GetTickCount64();
    ReadWords();
    if (g_ended) return;
    if (g_isHost) {
        HostTick();
    } else if (PL::Registry::Get().LocalPeerId() == kVictim) {
        VictimTick();
        if (!g_ended) VictimBound();
    } else {
        ViewerTick();
        if (!g_ended) ViewerBound();
    }
}

void OnDisconnect() {
    if (g_stage == Stage::Dead && !g_ended) RV::Say(kTag, RV::Outcome::Invalid, "the last peer left before the verdict");
    g_holdsRevive.store(false, std::memory_order_release);
    g_started = g_ended = false;
    g_read = 0;
    g_since = g_hostSince = 0;
    g_victim = Victim::Arm;
    g_stage = Stage::Gather;
    g_downAsked = g_upAsked = g_die = g_ready = g_selfPassed = g_backSaid = g_released = g_stood = false;
    g_viewers = g_answered = g_seen = g_leftGen = 0;
    g_view = View::AwaitDeath;
    g_stoodZ = 0.f;
    g_standing = g_lies = g_upright = g_sawDown = g_sawUp = g_deadSaid = g_judged = false;
    g_firstRead = g_firstDead = g_back = false;
    g_standTicks = g_upTicks = -1;
}

bool BitLeavesOutTheDead(bool dead) {
    if (!dead || CurrentArm() != Arm::Red) return false;
    static bool said = false;
    if (!said) {
        said = true;
        UE_LOGW("[DEAD-BODY] red: a dead player's pose leaves the ragdoll bit out");
    }
    return true;
}

bool PoseKeepsTheHealth() {
    if (CurrentArm() != Arm::LifeRed) return false;
    static bool said = false;
    if (!said) {
        said = true;
        UE_LOGW("[DEAD-BODY] red: a dead player's pose keeps its health");
    }
    return true;
}

bool HoldsRevive() { return g_holdsRevive.load(std::memory_order_acquire); }

}  // namespace coop::dev::dead_body_drill
