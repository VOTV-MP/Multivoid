// coop/dev/laptop_part_drill.cpp -- [dev] the laptop part drill's legs: one peer carries, pulls or throws a part while
// the other observes, then the client judges its copies against the host's resting layout. The join, park and far arms
// are laptop_part_drill_arms.cpp's. The row is config_registry_rows_dev_laptop_parts.inc's.

#include "coop/dev/laptop_part_drill.h"
#include "coop/dev/laptop_part_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/dev/director/aimed_grab.h"
#include "coop/dev/director/director.h"
#include "coop/dev/director/input_stub.h"
#include "coop/dev/director/routes.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/interactables/laptop_parts.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "harness/autotest/peer_signal.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/devices/laptop.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_physics.h"
#include "ue_wrap/engine/engine_skel_physics.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <memory>
#include <optional>
#include <string_view>

namespace coop::dev::laptop_part_drill {
namespace {

namespace E = ue_wrap::engine;
namespace D = coop::director;
namespace P = harness::autotest::peer_signal;
namespace M = coop::dev::drill_marker;
using detail::CableMeasure;
using detail::kCableToleranceCm;
using detail::kTag;
using detail::Mode;
using coop::rig_verdict::Outcome;
using ue_wrap::laptop::EquipmentPart;
using Clock = std::chrono::steady_clock;
constexpr int kParts = static_cast<int>(EquipmentPart::Count);
constexpr float kMovedCm = 15.f;
constexpr uint32_t kHeldToken = 0x20000;
constexpr float kClientGrabReachCm = 150.f;
constexpr float kPullRunoutCm = 100.f;
constexpr float kThrowSpeedCmS = 150.f;
D::InputStub g_firePress{L"InpActEvt_fire_K2Node_InputActionEvent_58"};

enum class Phase {
    Idle, WaitWorld, WaitObserver, Walking, Aiming, WaitGrab, WaitDrive, Moving, Throwing, WaitRelease, WaitResult,
    Observe, Rest, Finished
};
struct Run {
    Phase phase = Phase::Idle;
    int leg = 0;
    bool hostHolds = false;
    bool throwHeld = false;
    std::optional<EquipmentPart> cable;
    std::optional<EquipmentPart> movePart;
    int observerSender = -1;
    Clock::time_point deadline{};
    Clock::time_point pullDeadline{};
    std::shared_ptr<D::BackgroundWalk> walk;
    std::optional<D::AimedGrab> grab;
    ue_wrap::FVector grabOrigin{};
    ue_wrap::FVector heldAt{};
    ue_wrap::FVector observedAt{};
    bool sawMovement = false;
    bool sawDrive = false;
    bool aimAnnounced = false;
    bool aimAcknowledged = false;
    bool restSent = false;
    bool heldSent = false;
    bool heldChecked = false;
    uint32_t samplesAtLeg = 0;
    uint32_t heldLayouts = 0;
    float greatestCableCm = 0.f;
};
Run g_run;

int LegCount() { return g_run.cable || g_run.throwHeld || g_run.movePart ? 1 : kParts; }

bool MeasurePull(CableMeasure& out) { return detail::MeasureCable(*g_run.cable, out); }

std::string Signal(const char* kind) { return std::string("laptop-parts-") + kind + std::to_string(g_run.leg); }

void Step(Phase phase) {
    g_run.phase = phase;
    g_run.deadline = Clock::now() + std::chrono::seconds(120);
}

void Finish(Outcome outcome, const char* reason) {
    if (g_run.walk) D::CancelBackgroundWalk(*g_run.walk);
    g_run.phase = Phase::Finished;
    if (outcome != Outcome::Pass)
        P::Mark("laptop-parts-ended", std::string(outcome == Outcome::Fail ? "FAIL " : "INVALID ") + reason);
    rig_verdict::Say(kTag, outcome, "leg %d -- %s", g_run.leg, reason);
}

EquipmentPart PartIndex() {
    if (g_run.throwHeld) return EquipmentPart::Mouse;
    return g_run.cable.value_or(g_run.movePart.value_or(static_cast<EquipmentPart>(g_run.leg)));
}

void* Part() {
    return ue_wrap::laptop::EquipmentActor(PartIndex());
}

float DistanceSquared(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    const float dx = a.X - b.X;
    const float dy = a.Y - b.Y;
    const float dz = a.Z - b.Z;
    return dx * dx + dy * dy + dz * dz;
}

bool SawThrow(void* part) {
    ue_wrap::FVector linear{}, angular{};
    if (!E::GetActorRootPhysicsVelocity(part, linear, angular)) return false;
    const float speed = std::hypot(linear.X, linear.Y);
    if (speed < kThrowSpeedCmS) return false;
    UE_LOGI("laptop_part_drill: fire input released the mouse at %.1f cm/s horizontally", speed);
    return true;
}

void BeginLeg(bool host) {
    if (g_run.leg == LegCount()) return;
    g_run.sawDrive = false;
    g_run.aimAnnounced = false;
    g_run.aimAcknowledged = false;
    g_run.greatestCableCm = 0.f;
    g_run.pullDeadline = {};
    g_run.restSent = false;
    g_run.heldSent = g_run.heldChecked = false;
    g_run.samplesAtLeg = laptop_parts::HostStreamSamples();
    g_run.heldLayouts = laptop_parts::ClientHeldLayouts(static_cast<uint8_t>(PartIndex()));
    const bool holder = host == g_run.hostHolds;
    if (holder) {
        Step(Phase::WaitObserver);
    } else {
        g_run.sawMovement = false;
        g_run.observerSender = host ? 1 : 0;
        Step(Phase::Observe);
        P::Mark(Signal("ready").c_str());
    }
}

bool WalkWithPart(void* player, void* part) {
    ue_wrap::FVector playerAt{};
    if (!E::TryGetActorLocation(player, playerAt) || !E::TryGetActorLocation(part, g_run.heldAt)) return false;
    CableMeasure cable;
    if (g_run.cable && !MeasurePull(cable)) return false;
    const auto eye = E::GetCameraLocation();
    const float ring = cable.limit + kClientGrabReachCm + kPullRunoutCm;
    const auto stands = g_run.cable
        ? D::ReachableStandpoints(player, cable.mount, ring, 24, 25.f)
        : D::ReachableStandpoints(player, playerAt, 160.f, 24, 28.f);
    const auto goal = std::find_if(stands.begin(), stands.end(), [&](const auto& at) {
        if (!g_run.cable) {
            const float x = at.X - playerAt.X;
            const float y = at.Y - playerAt.Y;
            const float outward = x * (playerAt.X - g_run.grabOrigin.X) + y * (playerAt.Y - g_run.grabOrigin.Y);
            if (outward <= 0.f || ue_wrap::trace::LineBlockedStatDyn(player, playerAt, at) != 0) return false;

            // The other peer can stand next to the grabber. Check for pawns on the exit path
            // past the starting capsule, where they can block the director's destination.
            const float step = 45.f / std::hypot(x, y);
            const ue_wrap::FVector start{playerAt.X + x*step, playerAt.Y + y*step, playerAt.Z};
            const uint8_t objects[] = {2};
            void* ignore[] = {player};
            ue_wrap::trace::Hit hit{};
            return ue_wrap::trace::LineHitForObjects(player, start, at, objects, 1, ignore, 1, &hit) && !hit.blocked;
        }

        // Stay on the grabber's side of the desk and leave room for the body to follow the cable.
        const float x = at.X - cable.mount.X;
        const float y = at.Y - cable.mount.Y;
        if (x * (eye.X - cable.mount.X) + y * (eye.Y - cable.mount.Y) <= 0.f) return false;
        const float fraction = (cable.limit + kCableToleranceCm) / std::hypot(x, y);
        const ue_wrap::FVector end{cable.mount.X + x*fraction, cable.mount.Y + y*fraction, g_run.heldAt.Z + 25.f};
        const uint8_t objects[] = {0, 1};
        void* ignore[] = {part};
        ue_wrap::trace::Hit hit{};
        return ue_wrap::trace::LineHitForObjects(player, g_run.heldAt, end, objects, 2, ignore, 1, &hit) && !hit.blocked;
    });
    if (goal == stands.end()) return false;
    if (g_run.cable)
        UE_LOGI("[PC-CABLE-DRILL] walking to (%.0f,%.0f,%.0f) on the %.0f cm pull ring", goal->X, goal->Y, goal->Z, ring);
    g_run.walk = D::StartBackgroundWalk(*goal, g_run.cable ? 25.f : 28.f, 30, true, part);
    return true;
}

// The height a player stands at on the floor in front of the part: the floor under a point 95 cm from the part toward
// the player, raised by the player's own height over its floor. The PC stands on another floor than a joined player's
// spawn, and a ring at the player's own height names stands in the air above the room.
bool StandHeight(void* player, const ue_wrap::FVector& playerAt, const ue_wrap::FVector& centre, float& z) {
    ue_wrap::trace::Hit under{}, floor{};
    if (!ue_wrap::trace::LineHitStatDyn(player, playerAt, {playerAt.X, playerAt.Y, playerAt.Z - 400.f}, &under) ||
        !under.blocked) return false;
    const float dx = playerAt.X - centre.X, dy = playerAt.Y - centre.Y, d = std::hypot(dx, dy);
    if (d < 1.f) return false;
    const ue_wrap::FVector probe{centre.X + dx / d * 95.f, centre.Y + dy / d * 95.f, centre.Z + 20.f};
    if (!ue_wrap::trace::LineHitStatDyn(player, probe, {probe.X, probe.Y, probe.Z - 600.f}, &floor) || !floor.blocked)
        return false;
    z = floor.point.Z + (playerAt.Z - under.point.Z);
    return true;
}

bool WalkToPart(void* player, void* part) {
    ue_wrap::FVector centre{}, extent{}, playerAt{};
    if (!E::GetActorBounds(part, true, centre, extent) || !E::TryGetActorLocation(player, playerAt)) return false;
    const float eye = E::GetCameraLocation().Z - playerAt.Z;
    float standZ = playerAt.Z;
    const bool haveZ = StandHeight(player, playerAt, centre, standZ);
    UE_LOGI("laptop_part_drill: the stands about the part are asked at z %.0f (%s)", standZ,
            haveZ ? "the floor before the desk" : "the player's own height");
    for (const float ring : {95.f, 65.f, 125.f}) {
        const auto stands = D::ReachableStandpoints(player, centre, ring, 12, 28.f, &standZ);
        const auto goal = std::find_if(stands.begin(), stands.end(), [&](const auto& at) {
            ue_wrap::trace::Hit hit{};
            return ue_wrap::trace::LineHitStatDyn(player, {at.X, at.Y, at.Z + eye}, centre, &hit) &&
                (!hit.blocked || hit.actor == part);
        });
        if (goal != stands.end()) {
            g_run.walk = D::StartBackgroundWalk(*goal, 28.f, 90, false, part);
            return true;
        }
    }
    return false;
}

bool Ready(net::Session& session, bool host) {
    if (host) {
        const auto* puppet = players::Registry::Get().Puppet(1);
        return session.IsSlotWorldReady(1) && puppet && puppet->valid() && puppet->HasPose();
    }
    static const bool red = config::ResolveFlag(config_registry::rows::laptop_part_hold_off);
    return net_pump::HasAnnouncedWorldReady() && (red || laptop_parts::ClientHasLayout());
}

}  // namespace

void Tick(net::Session& session) {
    if (Mode().empty() || g_run.phase == Phase::Finished || detail::ArmsTick(session)) return;
    const bool host = session.role() == net::Role::Host;
    void* const player = players::Registry::Get().Local();
    if (g_run.phase == Phase::Idle) {
        if (!P::Begin(kTag)) {
            g_run.phase = Phase::Finished;
            return;
        }
        M::Enable();
        g_run.hostHolds = Mode().starts_with("host");
        g_run.throwHeld = Mode() == "host-throw" || Mode() == "client-throw";
        if (Mode().ends_with("-case")) g_run.cable = EquipmentPart::Case;
        if (Mode().ends_with("-zip")) g_run.cable = EquipmentPart::ZipSlot;
        constexpr std::string_view kPartsByName[] = {"case-carry", "keyboard", "mouse", "zip-carry", "speaker"};
        static_assert(std::size(kPartsByName) == kParts);
        for (int i = 0; i < kParts; ++i) {
            if (Mode() == std::string(g_run.hostHolds ? "host-" : "client-") + std::string(kPartsByName[i]))
                g_run.movePart = static_cast<EquipmentPart>(i);
        }
        if (Mode() != "host" && Mode() != "client" &&
            Mode() != "host-case" && Mode() != "client-case" && Mode() != "host-zip" && Mode() != "client-zip" &&
            !g_run.throwHeld && !g_run.movePart) {
            Finish(Outcome::Invalid, "unknown equipment drill mode");
            return;
        }
        g_run.phase = Phase::WaitWorld;
    }
    if (g_run.phase == Phase::WaitWorld) {
        if (!player || !session.connected() || !Ready(session, host) || !Part()) return;
        BeginLeg(host);
    }

    std::string mark;
    if (P::Peek("laptop-parts-ended", mark)) {
        if (g_run.walk) D::CancelBackgroundWalk(*g_run.walk);
        g_run.phase = Phase::Finished;
        // The host says the client's verdict as its own: the rig waits on the host's line.
        if (host)
            rig_verdict::Say(kTag, mark.rfind("FAIL", 0) == 0 ? Outcome::Fail : Outcome::Invalid, "leg %d -- the client: %s",
                             g_run.leg, mark.c_str());
        return;
    }
    if (g_run.leg == LegCount()) {
        if (host) Finish(Outcome::Pass, g_run.throwHeld ? "fire input launched the mouse and both peers saw it release" :
                         g_run.cable ? "both peers saw the cable hold and the part release" :
                         g_run.movePart ? "both peers saw the selected part move and release" :
                                          "both peers saw every part move and release");
        else g_run.phase = Phase::Finished;
        return;
    }
    if (Clock::now() >= g_run.deadline) {
        Finish(Outcome::Invalid, "a peer, the walk or the native grab did not reach its next event");
        return;
    }

    void* const part = Part();
    switch (g_run.phase) {
    case Phase::WaitObserver: {
        if (!P::Peek(Signal("ready").c_str(), mark)) break;
        if (!part || !WalkToPart(player, part)) {
            Finish(Outcome::Invalid, "could not find a reachable stand with a clear line to the part");
            break;
        }
        Step(Phase::Walking);
        break;
    }
    case Phase::Walking:
        if (g_run.walk && g_run.walk->state.load() == 0) break;
        if (!g_run.walk || g_run.walk->state.load() != 1 || !part) {
            Finish(Outcome::Invalid, "the director could not walk to the part");
            break;
        }
        g_run.walk.reset();
        if (!E::TryGetActorLocation(part, g_run.grabOrigin)) {
            Finish(Outcome::Invalid, "the part's position could not be read before the grab");
            break;
        }
        g_run.grab.emplace(player, part);
        if (!host) g_run.grab->HoldAtAim();
        Step(Phase::Aiming);
        break;
    case Phase::Aiming: {
        const D::GrabState state = g_run.grab->Tick();
        if (!host && g_run.grab->Aimed()) {
            if (!g_run.aimAnnounced) {
                P::Mark(Signal("aimed").c_str());
                g_run.aimAnnounced = true;
            }
            if (!P::Peek(Signal("aim-ready").c_str(), mark)) break;
            if (E::ReadMainPlayerHitActor(player) != part) {
                Finish(Outcome::Invalid, "the client's aim no longer reaches the equipment");
                break;
            }
            if (!D::CallOnPlayer(player, L"InpActEvt_use_K2Node_InputActionEvent_41") ||
                !D::CallOnPlayer(player, L"InpActEvt_use_K2Node_InputActionEvent_42")) {
                Finish(Outcome::Invalid, "could not fire the client's use input");
                break;
            }
            Step(Phase::WaitGrab);
            break;
        }
        if (state == D::GrabState::Working) break;
        if (state == D::GrabState::Failed) {
            Finish(Outcome::Invalid, g_run.grab->Why());
            break;
        }
        [[fallthrough]];
    }
    case Phase::WaitGrab:
        if (!host && D::Grabbing(player) == part) {
            Finish(Outcome::Fail, "the client picked up its local copy");
            break;
        }
        if (!host && laptop_parts::ClientHeldPart() != static_cast<int>(PartIndex())) {
            if (!laptop_parts::ClientHasRequestedHold())
                Finish(Outcome::Fail, "the host did not accept the client's native grab input");
            break;
        }
        if (g_run.throwHeld) {
            Step(Phase::Throwing);
            break;
        }
        Step(Phase::WaitDrive);
        [[fallthrough]];
    case Phase::WaitDrive:
        // The host holder's word that its hold is on the wire: a marker behind the stream's first layout of the hold, or
        // at once when no stream runs; the client observer judges at it that a layout showed the part held.
        if (host && !g_run.heldSent && (!laptop_parts::HostStreaming() ||
                                        laptop_parts::HostStreamSamples() > g_run.samplesAtLeg)) {
            M::Send(session, M::Tag::kLaptopParts, kHeldToken + static_cast<uint32_t>(g_run.leg));
            g_run.heldSent = true;
        }
        if (!g_run.cable && !P::Peek(Signal("held").c_str(), mark)) break;
        if (!WalkWithPart(player, part)) {
            Finish(Outcome::Invalid, "could not find a route away from the desk while holding the part");
            break;
        }
        Step(Phase::Moving);
        break;
    case Phase::Moving: {
        ue_wrap::FVector at{};
        if ((host ? D::Grabbing(player) != part
                  : laptop_parts::ClientHeldPart() != static_cast<int>(PartIndex())) ||
            !E::TryGetActorLocation(part, at)) {
            Finish(Outcome::Invalid, "the player lost the local grab");
            break;
        }
        const int walkState = g_run.walk->state.load();
        if (g_run.cable) {
            CableMeasure cable;
            if (!MeasurePull(cable)) {
                Finish(Outcome::Invalid, "could not read the held part's two cable endpoints");
                break;
            }
            g_run.greatestCableCm = (std::max)(g_run.greatestCableCm, cable.length);
            if (cable.length > cable.limit + kCableToleranceCm) {
                UE_LOGI("[PC-CABLE-DRILL] holder measured %.1f cm for a %.1f cm joint", cable.length, cable.limit);
                Finish(Outcome::Fail, "the holder pulled the part beyond the cable limit");
                break;
            }
            if (walkState == 1) {
                // Face the desk from beyond the cable plus grab reach. The player's target
                // stays on this side of the desk while the cable holds the part back.
                const auto eye = E::GetCameraLocation();
                const float eyeDistance = std::sqrt(DistanceSquared(eye, cable.mount));
                if (g_run.pullDeadline == Clock::time_point{}) {
                    const ue_wrap::FVector aim{cable.mount.X, cable.mount.Y, eye.Z};
                    E::SetControlRotation(E::GetController(player), D::LookAt(eye, aim));
                    g_run.pullDeadline = Clock::now() + std::chrono::seconds(3);
                    break;
                }
                E::MainPlayerGrabState grab{};
                const bool gotReach = !host || E::ReadMainPlayerGrabState(player, grab);
                const float reach = host ? grab.grabLen : kClientGrabReachCm;
                if (!gotReach || eyeDistance - reach <= cable.limit + kCableToleranceCm ||
                    cable.length < cable.limit - kCableToleranceCm) {
                    if (Clock::now() < g_run.pullDeadline) break;
                    UE_LOGI("[PC-CABLE-DRILL] eye distance %.1f cm, cable length %.1f cm, limit %.1f cm",
                            eyeDistance, cable.length, cable.limit);
                    Finish(Outcome::Invalid, "the outward pull did not put the cable under tension");
                    break;
                }
            }
        }
        if (walkState == 0) break;
        if (walkState != 1) {
            Finish(Outcome::Invalid, "the carry walk did not reach its destination");
            break;
        }
        // The client holder walks on the host's word that it saw the part move: its own copy is judged at the rest.
        if (!g_run.cable && ((host && DistanceSquared(at, g_run.heldAt) < kMovedCm * kMovedCm) ||
                            !P::Peek(Signal("moved").c_str(), mark))) break;
        // Let the held body's momentum settle before the drop so it stays reachable for the next player.
        ue_wrap::FVector linear{}, angular{};
        if (host && !E::GetActorRootPhysicsVelocity(part, linear, angular)) {
            Finish(Outcome::Invalid, "could not read the held part's velocity");
            break;
        }
        if (DistanceSquared(linear, {}) > 35.f * 35.f) break;
        if (g_run.cable) {
            CableMeasure cable;
            if (!MeasurePull(cable)) {
                Finish(Outcome::Invalid, "could not sample the equipment at the end of the walk");
                break;
            }
            UE_LOGI("[PC-CABLE-DRILL] holder reached %.1f cm from mount, cable max %.1f cm, limit %.1f cm",
                    std::sqrt(DistanceSquared(E::GetCameraLocation(), cable.mount)), g_run.greatestCableCm, cable.limit);
        }
        g_run.walk.reset();
        const bool released = host ? D::CallOnPlayer(player, L"dropGrabObject") :
            D::CallOnPlayer(player, L"InpActEvt_use_K2Node_InputActionEvent_41") &&
            D::CallOnPlayer(player, L"InpActEvt_use_K2Node_InputActionEvent_42");
        if (!released) {
            Finish(Outcome::Invalid, "could not release the local grab");
            break;
        }
        Step(Phase::WaitRelease);
        break;
    }
    case Phase::Throwing: {
        if (!P::Peek(Signal("held").c_str(), mark)) break;
        if (host) {
            ue_wrap::FVector linear{}, angular{};
            if (!E::GetActorRootPhysicsVelocity(part, linear, angular)) {
                Finish(Outcome::Invalid, "could not read the mouse velocity before firing");
                break;
            }
            if (DistanceSquared(linear, {}) > 35.f * 35.f) break;
        }
        if (!D::PressInputEvent(player, g_firePress)) {
            Finish(Outcome::Invalid, "could not press the native fire input");
            break;
        }
        Step(Phase::WaitRelease);
        break;
    }
    case Phase::WaitRelease:
        if (host ? D::Grabbing(player) == part : laptop_parts::ClientHeldPart() == static_cast<int>(PartIndex())) break;
        if (host && g_run.throwHeld && !SawThrow(part)) {
            Finish(Outcome::Fail, "the host's fire input released the mouse without launching it");
            break;
        }
        P::Mark(Signal("released").c_str());
        Step(Phase::WaitResult);
        break;
    case Phase::WaitResult:
        if (!P::Peek(Signal("seen").c_str(), mark)) break;
        Step(Phase::Rest);
        break;
    case Phase::Observe: {
        ue_wrap::FVector at{};
        if (!host && !g_run.heldChecked && M::Last(M::Tag::kLaptopParts) == kHeldToken + static_cast<uint32_t>(g_run.leg) &&
            !laptop_parts::ClientLayoutPending()) {
            g_run.heldChecked = true;
            if (laptop_parts::ClientHeldLayouts(static_cast<uint8_t>(PartIndex())) == g_run.heldLayouts) {
                Finish(Outcome::Fail, "the host's hold never streamed here");
                break;
            }
        }
        // The pose and use input travel on separate streams. Hold the bot's aim until the
        // host has a trace to the same part, then let the client press its normal use key.
        if (host && !g_run.aimAcknowledged && P::Peek(Signal("aimed").c_str(), mark) &&
            laptop_parts::ClientUseTraceHitsPart(1, static_cast<uint8_t>(PartIndex()))) {
            P::Mark(Signal("aim-ready").c_str());
            g_run.aimAcknowledged = true;
        }
        const bool held = laptop_parts::HolderOf(part) == g_run.observerSender;
        if (held && !g_run.sawDrive) {
            UE_LOGI("laptop_part_drill: leg %d saw the part held by slot %d", g_run.leg, g_run.observerSender);
            if (!g_run.cable) {
                if (!E::TryGetActorLocation(part, g_run.observedAt)) {
                    Finish(Outcome::Invalid, "the observer could not sample the held part");
                    break;
                }
                P::Mark(Signal("held").c_str());
            }
        }
        g_run.sawDrive |= held;
        if (g_run.cable && held) {
            CableMeasure cable;
            if (!MeasurePull(cable)) {
                Finish(Outcome::Invalid, "could not read the observed part's two cable endpoints");
                break;
            }
            g_run.greatestCableCm = (std::max)(g_run.greatestCableCm, cable.length);
            if (cable.length > cable.limit + kCableToleranceCm) {
                UE_LOGI("[PC-CABLE-DRILL] observer measured %.1f cm for a %.1f cm joint", cable.length, cable.limit);
                Finish(Outcome::Fail, "the observed part exceeded its cable limit");
                break;
            }
        }
        if (!g_run.cable && !g_run.throwHeld && !g_run.sawMovement && held && E::TryGetActorLocation(part, at)) {
            g_run.sawMovement = DistanceSquared(at, g_run.observedAt) >= kMovedCm * kMovedCm;
            if (g_run.sawMovement) P::Mark(Signal("moved").c_str());
        }
        if (host && g_run.throwHeld && g_run.sawDrive && !held && !g_run.sawMovement) {
            g_run.sawMovement = SawThrow(part);
            if (!g_run.sawMovement) {
                Finish(Outcome::Fail, "the client's fire input released the mouse without launching it");
                break;
            }
        }
        if (!P::Peek(Signal("released").c_str(), mark) || held) break;
        if (!g_run.sawDrive || (!g_run.cable && !g_run.throwHeld && !g_run.sawMovement)) {
            Finish(Outcome::Fail, "the observer did not see the part held and moved");
            break;
        }
        P::Mark(Signal("seen").c_str());
        UE_LOGI("laptop_part_drill: leg %d saw the part held and released by slot %d",
                g_run.leg, g_run.observerSender);
        Step(Phase::Rest);
        break;
    }
    case Phase::Rest: {
        // The host sends its resting layout behind the lane's last layout once the stream has ended and every part rests;
        // the client judges its copies at that marker, and a client holder also that its hold reached its copy.
        if (host) {
            if (!g_run.restSent && detail::HostRestReady()) {
                detail::SendRest(session, g_run.leg, static_cast<uint32_t>(g_run.leg + 1));
                g_run.restSent = true;
            }
            if (!g_run.restSent || !P::Peek(Signal("rest-ok").c_str(), mark)) break;
        } else {
            const char* why = nullptr;
            const auto outcome = detail::ClientRestCheck(g_run.leg, static_cast<uint32_t>(g_run.leg + 1), why);
            if (!outcome) break;
            if (*outcome != Outcome::Pass) {
                Finish(*outcome, why);
                break;
            }
            if (!g_run.hostHolds &&
                laptop_parts::ClientHeldLayouts(static_cast<uint8_t>(PartIndex())) == g_run.heldLayouts) {
                Finish(Outcome::Fail, "the host's hold of the client's part never streamed here");
                break;
            }
            P::Mark(Signal("rest-ok").c_str());
        }
        ++g_run.leg;
        BeginLeg(host);
        break;
    }
    default:
        break;
    }
}

void OnDisconnect() {
    if (g_run.walk) D::CancelBackgroundWalk(*g_run.walk);
    g_run = {};
    detail::ArmsReset();
}

}  // namespace coop::dev::laptop_part_drill
