#include "coop/dev/laptop_part_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/aimed_grab.h"
#include "coop/dev/director/director.h"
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
#include <sstream>

namespace coop::dev::laptop_part_drill {
namespace {

namespace E = ue_wrap::engine;
namespace D = coop::director;
namespace P = harness::autotest::peer_signal;
using coop::rig_verdict::Outcome;
using ue_wrap::laptop::EquipmentPart;
using Clock = std::chrono::steady_clock;
constexpr char kTag[] = "laptop_part_drill";
constexpr int kParts = static_cast<int>(EquipmentPart::Count);
constexpr float kMovedCm = 15.f;
constexpr float kCableToleranceCm = 25.f;
constexpr float kLayoutToleranceCm = 25.f;

enum class Phase { Idle, WaitWorld, WaitObserver, Walking, Aiming, WaitGrab, Moving, WaitRelease, WaitResult, Observe, Finished };
struct Run {
    Phase phase = Phase::Idle;
    int leg = 0;
    bool hostHolds = false;
    std::optional<EquipmentPart> cable;
    int observerSender = -1;
    Clock::time_point deadline{};
    Clock::time_point pullDeadline{};
    std::shared_ptr<D::BackgroundWalk> walk;
    std::optional<D::AimedGrab> grab;
    ue_wrap::FVector heldAt{};
    ue_wrap::FVector observedAt{};
    bool sawMovement = false;
    bool sawDrive = false;
    float greatestCableCm = 0.f;
};
Run g_run;

namespace R = ue_wrap::reflection;

template<class T>
T ProbeRead(void* cls, const uint8_t* data, const wchar_t* name, T missing = {}) {
    const int32_t offset = cls && data ? R::FindPropertyOffset(cls, name) : -1;
    return offset < 0 ? missing : *reinterpret_cast<const T*>(data + offset);
}

const uint8_t* ProbeStruct(void* cls, const uint8_t* data, const wchar_t* name, void*& type) {
    const int32_t offset = cls && data ? R::FindPropertyOffset(cls, name) : -1;
    type = offset < 0 ? nullptr : R::PropertyInnerStruct(cls, name);
    return type ? data + offset : nullptr;
}

int LegCount() { return g_run.cable ? 1 : kParts; }

ue_wrap::FVector WorldPoint(const ue_wrap::FTransform& transform, const ue_wrap::FVector& point) {
    const ue_wrap::FVector p{point.X * transform.SX, point.Y * transform.SY, point.Z * transform.SZ};
    const float x = transform.RotX, y = transform.RotY, z = transform.RotZ, w = transform.RotW;
    const ue_wrap::FVector t{2.f * (y * p.Z - z * p.Y), 2.f * (z * p.X - x * p.Z), 2.f * (x * p.Y - y * p.X)};
    return {transform.TX + p.X + w * t.X + y * t.Z - z * t.Y,
            transform.TY + p.Y + w * t.Y + z * t.X - x * t.Z,
            transform.TZ + p.Z + w * t.Z + x * t.Y - y * t.X};
}

struct CableMeasure {
    ue_wrap::FVector mount{};
    float limit = 0.f;
    float length = 0.f;
};

bool MeasureCable(EquipmentPart part, CableMeasure& out) {
    constexpr const wchar_t* kJoints[] = {L"constr_block", L"constr_keyboard",
                                         L"constr_mouse", L"constr_zip", L"constr_speaker"};
    static_assert(std::size(kJoints) == kParts);
    void* laptop = ue_wrap::laptop::Instance();
    void* cls = laptop ? R::ClassOf(laptop) : nullptr;
    const auto* data = static_cast<const uint8_t*>(laptop);
    void* anchor = part == EquipmentPart::Case ? ProbeRead<void*>(cls, data, L"gamingPc")
        : E::RootComponentOf(ue_wrap::laptop::EquipmentActor(EquipmentPart::Case));
    void* joint = ProbeRead<void*>(cls, data, kJoints[static_cast<int>(part)]);
    void* body = E::RootComponentOf(ue_wrap::laptop::EquipmentActor(part));
    ue_wrap::FTransform first{}, second{};
    if (!joint || !E::ReadComponentWorldTransform(anchor, first) || !E::ReadComponentWorldTransform(body, second))
        return false;
    void *instanceType{}, *profileType{}, *linearType{};
    const auto* instance = ProbeStruct(R::ClassOf(joint), static_cast<const uint8_t*>(joint), L"ConstraintInstance", instanceType);
    const auto* profile = ProbeStruct(instanceType, instance, L"ProfileInstance", profileType);
    const auto* linear = ProbeStruct(profileType, profile, L"LinearLimit", linearType);
    out.limit = ProbeRead<float>(linearType, linear, L"Limit", -1.f);
    if (out.limit <= 0.f || R::FindPropertyOffset(instanceType, L"Pos1") < 0 ||
        R::FindPropertyOffset(instanceType, L"Pos2") < 0) return false;
    out.mount = WorldPoint(first, ProbeRead<ue_wrap::FVector>(instanceType, instance, L"Pos1"));
    const auto end = WorldPoint(second, ProbeRead<ue_wrap::FVector>(instanceType, instance, L"Pos2"));
    const float x = out.mount.X - end.X, y = out.mount.Y - end.Y, z = out.mount.Z - end.Z;
    out.length = std::sqrt(x * x + y * y + z * z);
    return std::isfinite(out.length);
}

bool MeasurePull(CableMeasure& out) { return MeasureCable(*g_run.cable, out); }

const std::string& Mode() {
    static const auto mode = config::ResolveString(config_registry::rows::laptop_part_drill);
    return mode;
}

std::string Signal(const char* kind) { return std::string("laptop-parts-") + kind + std::to_string(g_run.leg); }

void Step(Phase phase) {
    g_run.phase = phase;
    g_run.deadline = Clock::now() + std::chrono::seconds(120);
}

void Finish(Outcome outcome, const char* reason) {
    if (g_run.walk) D::CancelBackgroundWalk(*g_run.walk);
    g_run.phase = Phase::Finished;
    if (outcome != Outcome::Pass) P::Mark("laptop-parts-ended", reason);
    rig_verdict::Say(kTag, outcome, "leg %d -- %s", g_run.leg, reason);
}

void* Part() {
    return ue_wrap::laptop::EquipmentActor(g_run.cable.value_or(static_cast<EquipmentPart>(g_run.leg)));
}

float DistanceSquared(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    const float dx = a.X - b.X;
    const float dy = a.Y - b.Y;
    const float dz = a.Z - b.Z;
    return dx * dx + dy * dy + dz * dz;
}

bool MarkHolderEquipment() {
    std::ostringstream sample;
    for (int i = 0; i < kParts; ++i) {
        const auto part = static_cast<EquipmentPart>(i);
        ue_wrap::FVector at{};
        CableMeasure cable;
        if (!E::TryGetActorLocation(ue_wrap::laptop::EquipmentActor(part), at) || !MeasureCable(part, cable))
            return false;
        sample << at.X << ' ' << at.Y << ' ' << at.Z << ' ' << cable.length << ' ';
    }
    P::Mark(Signal("equipment").c_str(), sample.str());
    return true;
}

Outcome CheckEquipmentParity() {
    std::string sample;
    if (!P::Peek(Signal("equipment").c_str(), sample)) return Outcome::Invalid;
    std::istringstream values(sample);
    for (int i = 0; i < kParts; ++i) {
        const auto part = static_cast<EquipmentPart>(i);
        ue_wrap::FVector holder{}, observer{};
        float holderCable{};
        CableMeasure cable;
        if (!(values >> holder.X >> holder.Y >> holder.Z >> holderCable) ||
            !E::TryGetActorLocation(ue_wrap::laptop::EquipmentActor(part), observer) || !MeasureCable(part, cable))
            return Outcome::Invalid;
        const float error = std::sqrt(DistanceSquared(holder, observer));
        UE_LOGI("[PC-CABLE-DRILL] leg %d part %d position error %.1f cm, cable length held %.1f observed %.1f limit %.1f cm",
                g_run.leg, i, error, holderCable, cable.length, cable.limit);
        if (error > kLayoutToleranceCm || cable.length > cable.limit + kCableToleranceCm)
            return Outcome::Fail;
    }
    return Outcome::Pass;
}

void BeginLeg(bool host) {
    if (g_run.leg == LegCount()) return;
    g_run.sawDrive = false;
    g_run.greatestCableCm = 0.f;
    g_run.pullDeadline = {};
    const bool holder = host == g_run.hostHolds;
    if (holder) {
        Step(Phase::WaitObserver);
    } else {
        if (!E::TryGetActorLocation(Part(), g_run.observedAt)) {
            Finish(Outcome::Invalid, "the observer could not read the part before the grab");
            return;
        }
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
    const auto stands = g_run.cable
        ? D::ReachableStandpoints(player, cable.mount, cable.limit + 240.f, 12, 35.f)
        : D::ReachableStandpoints(player, playerAt, 160.f, 8, 35.f);
    const auto goal = std::find_if(stands.begin(), stands.end(), [&](const auto& at) {
        return g_run.cable || ue_wrap::trace::LineBlockedStatDyn(player, playerAt, at) == 0;
    });
    if (goal == stands.end()) return false;
    g_run.walk = D::StartBackgroundWalk(*goal, 35.f, 30, true, part);
    return true;
}

bool WalkToPart(void* player, void* part) {
    ue_wrap::FVector centre{}, extent{}, playerAt{};
    if (!E::GetActorBounds(part, true, centre, extent) || !E::TryGetActorLocation(player, playerAt)) return false;
    const float eye = E::GetCameraLocation().Z - playerAt.Z;
    for (const float ring : {95.f, 65.f, 125.f}) {
        const auto stands = D::ReachableStandpoints(player, centre, ring, 12, 28.f);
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
    if (Mode().empty() || g_run.phase == Phase::Finished) return;
    const bool host = session.role() == net::Role::Host;
    void* const player = players::Registry::Get().Local();
    if (g_run.phase == Phase::Idle) {
        if (!P::Begin(kTag)) {
            g_run.phase = Phase::Finished;
            return;
        }
        g_run.hostHolds = Mode().starts_with("host");
        if (Mode().ends_with("-case")) g_run.cable = EquipmentPart::Case;
        if (Mode().ends_with("-zip")) g_run.cable = EquipmentPart::ZipSlot;
        if (Mode() != "host" && Mode() != "client" &&
            Mode() != "host-case" && Mode() != "client-case" && Mode() != "host-zip" && Mode() != "client-zip") {
            Finish(Outcome::Invalid, "unknown equipment drill mode");
            return;
        }
        Step(Phase::WaitWorld);
    }
    if (g_run.phase == Phase::WaitWorld && player && session.connected() && Ready(session, host) && Part()) {
        BeginLeg(host);
    }

    std::string mark;
    if (P::Peek("laptop-parts-ended", mark)) {
        if (g_run.walk) D::CancelBackgroundWalk(*g_run.walk);
        g_run.phase = Phase::Finished;
        return;
    }
    if (g_run.leg == LegCount()) {
        if (host) Finish(Outcome::Pass, g_run.cable ? "both peers saw the cable hold and the part release"
                                                    : "both peers saw every part move and release");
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
        g_run.grab.emplace(player, part);
        if (!host) g_run.grab->HoldAtAim();
        Step(Phase::Aiming);
        break;
    case Phase::Aiming: {
        const D::GrabState state = g_run.grab->Tick();
        if (!host && g_run.grab->Aimed()) {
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
        if (!host && laptop_parts::HolderOf(part) != 1) {
            if (!laptop_parts::ClientHasRequestedHold())
                Finish(Outcome::Fail, "the host did not accept the client's native grab input");
            break;
        }
        if (!WalkWithPart(player, part)) {
            Finish(Outcome::Invalid, "could not find a route away from the desk while holding the part");
            break;
        }
        Step(Phase::Moving);
        break;
    case Phase::Moving: {
        ue_wrap::FVector at{};
        if ((host ? D::Grabbing(player) != part : laptop_parts::HolderOf(part) != 1) ||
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
                // Walking can finish while the grab still points back at the desk. Pull away
                // from the mount at the destination before checking the physical limit.
                const auto eye = E::GetCameraLocation();
                const float eyeDistance = std::sqrt(DistanceSquared(eye, cable.mount));
                if (g_run.pullDeadline == Clock::time_point{}) {
                    E::SetControlRotation(E::GetController(player), D::LookAt(cable.mount, eye));
                    g_run.pullDeadline = Clock::now() + std::chrono::seconds(3);
                    break;
                }
                E::MainPlayerGrabState grab{};
                const bool gotReach = !host || E::ReadMainPlayerGrabState(player, grab);
                const float reach = host ? grab.grabLen : 150.f;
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
        if (walkState != 1 || (!g_run.cable && DistanceSquared(at, g_run.heldAt) < kMovedCm * kMovedCm)) {
            Finish(Outcome::Invalid, "the carry walk did not move the held part to its destination");
            break;
        }
        // Let the held body's momentum settle before the drop so it stays reachable for the next player.
        ue_wrap::FVector linear{}, angular{};
        if (host && !E::GetActorRootPhysicsVelocity(part, linear, angular)) {
            Finish(Outcome::Invalid, "could not read the held part's velocity");
            break;
        }
        if (DistanceSquared(linear, {}) > 35.f * 35.f) break;
        if (g_run.cable) {
            CableMeasure cable;
            if (!MeasurePull(cable) || !MarkHolderEquipment()) {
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
    case Phase::WaitRelease:
        if (host ? D::Grabbing(player) == part : laptop_parts::HolderOf(part) == 1) break;
        P::Mark(Signal("released").c_str());
        Step(Phase::WaitResult);
        break;
    case Phase::WaitResult:
        if (!P::Peek(Signal("seen").c_str(), mark)) break;
        ++g_run.leg;
        BeginLeg(host);
        break;
    case Phase::Observe: {
        ue_wrap::FVector at{};
        const bool held = laptop_parts::HolderOf(part) == g_run.observerSender;
        if (held && !g_run.sawDrive)
            UE_LOGI("laptop_part_drill: leg %d saw the part held by slot %d", g_run.leg, g_run.observerSender);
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
        if (!g_run.sawMovement && held && E::TryGetActorLocation(part, at))
            g_run.sawMovement = DistanceSquared(at, g_run.observedAt) >= kMovedCm * kMovedCm;
        if (!P::Peek(Signal("released").c_str(), mark) || held) break;
        if (!g_run.sawDrive || (!g_run.cable && !g_run.sawMovement)) {
            Finish(Outcome::Fail, "the observer did not see the part held and moved");
            break;
        }
        if (g_run.cable) {
            const Outcome parity = CheckEquipmentParity();
            if (parity != Outcome::Pass) {
                Finish(parity, parity == Outcome::Fail ? "the equipment layouts disagreed after the pull"
                                                      : "could not compare the equipment layouts");
                break;
            }
        }
        P::Mark(Signal("seen").c_str());
        UE_LOGI("laptop_part_drill: leg %d saw the part held and released by slot %d",
                g_run.leg, g_run.observerSender);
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
}

}  // namespace coop::dev::laptop_part_drill
