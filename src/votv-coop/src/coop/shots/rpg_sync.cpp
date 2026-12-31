// The gun owns the aim particle and the firing peer owns its simulated rockets. Host judgement gates display only.
// MTA relays only a projectile's birth (reference/mtasa-blue/Server/mods/deathmatch/logic/CGame.cpp:2953-3015) and lets each
// client fly it. A rocket steered by its shooter cannot be flown elsewhere, so its pose is streamed, as MTA streams a ped's.
#include "coop/shots/rpg_sync.h"
#include "coop/dev/rpg_guidance_drill.h"
#include "coop/dev/rpg_hardening_drill.h"
#include "shot_view.h"

#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/net/session_rpg.h"
#include "coop/player/hand_item.h"
#include "coop/player/hit_judge.h"
#include "coop/player/players_registry.h"
#include "coop/player/puppet_drive.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster_ledger.h"
#include "coop/session/net_pump.h"
#include "coop/shots/shot_counters.h"
#include "coop/shots/shot_cue.h"
#include "coop/shots/shot_judge.h"
#include "coop/shots/shot_outbox.h"
#include "coop/shots/shot_registry.h"
#include "coop/shots/shot_rows.h"
#include "coop/shots/shot_show.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/devices/rpg.h"
#include "ue_wrap/engine/engine.h"

#include <array>
#include <cmath>

