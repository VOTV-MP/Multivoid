// coop/dev/shots_drill_peer.cpp -- see coop/dev/shots_drill.h. The two clients' halves.
//   shooter: holds its guard, waits for the host's ready line, takes the arm's gun, aims and fires it through the game's own
//     hand verbs (the pistol three times, a press each, and a press waits for its reload), says which shot numbers the
//     presses made, and watches its own lane for a message dropped or a fire body that lost its end. Once its last fire body
//     has closed and its outbox holds nothing, it says in the lobby chat how many reports the lane sent (the host decides on
//     that line), and then waits for the host's DONE.
//   watcher: holds its guard, takes its counters, says it is ready, and decides at its own show: a trace row's muzzle flash
//     on the shooter's mirror, a copy's class and its end, the sticky's no copy. A show beyond the arm's shots, or a copy that
//     could not be made, is a FAIL at once; the count of shows is decided at the host's DONE line, which comes after the
//     shooter's last, so the watcher's line is the run's last. The flare arm is decided at the flare prop's appearing.
// A forged arm (shots_drill_reds.cpp) has the shooter send one report the host must refuse, and the watcher show nothing. The
// join arm has the shooter fire twice: its first watcher ends on a "life-1 shown" line, the rig replaces that watcher with a
// new one, and the shooter fires again on the host's life-2 ready line, which the new watcher must show as exactly one copy.

#include "shots_drill_detail.h"  // co-located private header (src tree, not include/)

#include "explosion_drill_source.h"  // Guard, HeldOf, CallHandVerb, ReadInt, WriteInt (co-located private header)

#include "coop/dev/director/director.h"  // LookAt
#include "coop/dev/drill_chat.h"
#include "coop/dev/drill_hand.h"
#include "coop/element/mirror_managers.h"
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/props/join_membership_sweep.h"
#include "coop/session/net_pump.h"
#include "coop/shots/shot_counters.h"
#include "coop/shots/shot_fire_body.h"
#include "coop/shots/shot_outbox.h"
#include "coop/shots/shot_rows.h"
#include "coop/world/explosion_sync.h"

#include "ue_wrap/engine/component_template.h"

#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile_names.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>

namespace coop::dev::shots_drill::detail {

namespace XD = coop::dev::explosion_drill::detail;
namespace SH = coop::shots;
namespace DC = coop::dev::drill_chat;
namespace E  = ue_wrap::engine;
using Vec = ue_wrap::FVector;

namespace {

constexpr float kAimTolDeg = 5.f;
constexpr float kLevelAheadCm = 1500.f;   // the level arms' spot, ahead of the camera at its height
constexpr float kGroundAheadCm = 2000.f;  // the rpg's: the ground this far ahead
constexpr float kTraceUpCm = 500.f;       // the ground trace starts this far above the camera and ends this far below
constexpr float kTraceDownCm = 3000.f;
constexpr float kLineSlackCm = 150.f;     // a blocker this far short of the aim spot still means the line is not clear

void Edge(Clock::time_point& t) {
    if (t == Clock::time_point{}) t = Clock::now();
}

unsigned long long U(uint64_t v) { return static_cast<unsigned long long>(v); }

float AngDiff(float a, float b) {
    float d = std::fmod(a - b, 360.f);
    if (d > 180.f) d -= 360.f;
    if (d < -180.f) d += 360.f;
    return std::fabs(d);
}

float Dist(const Vec& a, const Vec& b) {
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// ---- the shooter ----

enum class SP : uint8_t { Setup, WaitHost, Take, Held, Target, Stage, Aim, Fire, Forge, Watch, Done };

struct Shooter {
    SP                phase = SP::Setup;
    Clock::time_point startAt{}, stepAt{};
    Vec               aim{};
    uint32_t          targetEid = 0;  // a hit arm: the host's creature, by its mirror's element id
    bool              armed = false;  // the first press has set the ammo and taken the baseline
    bool              doneSaid = false;  // the last report is sent and the line that says so is said (this life)
    uint16_t          seq0 = 0;
    int               presses = 0;
    int               life = 1;       // the join arm's second shot is the second life's
    SH::LaneCounters  sh0{};
    std::string       hostReady, hostDone;
};
Shooter g_s;

void Enter(SP p) {
    g_s.phase = p;
    g_s.stepAt = Clock::now();
}

void ShooterEnd() {
    XD::Unguard();
    g_s.phase = SP::Done;
}

void ShooterInvalid(const Spec& sp, const char* fmt, ...) {
    char    why[200];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(why, sizeof(why), fmt, ap);
    va_end(ap);
    Invalid("shooter", sp, "%s", why);
    ShooterEnd();
}

// Where the shot is aimed: level 15 m ahead of the camera, or for the rpg the ground 20 m ahead, which the rocket's line must
// reach. The reason a spot cannot be had, else null.
const char* ComputeAim(const Spec& sp, void* player, Vec& out) {
    const Vec eye = E::GetCameraLocation();
    const Vec f = E::GetActorForwardVector(player);
    const float flat = std::sqrt(f.X * f.X + f.Y * f.Y);
    if (flat < 0.001f) return "the player's forward is unreadable";
    const float ux = f.X / flat, uy = f.Y / flat;
    if (!sp.ground) {
        out = {eye.X + ux * kLevelAheadCm, eye.Y + uy * kLevelAheadCm, eye.Z};
        return nullptr;
    }
    const float x = eye.X + ux * kGroundAheadCm, y = eye.Y + uy * kGroundAheadCm;
    ue_wrap::trace::Hit ground;
    if (!ue_wrap::trace::LineHitStatDyn(player, {x, y, eye.Z + kTraceUpCm}, {x, y, eye.Z - kTraceDownCm}, &ground))
        return "the ground trace did not resolve";
    if (!ground.blocked) return "no ground stands 20 m ahead";
    out = ground.point;
    ue_wrap::trace::Hit line;
    if (!ue_wrap::trace::LineHitStatDyn(player, eye, out, &line)) return "the aim line's trace did not resolve";
    if (line.blocked && Dist(eye, line.point) < Dist(eye, out) - kLineSlackCm)
        return "the rocket's line to the ground is blocked short of it";
    return nullptr;
}

// The camera turned toward `at`: the control rotation set, true once the camera has followed within the tolerance.
bool AimAt(void* player, const Vec& at) {
    const ue_wrap::FRotator want = coop::director::LookAt(E::GetCameraLocation(), at);
    E::SetControlRotation(E::GetController(player), want);
    const ue_wrap::FRotator got = E::GetCameraRotation();
    return AngDiff(got.Yaw, want.Yaw) < kAimTolDeg && AngDiff(got.Pitch, want.Pitch) < kAimTolDeg;
}

// A hit arm's target: the mirror of the zombie the host spawned (the only one the drill makes), found by a bounded scan of the
// NPC mirrors while the step waits. Its element id and its place become the arm's, true once both are read.
bool FindTarget(Shooter& s) {
    static std::vector<coop::element::Npc*> scratch;
    coop::element::NpcMirrors().Snapshot(scratch);
    for (coop::element::Npc* n : scratch) {
        void* actor = n ? n->LiveActor() : nullptr;
        Vec   at{};
        if (!actor || ue_wrap::reflection::ClassNameOf(actor) != ue_wrap::profile::name::NpcClass_Zombie ||
            !E::TryGetActorLocation(actor, at))
            continue;
        s.targetEid = static_cast<uint32_t>(n->GetId());
        s.aim       = at;
        return true;
    }
    return false;
}

// An effect arm's target on this peer: the mirror of the prop the host staged, by its class, the only one the drill makes. Null
// until it has bound here.
void* PropMirrorOf(const Spec& sp) {
    static std::vector<coop::element::Prop*> scratch;
    coop::element::PropMirrors().Snapshot(scratch);
    for (coop::element::Prop* p : scratch) {
        void* actor = p ? p->LiveActor() : nullptr;
        if (actor && ue_wrap::reflection::ClassNameOf(actor) == sp.targetClass) return actor;
    }
    return nullptr;
}

// An effect arm's target as the shooter aims at it: the centre of the mirror's bounds, read once the mirror is bound.
bool FindPropTarget(Shooter& s, const Spec& sp) {
    void* actor = PropMirrorOf(sp);
    Vec   origin{}, extent{};
    if (!actor || !E::GetActorBounds(actor, true, origin, extent)) return false;
    s.aim = origin;
    return true;
}

// What an effect arm's own use did on this client, read when the host is done: its own effect was refused once per use (counted
// per row), and the mirror of the target holds none of the row's component. Null when sound, else the FAIL's text.
const char* EffectShooterFault(const Spec& sp, const SH::LaneCounters& now, const SH::LaneCounters& base, char* text, size_t n) {
    const SH::Row* row = SH::FindRow(sp.rowId);
    if (!row || row->hosted != SH::HostedMode::Effect || !row->effect || sp.refuses || sp.rowId >= SH::kRowIdSpace) return nullptr;
    const uint64_t refused = now.effectRefusedBy[sp.rowId] - base.effectRefusedBy[sp.rowId];
    if (refused != static_cast<uint64_t>(sp.shots)) {
        std::snprintf(text, n, "the item's own effect was refused %llu time(s) for %d use(s)", U(refused), sp.shots);
        return text;
    }
    void* mirror = sp.targetClass ? PropMirrorOf(sp) : nullptr;
    if (row->effect->kind == SH::EffectKind::AddComponent && mirror &&
        ue_wrap::component_template::Has(mirror, row->effect->componentClass) == ue_wrap::component_template::Presence::Present) {
        std::snprintf(text, n, "the target's mirror here carries %ls: the item's own add ran", row->effect->componentClass);
        return text;
    }
    return nullptr;
}

// The shooter's own lane after its first press: a message dropped unsent or a fire body that never ended is the lane's fault.
bool LaneBroken(const Spec& sp) {
    const SH::LaneCounters c = SH::GetCounters();
    if (c.dropped > g_s.sh0.dropped) {
        Fail("shooter", sp, "the outbox dropped %llu message(s) unsent", U(c.dropped - g_s.sh0.dropped));
        ShooterEnd();
        return true;
    }
    if (c.orphaned > g_s.sh0.orphaned) {
        Fail("shooter", sp, "%llu fire body(ies) began and never ended", U(c.orphaned - g_s.sh0.orphaned));
        ShooterEnd();
        return true;
    }
    char text[160];
    // A dissolve row's held body fault is said at once; one still standing is waited on at the host's DONE.
    if (g_s.armed && HeldCheck(sp, c, g_s.sh0, text, sizeof(text)) == Held::Fail) {
        Fail("shooter", sp, "%s", text);
        ShooterEnd();
        return true;
    }
    if (const char* fault = HostedShooterFault(sp, c, g_s.sh0, text, sizeof(text))) {
        Fail("shooter", sp, "%s", fault);
        ShooterEnd();
        return true;
    }
    return false;
}

// One use of an item that is no fun gun (the sonic gun's left use, the Erie hold's hit): it makes one body.
void UseOnce(const Spec& sp, void* player, void* held) {
    Shooter& s = g_s;
    if (!s.armed) {
        if (XD::Guard(false)) return ShooterInvalid(sp, "the guard could not be re-asserted at the first verb");
        s.armed = true;
        s.seq0 = SH::LastSeq();
        s.sh0 = SH::GetCounters();
    }
    if (!UseItem(sp, player, held)) return ShooterInvalid(sp, "the item's use did not run");
    ++s.presses;
    if (static_cast<uint16_t>(SH::LastSeq() - s.seq0) >= sp.shots) {
        Info("shooter used arm=%s seq=%u presses=%d", sp.name, static_cast<unsigned>(SH::LastSeq()), s.presses);
        return Enter(SP::Watch);
    }
    if (Past(s.stepAt, kStepBound)) ShooterInvalid(sp, "%d use(s) made no fire body within the bound", s.presses);
}

// One press (and its release) when the gun is ready for it, the first one setting the gun's ammo as the game's reload does.
void Fire(const Spec& sp, void* player) {
    Shooter& s = g_s;
    void* held = XD::HeldOf(player, sp.cls);
    if (!held) return ShooterInvalid(sp, "the held gun is gone before its verb");
    if (!AimAt(player, s.aim)) {
        if (Past(s.stepAt, kStepBound)) ShooterInvalid(sp, "the camera never reached the aim");
        return;
    }
    if (sp.use != Use::Gun) return UseOnce(sp, player, held);
    if (!s.armed) {
        if (XD::Guard(false)) return ShooterInvalid(sp, "the guard could not be re-asserted at the first verb");
        int mag = -1;
        if (!XD::ReadInt(held, L"maxMagazine_primary", mag) || mag <= 0)
            return ShooterInvalid(sp, "maxMagazine_primary is unreadable or not above 0");
        if (!XD::WriteInt(held, L"ammo_primary", mag)) return ShooterInvalid(sp, "ammo_primary could not be written");
        s.armed = true;
        s.seq0 = SH::LastSeq();
        s.sh0 = SH::GetCounters();
        float bulletReload = -1.f;
        XD::ReadFloat(held, L"bulletReload", bulletReload);
        Info("shooter arm=%s ammo set to %d (the reload's value) bulletReload=%.3f", sp.name, mag, bulletReload);
    }
    float reload = 0.f;
    if (XD::ReadFloat(held, L"reload_primary", reload) && reload > 0.f) {
        // A press while the reload runs only clicks: the next one waits.
        if (Past(s.stepAt, kStepBound)) ShooterInvalid(sp, "reload_primary never fell to 0 (%.2f)", reload);
        return;
    }
    int            ammo0 = -1;
    const uint16_t seqBefore = SH::LastSeq();
    XD::ReadInt(held, L"ammo_primary", ammo0);
    if (!XD::CallHandVerb(held, player, L"playerHandUse_LMB") || !XD::CallHandVerb(held, player, L"playerHandRelease_LMB"))
        return ShooterInvalid(sp, "a hand verb did not run");
    ++s.presses;
    // The flare gun is no row's: its press makes no fire body, and the press is the shot.
    const bool rowed  = sp.rowId != 0;
    // The press spent a round, so the gun fired: a row's gun whose fire made no body fired a shot no host will judge.
    int ammo1 = -1;
    if (rowed && XD::ReadInt(held, L"ammo_primary", ammo1) && ammo0 >= 0 && ammo1 < ammo0 && SH::LastSeq() == seqBefore) {
        Fail("shooter", sp, "the gun fired (ammo %d to %d) and no fire body opened", ammo0, ammo1);
        return ShooterEnd();
    }
    const int  bodies = rowed ? static_cast<uint16_t>(SH::LastSeq() - s.seq0) : s.presses;
    if (bodies >= sp.shots) {
        if (rowed) {
            const uint16_t first = static_cast<uint16_t>(s.seq0 + 1 == 0 ? 1 : s.seq0 + 1);
            Info("shooter fired arm=%s seq=%u..%u presses=%d", sp.name, static_cast<unsigned>(first),
                 static_cast<unsigned>(SH::LastSeq()), s.presses);
        } else {
            Info("shooter fired arm=%s presses=%d (no fire body: its prop is a player's birth)", sp.name, s.presses);
        }
        return Enter(SP::Watch);
    }
    if (Past(s.stepAt, kStepBound))
        ShooterInvalid(sp, "%d press(es) made %d of %d %s within the bound", s.presses, bodies, sp.shots,
                       rowed ? "fire bodies" : "shots");
}

// An arm whose shooter asks nothing of the host (hosted_noready): its shot played here (a hosted shot made on this client) and
// no report was sent. Said once in the lobby chat, so the host decides at it. True when this tick ended the run.
bool SayLocalDone(const Spec& sp) {
    Shooter& s = g_s;
    if (!sp.localOnly || s.doneSaid) return false;
    const SH::LaneCounters c = SH::GetCounters();
    if (c.reportsSent > s.sh0.reportsSent) {
        Fail("shooter", sp, "%llu report(s) were sent by a shooter that was not ready", U(c.reportsSent - s.sh0.reportsSent));
        ShooterEnd();
        return true;
    }
    if (c.hostedOwnMade <= s.sh0.hostedOwnMade) {
        Fail("shooter", sp, "the shot did not play here: no hosted shot was made on this client");
        ShooterEnd();
        return true;
    }
    if (!SH::outbox::Drained()) return false;
    s.doneSaid = true;
    DC::Say(ShooterDoneLine(sp, s.life, 0));
    Info("shooter done arm=%s the shot played here, nothing was reported", sp.name);
    return false;
}

// The last report of a row arm is sent when the lane has sent as many as the arm fires and its outbox holds none: said once
// in the lobby chat, so the host decides at the last shot. More reports than shots is a FAIL at once. True when this tick
// ended the run.
bool SayDone(const Spec& sp) {
    Shooter& s = g_s;
    if (!FiresRows(sp) || s.doneSaid) return false;
    const uint64_t sent = SH::GetCounters().reportsSent - s.sh0.reportsSent;
    if (sent > static_cast<uint64_t>(sp.shots)) {
        Fail("shooter", sp, "%llu reports were sent for %d fire bodies", U(sent), sp.shots);
        ShooterEnd();
        return true;
    }
    if (sent < static_cast<uint64_t>(sp.shots) || !SH::outbox::Drained()) return false;
    s.doneSaid = true;
    DC::Say(ShooterDoneLine(sp, s.life, sent));
    Info("shooter done arm=%s shots=%d sent=%llu", sp.name, sp.shots, U(sent));
    return false;
}

// A forged arm's one message: the report goes out on the session's own send, from the camera to the aim spot when the shooter
// holds a gun (the report's shot is then a real trace's), else from the shooter's own place.
void Forge(coop::net::Session& net, const Spec& sp, void* player) {
    Shooter& s = g_s;
    Vec origin{}, end{};
    if (sp.cls || HitsTarget(sp)) {
        origin = E::GetCameraLocation();
        end = s.aim;
    } else if (!E::TryGetActorLocation(player, origin)) {
        return ShooterInvalid(sp, "the shooter's own place is unreadable");
    } else {
        end = origin;
    }
    s.sh0 = SH::GetCounters();
    if (!SendForged(net, sp, origin, end, s.targetEid)) {
        Fail("shooter", sp, "the forged report was not sent");
        return ShooterEnd();
    }
    Info("shooter forged arm=%s a report of row %u (refusal wanted: '%s', entry refusal wanted: '%s')", sp.name,
         static_cast<unsigned>(sp.rowId), sp.refuses ? sp.refuses : "none", sp.entryReason ? sp.entryReason : "none");
    Enter(SP::Watch);
}

}  // namespace

void ShooterTick(coop::net::Session& net, const Spec& sp) {
    Shooter& s = g_s;
    if (s.phase == SP::Done) return;
    Edge(s.startAt);
    if (s.hostReady.empty()) {
        s.hostReady = HostReadyLine(sp, 1);
        s.hostDone = HostDoneLife(sp, 1);
        DC::SeenHas(s.hostReady);  // arms the chat history before the host speaks
    }
    void* player = coop::players::Registry::Get().Local();
    switch (s.phase) {
    case SP::Setup: {
        if (!(coop::net_pump::IsWorldSettled() && coop::join_membership_sweep::HasLoadTailQuiesced()) || XD::Guard(false) ||
            !player) {
            if (Past(s.startAt, kBound)) ShooterInvalid(sp, "the shooter never settled with its guard held");
            return;
        }
        if (sp.cls && !XD::ResolveClass(sp.cls, sp.path))
            return ShooterInvalid(sp, "the gun's class is neither loaded nor loadable");
        return Enter(SP::WaitHost);
    }
    case SP::WaitHost:
        // The second life's ready line comes after a relaunched watcher has booted and joined: its own, longer bound.
        if (DC::SeenHas(s.hostReady))
            return Enter(s.life == 2 ? SP::Aim : sp.cls ? SP::Take : HitsTarget(sp) ? SP::Target : SP::Forge);
        if (Past(s.stepAt, s.life == 2 ? kRejoinBound : kBound)) ShooterInvalid(sp, "the host never said it was ready");
        return;
    case SP::Take:
        if (!HandRowOf(sp)) return ShooterInvalid(sp, "the item's hand row is unreadable");
        if (!coop::dev::drill_hand::TakeIntoHandNow(HandRowOf(sp), sp.cls))
            return ShooterInvalid(sp, "the hand could not take the gun");
        return Enter(SP::Held);
    case SP::Held:
        if (XD::HeldOf(player, sp.cls) && coop::hand_item::HeldClassIs(coop::players::Registry::Get().LocalPeerId(), sp.cls)) {
            if (HitsTarget(sp) || sp.targetClass) return Enter(SP::Target);
            if (sp.victim) return Enter(SP::Stage);
            if (const char* why = ComputeAim(sp, player, s.aim)) return ShooterInvalid(sp, "%s", why);
            Info("shooter arm=%s aims at (%.0f,%.0f,%.0f)", sp.name, s.aim.X, s.aim.Y, s.aim.Z);
            return Enter(SP::Aim);
        }
        if (Past(s.stepAt, kStepBound))
            ShooterInvalid(sp, "the hand never held the gun: holding_actor is %s", XD::HeldClassName(player).c_str());
        return;
    case SP::Target:
        // The host spawned the creature before its ready line; its mirror reaches this peer a few ticks later.
        if (sp.targetClass ? FindPropTarget(s, sp) : FindTarget(s)) {
            Info("shooter arm=%s aims at the target eid=%u at (%.0f,%.0f,%.0f)", sp.name, static_cast<unsigned>(s.targetEid),
                 s.aim.X, s.aim.Y, s.aim.Z);
            return Enter(SP::Aim);
        }
        if (Past(s.stepAt, kStepBound)) ShooterInvalid(sp, "the host's target never appeared as a mirror here");
        return;
    case SP::Stage: {
        // The hosted_hit arm: beside the watcher's puppet, aimed at it (shots_drill_victim.cpp).
        if (!player) return;
        const char* why = "";
        switch (StageBesideVictim(player, s.aim, why)) {
        case StageResult::Ready:
            Info("shooter arm=%s aims at the victim at (%.0f,%.0f,%.0f)", sp.name, s.aim.X, s.aim.Y, s.aim.Z);
            return Enter(SP::Aim);
        case StageResult::Failed: return ShooterInvalid(sp, "%s", why);
        case StageResult::Waiting:
            if (Past(s.stepAt, kStepBound)) ShooterInvalid(sp, "staging beside the victim: %s", why);
            return;
        }
        return;
    }
    case SP::Aim:
        if (AimAt(player, s.aim)) return Enter(sp.refuses || HitsTarget(sp) ? SP::Forge : SP::Fire);
        if (Past(s.stepAt, kStepBound)) ShooterInvalid(sp, "the camera never reached the aim");
        return;
    case SP::Fire:
        if (!player) return;
        Fire(sp, player);
        if (s.armed && (s.phase == SP::Fire || s.phase == SP::Watch)) LaneBroken(sp);
        return;
    case SP::Forge:
        if (!player) return;
        return Forge(net, sp, player);
    case SP::Watch:
        if (LaneBroken(sp) || SayDone(sp) || SayLocalDone(sp)) return;
        if (DC::SeenHas(s.hostDone)) {
            const SH::LaneCounters c = SH::GetCounters();
            // The held local body is gone by the confirm (or the row's lifetime bound) before the shooter is done.
            char heldText[160];
            const Held held = HeldCheck(sp, c, s.sh0, heldText, sizeof(heldText));
            if (held == Held::Fail) {
                Fail("shooter", sp, "%s", heldText);
                return ShooterEnd();
            }
            if (held == Held::Pending) {
                if (Past(s.stepAt, kBound)) ShooterInvalid(sp, "the held local body was still standing at the bound");
                return;
            }
            if (c.hostedHeld > s.sh0.hostedHeld)
                Info("shooter held bodies arm=%s held=%llu hidden=%llu tickoff=%llu ticked=%llu gone=%llu expired=%llu", sp.name,
                     U(c.hostedHeld - s.sh0.hostedHeld), U(c.hostedHeldHidden - s.sh0.hostedHeldHidden),
                     U(c.hostedHeldTickOff - s.sh0.hostedHeldTickOff), U(c.hostedHeldTicked - s.sh0.hostedHeldTicked),
                     U(c.hostedDissolved - s.sh0.hostedDissolved), U(c.hostedHeldExpired - s.sh0.hostedHeldExpired));
            char effectText[200];
            if (const char* effectFault = EffectShooterFault(sp, c, s.sh0, effectText, sizeof(effectText))) {
                Fail("shooter", sp, "%s", effectFault);
                return ShooterEnd();
            }
            Info("shooter finished arm=%s life=%d reports=%llu hits=%llu", sp.name, s.life, U(c.reportsSent - s.sh0.reportsSent),
                 U(c.hitMsgsSent - s.sh0.hitMsgsSent));
            if (sp.join && s.life == 1) {
                // The first shot is judged. The second waits on the host's life-2 ready line, said once a new watcher is in.
                s.life = 2;
                s.hostReady = HostReadyLine(sp, 2);
                s.hostDone = HostDoneLife(sp, 2);
                s.armed = false;
                s.doneSaid = false;
                s.presses = 0;
                return Enter(SP::WaitHost);
            }
            return ShooterEnd();
        }
        if (Past(s.stepAt, kBound))
            ShooterInvalid(sp, s.doneSaid || !FiresRows(sp) ? "the host never said it was done"
                                                            : "the last report was never sent with the outbox empty");
        return;
    case SP::Done: return;
    }
}

void ShooterReset() {
    VictimReset();
    if (g_s.phase != SP::Done) XD::Unguard();
    g_s = Shooter{};
}

// ---- the watcher ----

namespace {

enum class WP : uint8_t { Setup, Watch, Done };

struct Watcher {
    WP                phase = WP::Setup;
    Clock::time_point startAt{}, watchAt{};
    SH::LaneCounters  base{};
    uint64_t          flares0 = 0;      // the flare arm: the flare props this peer held when it said it was ready
    uint32_t          applied0 = 0;     // a blast-landing arm: the host's explosions this peer had applied when it said it was ready
    int               made0 = 0;        // a made arm: what its shots leave standing here when it said it was ready
    int               madeSeen = 0;     // a made arm: the most of them seen standing here since
    bool              classChecked = false, hostSeen = false;
    bool              pending = false;  // the show's verdict is PASS and waits for the host's DONE
    char              passText[160] = "";
    std::string       hostReady, hostDone;
};
Watcher g_w;

void WatcherEnd() {
    XD::Unguard();
    g_w.phase = WP::Done;
}

void WatcherFail(const Spec& sp, const char* fmt, ...) {
    char    why[200];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(why, sizeof(why), fmt, ap);
    va_end(ap);
    Fail("watcher", sp, "%s", why);
    WatcherEnd();
}

void WatcherInvalid(const Spec& sp, const char* fmt, ...) {
    char    why[200];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(why, sizeof(why), fmt, ap);
    va_end(ap);
    Invalid("watcher", sp, "%s", why);
    WatcherEnd();
}

// The show's verdict is PASS: said once the host's DONE has been read, so this line is the run's last.
void Pending(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(g_w.passText, sizeof(g_w.passText), fmt, ap);
    va_end(ap);
    g_w.pending = true;
}

bool EndedWell(const char* why) {
    return why && (!std::strcmp(why, "spent") || !std::strcmp(why, "impact") || !std::strcmp(why, "life"));
}

// The flare class, once the index lists it (a world with no flare yet may not).
void* FlareClass() {
    static void* s_cls = nullptr;
    if (!s_cls) s_cls = ue_wrap::object_index::ClassByName(L"prop_flare_C");
    return s_cls;
}

// How many flare props this peer's world holds: the flares the host's birth made here, and any the world already had (the
// baseline). Every flare of this world is one the host sent, since this peer's own game fires none.
uint64_t FlaresInWorld() {
    namespace R  = ue_wrap::reflection;
    namespace OI = ue_wrap::object_index;
    int n = 0;
    OI::DrainAll();
    if (void* cls = FlareClass())
        OI::ForEachInstance(
            cls,
            [](void* ctx, void* obj, int32_t) {
                if (obj && R::IsLive(obj) && !R::NameStartsWith(R::NameOf(obj), L"Default__")) ++*static_cast<int*>(ctx);
            },
            &n);
    return static_cast<uint64_t>(n);
}

// How many of this peer's prop mirrors are flares: the prop lane's element count of them, said with the verdict.
uint64_t FlaresMirrored() {
    static std::vector<coop::element::Prop*> scratch;
    coop::element::PropMirrors().Snapshot(scratch);
    void*    cls = FlareClass();
    uint64_t n   = 0;
    for (coop::element::Prop* p : scratch) {
        void* actor = p ? p->LiveActor() : nullptr;
        if (cls && actor && ue_wrap::reflection::ClassOf(actor) == cls) ++n;
    }
    return n;
}

// The host's explosions this peer has applied (coop/world/explosion_sync): the sum over its three classes.
uint32_t AppliedBlasts() {
    const coop::explosion_sync::Counters c = coop::explosion_sync::GetCounters();
    return c.applied[0] + c.applied[1] + c.applied[2];
}

// What this peer's show made of the cues since its baseline: a FAIL said at once, a PASS held for the host's DONE. An
// excess (more shows than the arm fires) is a FAIL at once; the host's DONE says every shot is cued, so a show short of the
// arm's shots then is one, and the count is decided there.
void Judge(const Spec& sp, const SH::LaneCounters& c, bool hostDone, bool cueOff, bool hitRefused) {
    Watcher& w = g_w;
    const SH::LaneCounters& b = w.base;
    if (w.pending) return;
    if (sp.refuses || sp.localOnly) {
        // A forged arm: the host refuses the report, so no cue exists and nothing may be shown. So for an arm whose shooter asks
        // nothing of the host: its shot plays on the shooter alone.
        if (c.showCosmetic > b.showCosmetic || c.showsSpawned > b.showsSpawned)
            return WatcherFail(sp, "a shot the host must refuse was shown (cosmetic=%llu spawned=%llu)",
                               U(c.showCosmetic - b.showCosmetic), U(c.showsSpawned - b.showsSpawned));
        if (hostDone) return Pending("nothing was shown for the refused report");
        return;
    }
    const uint64_t shots   = static_cast<uint64_t>(sp.shots);
    const uint64_t cosm    = c.showCosmetic - b.showCosmetic;
    const uint64_t spawned = c.showsSpawned - b.showsSpawned;
    if (sp.show == Show::Cue || sp.show == Show::Made) {
        if (spawned) return WatcherFail(sp, "%llu show copy(ies) spawned for a shot the host makes", U(spawned));
        // A hosted shot: its cue is the flash on the shooter's mirror, the Erie hold's drag-off the host's world actor here.
        // The most seen at once since ready: the Erie hold's drag-off stands only until it lands.
        if (sp.show == Show::Made && MadeHere(sp) - w.made0 > w.madeSeen) w.madeSeen = MadeHere(sp) - w.made0;
        const int made = w.madeSeen;
        char       victimText[200];
        VictimState victim = VictimState::Ok;
        if (sp.victim) {
            victim = VictimCheck(hostDone, hitRefused, victimText, sizeof(victimText));
            if (victim == VictimState::Fail) return WatcherFail(sp, "%s", victimText);
        }
        if (cosm > shots) return WatcherFail(sp, "%llu cues were played for %llu shots", U(cosm), U(shots));
        if (made > sp.shots) return WatcherFail(sp, "%d %ls stand here for %d shot(s)", made, sp.copyClass, sp.shots);
        if (!hostDone) return;
        if (cueOff) return WatcherFail(sp, cosm ? "the cue was shown although the host says cue=off"
                                                : "cue NOT played: the host says cue=off (no ShotCue was sent), nothing was shown");
        if (sp.show == Show::Cue) {
            if (cosm != shots)
                return WatcherFail(sp, "the host is done after %llu shots and %llu cues were played", U(shots), U(cosm));
            if (victim == VictimState::Wait) return;   // the host says it delivered the hit: it is in flight, the event is its apply
            // An effect row with a look (the zero-g gun's): the look follows the cue on the one stream, and the copy takes the
            // emitter alone, never the component (a copy follows the host's stream).
            const SH::Row* effectRow = SH::FindRow(sp.rowId);
            if (effectRow && effectRow->hosted == SH::HostedMode::Effect && effectRow->effect && effectRow->effect->lookEmitter) {
                if (c.effectLookDropped > b.effectLookDropped)
                    return WatcherFail(sp, "%llu look(s) were dropped here (%s)", U(c.effectLookDropped - b.effectLookDropped),
                                       RisenReason(c, b));
                if (c.effectLookTaken - b.effectLookTaken < shots) return;
                void* mirror = PropMirrorOf(sp);
                if (mirror && ue_wrap::component_template::Has(mirror, effectRow->effect->componentClass) ==
                                  ue_wrap::component_template::Presence::Present)
                    return WatcherFail(sp, "this copy carries %ls: the look must be the emitter alone", effectRow->effect->componentClass);
            }
            return Pending("cosmetic=%llu muzzle=%llu%s", U(cosm), U(c.showMuzzle - b.showMuzzle),
                           sp.victim ? " victim_hit_once=1" : "");
        }
        // What the host's shot leaves follows its spawn on the world-actor or prop lane: its appearing is the event.
        if (made != sp.shots) return;
        // The shot's own blast, where the shot actor makes one: the host's capture applied here is the event.
        if (sp.landsBlast && AppliedBlasts() <= w.applied0) return;
        return Pending("made=%d before=%d cosmetic=%llu%s", made, w.made0, U(cosm), sp.landsBlast ? " blast=applied" : "");
    }
    if (sp.show == Show::Trace) {
        if (c.showNoMirror > b.showNoMirror)
            return WatcherFail(sp, "the cue came with no hand mirror of the shooter to play it on (no_mirror=%llu)",
                               U(c.showNoMirror - b.showNoMirror));
        if (cosm > shots) return WatcherFail(sp, "%llu cues were played on the mirror for %llu shots", U(cosm), U(shots));
        if (c.showMuzzle - b.showMuzzle < cosm) return WatcherFail(sp, "the cue played on the mirror with muzzle=0");
    } else {
        if (sp.show == Show::Planted && spawned)
            return WatcherFail(sp, "a show copy spawned for a shot shown by none (spawned=%llu)", U(spawned));
        if (spawned > shots) return WatcherFail(sp, "%llu show copies spawned for %llu shots", U(spawned), U(shots));
        if (spawned && !w.classChecked) {
            w.classChecked = true;
            if (!c.lastShowClass || std::wcscmp(c.lastShowClass, sp.copyClass) != 0)
                return WatcherFail(sp, "a show copy of class %ls spawned, wanted %ls", c.lastShowClass ? c.lastShowClass : L"?",
                                   sp.copyClass);
            Info("watcher arm=%s show copy spawned class=%ls", sp.name, c.lastShowClass);
        }
        if (c.showsEnded > b.showsEnded && !EndedWell(c.lastEndWhy))
            return WatcherFail(sp, "the show copy ended by %s", c.lastEndWhy ? c.lastEndWhy : "?");
    }
    if (!hostDone) return;
    // The host says no cue was sent: shown anyway is a contradiction, and nothing shown is the cue missing.
    if (cueOff)
        return WatcherFail(sp, cosm || spawned
                                   ? "the cue was shown although the host says cue=off"
                                   : "cue NOT played: the host says cue=off (no ShotCue was sent), nothing was shown");
    // The host's DONE: it judged and cued every shot of the arm before it said so.
    if (sp.show == Show::Trace) {
        if (cosm != shots)
            return WatcherFail(sp, "the host is done after %llu shots and %llu cues were played", U(shots), U(cosm));
        return Pending("cosmetic=%llu muzzle=%llu", U(cosm), U(c.showMuzzle - b.showMuzzle));
    }
    if (sp.show == Show::Planted) return Pending("spawned=0 ended=none");
    if (spawned != shots)
        return WatcherFail(sp, "the host is done after %llu shots and %llu show copies spawned", U(shots), U(spawned));
    // Each copy's own end is an event of its flight: waited for, bounded by the watch.
    if (c.showsEnded - b.showsEnded >= shots) return Pending("spawned=%llu ended=%s", U(spawned), c.lastEndWhy);
}

// The flare arm: the flare the host made of the shooter's birth is a prop mirror here. More than the arm fires is a FAIL at
// once; the count reached is the event, and the verdict is said at it.
void JudgeFlare(const Spec& sp) {
    Watcher& w = g_w;
    const uint64_t now = FlaresInWorld();
    if (now < w.flares0) return WatcherFail(sp, "the flare props fell from %llu to %llu", U(w.flares0), U(now));
    const uint64_t seen = now - w.flares0;
    if (seen > static_cast<uint64_t>(sp.shots))
        return WatcherFail(sp, "%llu flare props appeared for %d shot(s)", U(seen), sp.shots);
    if (seen < static_cast<uint64_t>(sp.shots)) {
        if (Past(w.watchAt, kBound)) WatcherInvalid(sp, "the shooter's flare never appeared as a prop here within the bound");
        return;
    }
    Info("watcher DONE PASS arm=%s flares=%llu prop_mirrors=%llu (the flare crossed as a prop)", sp.name, U(seen),
         U(FlaresMirrored()));
    WatcherEnd();
}

}  // namespace

void WatcherTick(const Spec& sp) {
    Watcher& w = g_w;
    if (w.phase == WP::Done) return;
    Edge(w.startAt);
    if (w.hostReady.empty()) {
        // Either life's line: a watcher that joined for the second life reads only the lines said after its join.
        w.hostReady = HostReadyPrefix(sp);
        w.hostDone = HostDonePrefix(sp);
        DC::SeenHas(w.hostReady);  // arms the chat history before the host speaks
    }
    if (w.phase == WP::Setup) {
        if (!(coop::net_pump::IsWorldSettled() && coop::join_membership_sweep::HasLoadTailQuiesced()) || XD::Guard(sp.victim)) {
            if (Past(w.startAt, kBound)) WatcherInvalid(sp, "the watcher never settled with its guard held");
            return;
        }
        w.base = SH::GetCounters();
        // The victim holds no invincibility: Guard's role flag skips startInvinc, which would let the hit pass unnoticed.
        if (sp.victim) VictimBase();
        w.applied0 = AppliedBlasts();
        if (sp.show == Show::Prop) w.flares0 = FlaresInWorld();
        if (sp.show == Show::Made) w.made0 = MadeHere(sp);
        // The host's shooter fires only after this peer says it is ready, so a show copy before that is a shot from before
        // the join, which the host must not have told a joiner of.
        if (sp.join && w.base.showsSpawned)
            return WatcherFail(sp, "%llu show copy(ies) spawned at the join, before any shot of this life",
                               U(w.base.showsSpawned));
        DC::Say(sp.join ? WatcherReadyLine(sp) + " " + std::to_string(coop::net::NowMs()) : WatcherReadyLine(sp));
        w.phase = WP::Watch;
        w.watchAt = Clock::now();
        Info("watcher ready arm=%s (guard held, baseline taken)", sp.name);
        return;
    }
    const SH::LaneCounters c = SH::GetCounters();
    if (!w.hostSeen && DC::SeenHas(w.hostReady)) {
        w.hostSeen = true;
        w.watchAt = Clock::now();
    }
    if (c.refused > w.base.refused)
        return WatcherFail(sp, "a shot message was refused (%s), %llu in all", RisenReason(c, w.base),
                           U(c.refused - w.base.refused));
    if (c.showTicked > w.base.showTicked)
        return WatcherFail(sp, "a show copy's own Blueprint ticked (%llu): the copy was not made inert",
                           U(c.showTicked - w.base.showTicked));
    if (c.showUnsafe > w.base.showUnsafe)
        return WatcherFail(sp, "%llu show copy(ies) would not turn off", U(c.showUnsafe - w.base.showUnsafe));
    if (c.showFailed > w.base.showFailed)
        return WatcherFail(sp, "%llu show copy(ies) could not be made (the lane's own log line names the step)",
                           U(c.showFailed - w.base.showFailed));
    // The flare is no cue and no host line: the prop's appearing is the event.
    if (sp.show == Show::Prop) return JudgeFlare(sp);
    std::string rest;
    const bool  hostDone = DC::SeenRestOf(w.hostDone, &rest);
    const bool  cueOff = hostDone && rest.find("cue=off") != std::string::npos;
    Judge(sp, c, hostDone, cueOff, rest.find("hit=refused") != std::string::npos);
    if (w.phase == WP::Done) return;
    if (w.pending) {
        if (sp.join && rest.compare(0, 6, "life=1") == 0) {
            // The first life's end is the rig's rejoin marker: the run kills this watcher and a new one joins.
            Info("watcher life-1 shown arm=%s %s", sp.name, w.passText);
            return WatcherEnd();
        }
        Info("watcher DONE PASS arm=%s %s", sp.name, w.passText);
        return WatcherEnd();
    }
    if (Past(w.watchAt, kBound))
        WatcherInvalid(sp, hostDone ? "the show was not complete within the bound after the host's DONE"
                                    : "the host never said it was done");
}

void WatcherReset() {
    VictimReset();
    if (g_w.phase != WP::Done) XD::Unguard();
    g_w = Watcher{};
}

}  // namespace coop::dev::shots_drill::detail