namespace coop::shots::rpg {
namespace {

namespace E = ue_wrap::engine;
namespace Gun = ue_wrap::rpg;
namespace H = dev::rpg_hardening_drill;
using coop::players::SlotMask;
using ue_wrap::FRotator;
using ue_wrap::FVector;

constexpr uint64_t kAimLeaseMs = 1000;
// A mirror whose laser write failed is not written again before this, as a rocket's copy waits after a failed move.
constexpr uint64_t kAimRetryMs = 1000;
constexpr uint64_t kWarningIntervalMs = 5000;
constexpr int kHostSlot = 0;
static_assert(registry::kCap <= net::kRpgPoseGroups * net::kRpgPoseRowsPerGroup);

// The laser is the end of the launcher's look trace: prop_funGun_rpg_C's look traces 10000 cm from the holder's eye view
// point along its forward. The host holds a client's point to that reach from the puppet's eye, plus slack for the eye's
// lag, and to the puppet's streamed aim beyond kLaserNearCm, where the eye's lag no longer turns the direction around.
constexpr float kLaserTraceCm = 10000.f;
constexpr float kLaserSlackCm = 500.f;
constexpr float kLaserNearCm = 300.f;

struct Aim {
    uint64_t untilMs = 0;
    FVector point;
    ue_wrap::CachedObjRef mirror;
    bool shown = false;
    bool dirty = false;
    bool rebind = true;  // a hand mirror was made for the slot (or none was looked for yet)
    uint64_t retryAtMs = 0;  // a write to this mirror failed: none before then
};

std::array<Aim, net::kMaxPeers> g_aim;
Aim g_drillAim;
std::array<uint32_t, net::kMaxPeers> g_viewerWorld{1};
uint32_t g_nextViewerWorld = 1;
uint32_t g_sample = 0;
uint64_t g_nextSampleMs = 0;
uint64_t g_sendOffUntil = 0;
bool g_ownAim = false;
std::array<bool, net::kMaxPeers> g_laserSaid{};

// Each field that fails to read is warned of on its own 5 s timer, with how often it has failed.
enum Field : uint8_t { kMirrorAim, kOldMirror, kDepartedMirror, kRocket, kOwnAim, kMirrorSetup, kFieldCount };
constexpr const char* kFieldNames[kFieldCount] = {"mirrored aim particle", "previous mirrored aim particle",
                                                  "departed mirrored aim particle", "rocket transform", "aim particle",
                                                  "RPG hand mirror setup"};
struct Warning {
    uint64_t nextMs = 0;
    uint32_t count = 0;
};
std::array<Warning, kFieldCount> g_warnings;

void ReportReadFailure(Field field) {
    Warning& w = g_warnings[field];
    ++w.count;
    const uint64_t now = net::NowMs();
    if (now < w.nextMs) return;
    UE_LOGW("rpg: could not sample %s (#%u)", kFieldNames[field], w.count);
    w.nextMs = now + kWarningIntervalMs;
}

bool PointFinite(const FVector& p) {
    return std::isfinite(p.X) && std::isfinite(p.Y) && std::isfinite(p.Z);
}

FVector Point(const float (&p)[3]) { return {p[0], p[1], p[2]}; }

bool Same(const FVector& a, const FVector& b) { return a.X == b.X && a.Y == b.Y && a.Z == b.Z; }

void SetPoint(float (&out)[3], const FVector& p) {
    out[0] = p.X;
    out[1] = p.Y;
    out[2] = p.Z;
}

bool HandIsRpg(int slot) {
    return hand_item::HeldClassIsA(static_cast<uint8_t>(slot), FindRow(kRpgRow)->heldClass);
}

// The point goes with the write when the aim changed; a write that fails leaves it dirty for the next one.
bool WriteAimState(void* mirror, Aim& aim, bool show) {
    const FVector* point = show && (show != aim.shown || aim.dirty) ? &aim.point : nullptr;
    if (H::Red(H::Fault::AimDirty)) aim.dirty = false;  // [dev] the red: a failed write forgets its point
    if (H::FailAimWrite() || !Gun::SetAimPoint(mirror, show, point)) return false;
    aim.shown = show;
    aim.dirty = false;
    return true;
}

// The slot's hand mirror as hand_item holds it now. A previous mirror that will not hide is said and let go: the new one
// is bound all the same.
void Rebind(int slot, Aim& aim) {
    aim.rebind = false;
    void* mirror = hand_item::MirrorActorForSlot(static_cast<uint8_t>(slot));
    if (aim.mirror.Is(mirror)) return;
    if (void* old = aim.mirror.Get(); old && !Gun::SetAimPoint(old, false)) ReportReadFailure(kOldMirror);
    aim.mirror.Reset();
    aim.shown = false;
    aim.dirty = true;
    aim.retryAtMs = 0;
    if (Gun::IsLauncher(mirror)) aim.mirror.Set(mirror);
}

void WriteAim(int slot, Aim& aim, uint64_t now) {
    const bool show = now < aim.untilMs;
    if (!show) aim.untilMs = 0;
    if (aim.rebind || (show && !aim.mirror.Get())) Rebind(slot, aim);
    void* mirror = aim.mirror.Get();
    if (!mirror) {
        // Nothing to show it on; the next mirror made for the slot rebinds.
        aim.shown = show;
        aim.dirty = false;
        return;
    }
    if (now < aim.retryAtMs) return;
    const bool changed = show != aim.shown || aim.dirty;
    if (!WriteAimState(mirror, aim, show)) {
        aim.retryAtMs = now + kAimRetryMs;
        return ReportReadFailure(kMirrorAim);
    }
    if (changed && dev::rpg_guidance_drill::Measuring()) dev::rpg_guidance_drill::ObserveAim(mirror, show, aim.point);
}

void ClearShooter(int slot) {
    Aim& aim = g_aim[slot];
    if (void* mirror = aim.mirror.Get(); mirror && !Gun::SetAimPoint(mirror, false)) ReportReadFailure(kDepartedMirror);
    aim = Aim{};
    g_laserSaid[slot] = false;
    show::OnRpgShooterLeft(slot);
}

void OnSlotReplaced(int slot, const roster_ledger::Row& old, const roster_ledger::Row&) {
    if (!old.occupied()) return;
    if (!H::Red(H::Fault::Occupant)) ClearShooter(slot);  // [dev] the red: the old occupant's copies stay
    if (slot != kHostSlot) g_viewerWorld[slot] = 0;
}

// Every viewer gets every pose. MTA relays a projectile only to cameras within 400 m
// (reference/mtasa-blue/Server/mods/deathmatch/logic/CGame.cpp:86) and thins its player streams by zone; here a rocket is
// seen from far, lives 30 s at most and there are few of them.
SlotMask Viewers(net::Session& session, int shooter) {
    SlotMask viewers;
    if (shooter != kHostSlot) viewers.Set(kHostSlot);
    for (int slot = 1; slot < net::kMaxPeers; ++slot) {
        if (slot == shooter || !session.IsSlotWorldReady(slot)) continue;
        viewers.Set(slot);
    }
    return viewers;
}

void Relay(net::Session& session, int shooter, const net::RpgPoseBody& body, SlotMask viewers) {
    viewers.ForEach([&](int viewer) {
        if (viewer != kHostSlot) coop::net::RpgWire::Send(session, shooter, viewer, body);
    });
}

void Apply(int shooter, const net::RpgPoseBody& pose, uint64_t now) {
    if (pose.group == 0 && pose.laserState != net::RpgLaser::Unavailable) {
        Aim& aim = g_aim[shooter];
        const bool visible = pose.laserState == net::RpgLaser::On;
        const FVector point = visible ? Point(pose.laser) : FVector{};
        // A lease edge is a change of its own (Tick); a point moved under a shown laser marks the aim.
        if (visible && !Same(point, aim.point)) aim.dirty = true;
        aim.point = point;
        aim.untilMs = visible ? now + kAimLeaseMs : 0;
    }
    for (int i = 0; i < pose.count; ++i)
        show::ApplyRpgPose(static_cast<uint8_t>(shooter), pose.sample, pose.rockets[i]);
}

// HOST: a client's laser point lies within its look trace's reach of the puppet's eye and along its streamed aim.
const char* LaserRefusal(int shooter, const float (&laser)[3]) {
    if (H::Red(H::Fault::LaserReach)) return nullptr;  // [dev] the red: the point is taken as it came
    coop::RemotePlayer& rp = coop::puppet_drive::Puppet(shooter);
    FVector eye{};
    if (!rp.valid() || !rp.HasPose() || !rp.TryGetEyePosition(eye)) return "laser with no eye";
    const FVector at = Point(laser);
    const float dx = at.X - eye.X, dy = at.Y - eye.Y, dz = at.Z - eye.Z;
    const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (!(distance <= kLaserTraceCm + kLaserSlackCm)) return "laser out of reach";
    if (distance > kLaserNearCm &&
        !(hit_judge::FacingCosine(rp.GetLatestAimDirection(), eye, at) >= hit_judge::kFacingCosine))
        return "laser not facing";
    return nullptr;
}

void JudgeLaser(int shooter, net::RpgPoseBody& pose) {
    if (shooter == kHostSlot || pose.group != 0) return;
    if (!HandIsRpg(shooter)) {
        pose.laserState = net::RpgLaser::Off;
        return;
    }
    if (pose.laserState != net::RpgLaser::On) return;
    const char* why = LaserRefusal(shooter, pose.laser);
    H::OnLaserJudged(shooter, pose.laser, why == nullptr);
    if (!why) return;
    pose.laserState = net::RpgLaser::Off;
    ++detail::MutCounters().rpgLaserRefused;
    if (!g_laserSaid[shooter]) {
        g_laserSaid[shooter] = true;
        UE_LOGI("shots: RPG laser refused slot=%d (%s); counted from here on", shooter, why);
    }
}

void JudgeAndRelay(net::Session& session, int shooter, net::RpgPoseBody& pose, uint64_t now) {
    const SlotMask viewers = Viewers(session, shooter);
    JudgeLaser(shooter, pose);
    int accepted = 0;
    for (int i = 0; i < pose.count; ++i) {
        if (judge::PrepareRpgPose(static_cast<uint8_t>(shooter), pose.sample, pose.rockets[i], now, viewers))
            pose.rockets[accepted++] = pose.rockets[i];
    }
    pose.count = static_cast<uint8_t>(accepted);
    if (viewers.Has(kHostSlot)) Apply(shooter, pose, now);
    Relay(session, shooter, pose, viewers);
}

struct OwnFlight {
    net::RpgPoseBody poses[net::kRpgPoseGroups]{};
    int n = 0;
};

// A rocket's sampled pose. A rotation that does not read is the actor's forward, so the pose still carries the place.
bool PackRocketPose(void* actor, uint16_t seq, net::RpgRocketPose& rocket) {
    FVector pos{};
    FRotator rot{};
    auto read = Gun::ReadRocketPose(actor, pos, rot);
    if (read == Gun::RocketPoseRead::Complete && H::FailRotationRead()) read = Gun::RocketPoseRead::PositionOnly;
    if (read == Gun::RocketPoseRead::Unavailable || !PointFinite(pos)) return false;
    if (read == Gun::RocketPoseRead::PositionOnly || !std::isfinite(rot.Pitch) ||
        !std::isfinite(rot.Yaw) || !std::isfinite(rot.Roll)) {
        if (H::Red(H::Fault::Rotation)) return false;  // [dev] the red: a partial read drops the pose
        const FVector direction = E::GetActorForwardVector(actor);
        const float length = std::hypot(direction.X, direction.Y, direction.Z);
        if (!std::isfinite(length) || length == 0.f) return false;
        rot = FacingOf(FVector{direction.X / length, direction.Y / length, direction.Z / length});
    }
    rocket.shotSeq = seq;
    SetPoint(rocket.pos, pos);
    rocket.rot[0] = ue_wrap::NormalizeAxis(rot.Pitch);
    rocket.rot[1] = ue_wrap::NormalizeAxis(rot.Yaw);
    rocket.rot[2] = ue_wrap::NormalizeAxis(rot.Roll);
    return true;
}

void SampleRocket(void* actor, uint16_t seq, void* context) {
    net::RpgRocketPose rocket{};
    if (!PackRocketPose(actor, seq, rocket)) return ReportReadFailure(kRocket);
    auto& frame = *static_cast<OwnFlight*>(context);
    net::RpgPoseBody& pose = frame.poses[frame.n++ / net::kRpgPoseRowsPerGroup];
    pose.rockets[pose.count++] = rocket;
}

void SampleOwn(net::Session& session, uint64_t now) {
    if (now < g_nextSampleMs) return;
    g_nextSampleMs = now + static_cast<uint64_t>(coop::net::RpgWire::SampleIntervalMs(session));
    const bool host = session.role() == net::Role::Host;
    // A rocket's end is found by this sample's walk of the registry, not by a destroy listener (coop/element/death_seam):
    // the sample walks the flying rockets for their places anyway while one flies.
    if (registry::WatchingRpgs()) {
        uint16_t retired[registry::kCap];
        const size_t n = registry::TakeRetiredRpgs(retired, registry::kCap);
        for (size_t i = 0; i < n; ++i) {
            if (host) cue::SendSpent(kHostSlot, retired[i]);
            else outbox::QueueRetire(retired[i]);
        }
    }
    if (!session.AnyWorldReadyPeer()) return;

    OwnFlight frame;
    registry::VisitFlyingRpgs(&SampleRocket, &frame);
    // Read at each sample: the launcher's tick writes the aim point and nothing announces it. The laser's switch is read
    // with it.
    bool visible = false;
    FVector point{};
    void* launcher = hand_item::LocalHandActor();
    const bool aimRead = !Gun::IsLauncher(launcher) || (Gun::ReadAimPoint(launcher, visible, point) && PointFinite(point));
    if (!aimRead) {
        ReportReadFailure(kOwnAim);
    } else {
        if (g_ownAim && !visible) g_sendOffUntil = now + kAimLeaseMs;
        g_ownAim = visible;
    }
    if ((!aimRead || !visible) && frame.n == 0 && now >= g_sendOffUntil) return;

    net::RpgPoseBody& first = frame.poses[0];
    first.laserState = !aimRead ? net::RpgLaser::Unavailable : visible ? net::RpgLaser::On : net::RpgLaser::Off;
    if (first.laserState == net::RpgLaser::On) SetPoint(first.laser, point);
    ++g_sample;
    for (int group = 0; group < net::kRpgPoseGroups; ++group) {
        net::RpgPoseBody& pose = frame.poses[group];
        if (group != 0 && pose.count == 0) break;
        pose.group = static_cast<uint8_t>(group);
        pose.sample = g_sample;
        if (dev::rpg_guidance_drill::Measuring()) dev::rpg_guidance_drill::OwnSample(pose);
        if (host) JudgeAndRelay(session, kHostSlot, pose, now);
        else coop::net::RpgWire::Send(session, 0, kHostSlot, pose);
    }
}

}  // namespace

void Install() {
    static const bool subscribed = [] {
        roster_ledger::SubscribeSlotReplaced(&OnSlotReplaced);
        return true;
    }();
    (void)subscribed;
}

void Tick(net::Session& session) {
    const bool host = session.role() == net::Role::Host;
    if (!host && !coop::net_pump::IsWorldSettled()) return;
    const uint64_t now = net::NowMs();
    SampleOwn(session, now);
    const int self = players::Registry::Get().LocalPeerId();
    for (int slot = 0; slot < net::kMaxPeers; ++slot) {
        if (slot == self || !roster_ledger::Occupied(slot)) continue;
        if (host && !session.IsSlotWorldReady(slot)) continue;
        for (int group = 0; group < net::kRpgPoseGroups; ++group) {
            net::RpgPoseBody pose{};
            if (!coop::net::RpgWire::Take(session, slot, group, pose)) continue;
            if (host) JudgeAndRelay(session, slot, pose, now);
            else Apply(slot, pose, now);
        }
        // Written on a change alone: a moved point, a lease's start or end, a new mirror. Nothing else moves the mirror's
        // particle, since the mirror's tick is off (PrepareHandMirror), so there is no drift to read for.
        Aim& aim = g_aim[slot];
        if (aim.dirty || aim.rebind || aim.shown != (now < aim.untilMs)) WriteAim(slot, aim, now);
    }
}

void OnPeerWorldReady(int slot) {
    if (++g_nextViewerWorld == 0) ++g_nextViewerWorld;
    g_viewerWorld[slot] = g_nextViewerWorld;
}

uint32_t ViewerWorld(int slot) { return g_viewerWorld[slot]; }

void PrepareHandMirror(uint8_t slot, void* launcher) {
    if (slot < net::kMaxPeers) g_aim[slot].rebind = true;
    if (!Gun::IsLauncher(launcher)) return;
    if (!E::SetActorTickEnabled(launcher, false) || !Gun::PrepareAimPointMirror(launcher)) ReportReadFailure(kMirrorSetup);
}

void OnWorldChange(bool disconnecting) {
    if (disconnecting) {
        for (int slot = 0; slot < net::kMaxPeers; ++slot) ClearShooter(slot);
        g_viewerWorld = {1};
        g_warnings = {};
    }
    g_aim = {};
    g_laserSaid = {};
    g_nextSampleMs = 0;
    g_sendOffUntil = 0;
    g_ownAim = false;
}

void OnSlotReplacedForDrill(int slot) {
    roster_ledger::Row old;
    old.playerNo = 1;
    OnSlotReplaced(slot, old, roster_ledger::Row{});
}

bool WriteAimForDrill(void* launcher, bool show, const FVector* point) {
    if (point) {
        g_drillAim.point = *point;
        g_drillAim.dirty = true;
    }
    return WriteAimState(launcher, g_drillAim, show);
}

void ResetAimForDrill() { g_drillAim = Aim{}; }

bool PackRocketPoseForDrill(void* actor, uint16_t seq, net::RpgRocketPose& out) { return PackRocketPose(actor, seq, out); }

}  // namespace coop::shots::rpg
