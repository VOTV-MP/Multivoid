// coop/dev/laptop_part_drill_arms.cpp -- [dev] the laptop part drill's shared measures, its resting-layout check, and its
// join, park and far arms. See coop/dev/laptop_part_drill_detail.h.

#include "coop/dev/laptop_part_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/interactables/laptop_parts.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "harness/autotest/peer_signal.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_physics.h"
#include "ue_wrap/engine/engine_skel_physics.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

namespace coop::dev::laptop_part_drill::detail {
namespace {

namespace E = ue_wrap::engine;
namespace R = ue_wrap::reflection;
namespace P = harness::autotest::peer_signal;
namespace M = coop::dev::drill_marker;
using coop::rig_verdict::Outcome;
using ue_wrap::laptop::EquipmentPart;
constexpr int kParts = static_cast<int>(EquipmentPart::Count);
constexpr int kJoinLeg = 100;
constexpr uint32_t kJoinToken = 0x10000;
constexpr float kMovedCm = 15.f;
constexpr float kOutOfReachCm = 300.f;     // the lane's 200 cm arm and a metre more
constexpr uint16_t kForgedRequest = 0xF000;
constexpr float kStillCm = 2.f;
constexpr int kStillMs = 1000;
constexpr int kEndedMs = 5000;

void* PartActor(int i) { return ue_wrap::laptop::EquipmentActor(static_cast<EquipmentPart>(i)); }

float Distance(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    const float x = a.X - b.X, y = a.Y - b.Y, z = a.Z - b.Z;
    return std::sqrt(x * x + y * y + z * z);
}

ue_wrap::FVector WorldPoint(const ue_wrap::FTransform& t, const ue_wrap::FVector& point) {
    const ue_wrap::FVector p{point.X * t.SX, point.Y * t.SY, point.Z * t.SZ};
    const float x = t.RotX, y = t.RotY, z = t.RotZ, w = t.RotW;
    const ue_wrap::FVector q{2.f * (y * p.Z - z * p.Y), 2.f * (z * p.X - x * p.Z), 2.f * (x * p.Y - y * p.X)};
    return {t.TX + p.X + w * q.X + y * q.Z - z * q.Y, t.TY + p.Y + w * q.Y + z * q.X - x * q.Z,
            t.TZ + p.Z + w * q.Z + x * q.Y - y * q.X};
}

// The joint struct's offsets, read once: the constraint class is the engine's, the same in every world.
struct JointLayout {
    int32_t instance = -1, pos1 = -1, pos2 = -1, profile = -1, linear = -1, limit = -1;
    bool tried = false;
};
const JointLayout& LayoutOf(void* joint) {
    static JointLayout l;
    if (l.tried || !joint) return l;
    l.tried = true;
    void* const cls = R::ClassOf(joint);
    void* const inst = R::PropertyInnerStruct(cls, L"ConstraintInstance");
    void* const prof = inst ? R::PropertyInnerStruct(inst, L"ProfileInstance") : nullptr;
    void* const lin = prof ? R::PropertyInnerStruct(prof, L"LinearLimit") : nullptr;
    if (!lin) return l;
    l.instance = R::FindPropertyOffset(cls, L"ConstraintInstance");
    l.pos1 = R::FindPropertyOffset(inst, L"Pos1");
    l.pos2 = R::FindPropertyOffset(inst, L"Pos2");
    l.profile = R::FindPropertyOffset(inst, L"ProfileInstance");
    l.linear = R::FindPropertyOffset(prof, L"LinearLimit");
    l.limit = R::FindPropertyOffset(lin, L"Limit");
    return l;
}

std::string RestName(int leg) { return "laptop-parts-rest" + std::to_string(leg); }

enum class ArmPhase { Idle, Run, Finished };
struct Arms {
    ArmPhase phase = ArmPhase::Idle;
    int step = 0;
    int part = 0;
    ue_wrap::FVector before{};
    bool sawMove = false;
};
Arms g_arms;

void Finish(Outcome outcome, const char* why) {
    g_arms.phase = ArmPhase::Finished;
    rig_verdict::Say(kTag, outcome, "%s -- %s", Mode().c_str(), why);
}

// A client's verdict, for the host to say as its own (the rig waits on the host's line).
void ClientVerdict(Outcome outcome, const char* why) {
    P::Mark("laptop-parts-arm-verdict", std::string(outcome == Outcome::Pass ? "PASS " :
                                                    outcome == Outcome::Fail ? "FAIL " : "INVALID ") + why);
    Finish(outcome, why);
}

void HostEcho() {
    std::string text;
    if (!P::Peek("laptop-parts-arm-verdict", text)) return;
    const Outcome o = text.rfind("PASS", 0) == 0 ? Outcome::Pass : text.rfind("FAIL", 0) == 0 ? Outcome::Fail
                                                                                         : Outcome::Invalid;
    const size_t sp = text.find(' ');
    Finish(o, sp == std::string::npos ? text.c_str() : text.c_str() + sp + 1);
}

// join, on the host: once client 2 is connected and before its world is ready, the mouse is knocked aside (the stream
// does not run for a knock: nothing is held); at the joiner's world-ready its layout went out, and the resting layout
// follows it behind a marker.
void JoinHost(net::Session& s) {
    void* const mouse = PartActor(static_cast<int>(EquipmentPart::Mouse));
    ue_wrap::FVector at{};
    switch (g_arms.step) {
    case 0:
        if (!mouse || !s.IsSlotConnected(2) || s.IsSlotWorldReady(2) || !E::TryGetActorLocation(mouse, g_arms.before))
            return;
        if (!E::SetActorRootPhysicsVelocity(mouse, {150.f, 150.f, 250.f}, {0.f, 0.f, 0.f}))
            return Finish(Outcome::Invalid, "could not knock the mouse");
        UE_LOGI("laptop_part_drill: join knocked the mouse at (%.0f,%.0f,%.0f) while slot 2 loads", g_arms.before.X,
                g_arms.before.Y, g_arms.before.Z);
        g_arms.step = 1;
        return;
    case 1:
        if (!E::TryGetActorLocation(mouse, at)) return Finish(Outcome::Invalid, "lost the mouse");
        g_arms.sawMove |= Distance(at, g_arms.before) >= kMovedCm;
        if (!g_arms.sawMove || !HostRestReady()) {
            if (s.IsSlotWorldReady(2)) Finish(Outcome::Invalid, "the joiner's world was ready before the mouse rested");
            return;
        }
        g_arms.step = 2;
        return;
    case 2:
        if (!s.IsSlotWorldReady(2)) return;
        SendRest(s, kJoinLeg, kJoinToken, 2);
        g_arms.step = 3;
        return;
    default:
        HostEcho();
    }
}

void JoinClient() {
    if (M::Last(M::Tag::kLaptopParts) != kJoinToken) return;
    if (!laptop_parts::ClientHasLayout() && !laptop_parts::ClientLayoutPending())
        return ClientVerdict(Outcome::Fail, "no layout reached the joiner");
    const char* why = nullptr;
    const auto o = ClientRestCheck(kJoinLeg, kJoinToken, why);
    if (o) ClientVerdict(*o, why);
}

// park, on client 1: the game's SetSimulatePhysics(true) on the parked mouse, called as a Blueprint's would reach it.
void ParkClient() {
    if (!laptop_parts::ClientHasLayout()) return;
    static const bool red = config::ResolveFlag(config_registry::rows::laptop_parts_park_off);
    if (!red && !laptop_parts::ClientParkGuardArmed())
        return ClientVerdict(Outcome::Invalid, "the parked copies' guard is not armed");
    void* const body = E::RootComponentOf(PartActor(static_cast<int>(EquipmentPart::Mouse)));
    if (!body || E::IsComponentSimulatingPhysics(body))
        return ClientVerdict(Outcome::Invalid, "the mouse's copy is not parked");
    E::SetComponentSimulatePhysics(body, true);
    if (E::IsComponentSimulatingPhysics(body)) {
        E::SetComponentSimulatePhysics(body, false);
        return ClientVerdict(Outcome::Fail, "a parked copy was set simulating");
    }
    ClientVerdict(Outcome::Pass, "SetSimulatePhysics on the parked mouse was refused and it stayed parked");
}

// far, on client 1: a grab of every part sent from out of reach, one at a time; each answer must refuse.
void FarClient(net::Session& s) {
    if (!laptop_parts::ClientHasLayout()) return;
    void* const me = players::Registry::Get().Local();
    ue_wrap::FVector self{}, at{};
    if (g_arms.step == 0) {
        // The host's word that it has this client's puppet and pose, so a refusal is the reach's and not the puppet's.
        std::string ready;
        if (!me || !E::TryGetActorLocation(me, self) || !P::Peek("laptop-parts-far-ready", ready)) return;
        for (int i = 0; i < kParts; ++i)
            if (!E::TryGetActorLocation(PartActor(i), at) || Distance(self, at) < kOutOfReachCm)
                return ClientVerdict(Outcome::Invalid, "the client stands within reach of a part");
        g_arms.step = 1;
    }
    const uint16_t want = static_cast<uint16_t>(kForgedRequest + g_arms.part + 1);
    if (g_arms.step == 1) {
        const net::LaptopEquipmentIntentPayload p{want, static_cast<uint8_t>(g_arms.part), net::LaptopEquipmentAction::Grab};
        if (!s.SendReliable(net::ReliableKind::LaptopEquipmentIntent, &p, sizeof(p))) return;
        g_arms.step = 2;
        return;
    }
    uint16_t request = 0;
    bool held = false;
    if (!laptop_parts::ClientLastAnswer(request, held) || request != want) return;
    if (held) return ClientVerdict(Outcome::Fail, "the host granted a grab from out of reach");
    UE_LOGI("laptop_part_drill: far -- the host refused the grab of part %d", g_arms.part);
    if (++g_arms.part == kParts) return ClientVerdict(Outcome::Pass, "the host refused all five grabs from out of reach");
    g_arms.step = 1;
}

}  // namespace

const std::string& Mode() {
    static const auto mode = config::ResolveString(config_registry::rows::laptop_part_drill);
    return mode;
}

bool MeasureCable(EquipmentPart part, CableMeasure& out) {
    static ue_wrap::reflection::InstanceOffset gamingPc{L"gamingPc"};
    static ue_wrap::reflection::InstanceOffset joints[] = {
        ue_wrap::reflection::InstanceOffset{L"constr_block"}, ue_wrap::reflection::InstanceOffset{L"constr_keyboard"},
        ue_wrap::reflection::InstanceOffset{L"constr_mouse"}, ue_wrap::reflection::InstanceOffset{L"constr_zip"},
        ue_wrap::reflection::InstanceOffset{L"constr_speaker"}};
    static_assert(std::size(joints) == kParts);
    void* const laptop = ue_wrap::laptop::Instance();
    if (!laptop) return false;
    const auto* data = static_cast<const uint8_t*>(laptop);
    const auto member = [&](ue_wrap::reflection::InstanceOffset& o) -> void* {
        const int32_t off = o.Of(laptop);
        return off < 0 ? nullptr : *reinterpret_cast<void* const*>(data + off);
    };
    void* const anchor = part == EquipmentPart::Case ? member(gamingPc) : E::RootComponentOf(PartActor(0));
    void* const joint = member(joints[static_cast<int>(part)]);
    void* const body = E::RootComponentOf(PartActor(static_cast<int>(part)));
    const JointLayout& l = LayoutOf(joint);
    ue_wrap::FTransform first{}, second{};
    if (!joint || l.limit < 0 || !E::ReadComponentWorldTransform(anchor, first) ||
        !E::ReadComponentWorldTransform(body, second)) return false;
    const auto* inst = static_cast<const uint8_t*>(joint) + l.instance;
    ue_wrap::FVector pos1{}, pos2{};
    std::memcpy(&pos1, inst + l.pos1, sizeof(pos1));
    std::memcpy(&pos2, inst + l.pos2, sizeof(pos2));
    std::memcpy(&out.limit, inst + l.profile + l.linear + l.limit, sizeof(out.limit));
    if (!(out.limit > 0.f)) return false;
    out.mount = WorldPoint(first, pos1);
    out.length = Distance(out.mount, WorldPoint(second, pos2));
    return std::isfinite(out.length);
}

// Every part asleep, or none moved more than kStillCm from where it stood kStillMs ago, or kEndedMs since the stream
// ended: a cabled body can tremble on its joint for a long time without sleeping.
bool HostRestReady() {
    static std::chrono::steady_clock::time_point since{};
    static std::chrono::steady_clock::time_point ended{};
    static ue_wrap::FVector anchor[kParts]{};
    if (laptop_parts::HostStreaming()) {
        since = ended = {};
        return false;
    }
    if (ended == std::chrono::steady_clock::time_point{}) ended = std::chrono::steady_clock::now();
    if (std::chrono::steady_clock::now() - ended >= std::chrono::milliseconds(kEndedMs)) return true;
    ue_wrap::FVector at[kParts]{};
    bool asleep = true, still = since != std::chrono::steady_clock::time_point{};
    for (int i = 0; i < kParts; ++i) {
        E::TryGetActorLocation(PartActor(i), at[i]);
        asleep &= E::IsActorRootBodyAtRest(PartActor(i));
        still &= Distance(at[i], anchor[i]) <= kStillCm;
    }
    if (asleep) return true;
    const auto now = std::chrono::steady_clock::now();
    if (!still) {
        since = now;
        for (int i = 0; i < kParts; ++i) anchor[i] = at[i];
        return false;
    }
    return now - since >= std::chrono::milliseconds(kStillMs);
}

void SendRest(net::Session& session, int leg, uint32_t token, int slot) {
    std::string text;
    char buf[64];
    for (int i = 0; i < kParts; ++i) {
        ue_wrap::FVector at{};
        E::TryGetActorLocation(PartActor(i), at);
        std::snprintf(buf, sizeof(buf), "%s%.1f %.1f %.1f", i ? ";" : "", at.X, at.Y, at.Z);
        text += buf;
    }
    P::Mark(RestName(leg).c_str(), text);
    if (slot < 0) M::Send(session, M::Tag::kLaptopParts, token);
    else M::SendToSlot(session, slot, M::Tag::kLaptopParts, token);
    UE_LOGI("[PC-PARTS-DRILL] leg %d resting layout sent behind marker %u: %s", leg, token, text.c_str());
}

std::optional<Outcome> ClientRestCheck(int leg, uint32_t token, const char*& why) {
    std::string text;
    if (M::Last(M::Tag::kLaptopParts) != token || laptop_parts::ClientLayoutPending() ||
        !P::Peek(RestName(leg).c_str(), text)) return std::nullopt;
    const char* cursor = text.c_str();
    for (int i = 0; i < kParts; ++i) {
        ue_wrap::FVector host{}, mine{};
        int used = 0;
        if (std::sscanf(cursor, "%f %f %f%n", &host.X, &host.Y, &host.Z, &used) != 3) {
            why = "the host's resting layout did not parse";
            return Outcome::Invalid;
        }
        cursor += used + (cursor[used] == ';' ? 1 : 0);
        CableMeasure cable;
        if (!E::TryGetActorLocation(PartActor(i), mine) || !MeasureCable(static_cast<EquipmentPart>(i), cable)) {
            why = "could not read this peer's copies";
            return Outcome::Invalid;
        }
        const float error = Distance(host, mine);
        UE_LOGI("[PC-PARTS-DRILL] leg %d part %d rests %.1f cm from the host's, cable %.1f of %.1f cm", leg, i, error,
                cable.length, cable.limit);
        if (error > kLayoutToleranceCm) {
            why = "the client's copy is not the host's resting layout";
            return Outcome::Fail;
        }
        if (cable.length > cable.limit + kCableToleranceCm) {
            why = "a copy rests beyond its cable limit";
            return Outcome::Fail;
        }
    }
    why = "the client's copies match the host's resting layout";
    return Outcome::Pass;
}

bool ArmsTick(net::Session& session) {
    const std::string& mode = Mode();
    if (mode != "join" && mode != "park" && mode != "far") return false;
    if (g_arms.phase == ArmPhase::Finished) return true;
    const bool host = session.role() == net::Role::Host;
    const uint8_t self = players::Registry::Get().LocalPeerId();
    if (g_arms.phase == ArmPhase::Idle) {
        if (!session.connected() || !players::Registry::Get().Local()) return true;
        // Client 1 has no part in the join arm; client 2 none in park and far.
        if (!host && (mode == "join") != (self == 2)) {
            g_arms.phase = ArmPhase::Finished;
            return true;
        }
        if (!P::Begin(kTag)) {
            g_arms.phase = ArmPhase::Finished;
            return true;
        }
        M::Enable();
        g_arms.phase = ArmPhase::Run;
    }
    if (mode == "join") host ? JoinHost(session) : JoinClient();
    else if (host) {
        const auto* puppet = players::Registry::Get().Puppet(1);
        if (mode == "far" && g_arms.step == 0 && session.IsSlotWorldReady(1) && puppet && puppet->valid() &&
            puppet->HasPose()) {
            P::Mark("laptop-parts-far-ready");
            g_arms.step = 1;
        }
        HostEcho();
    }
    else if (mode == "park") ParkClient();
    else FarClient(session);
    return true;
}

void ArmsReset() { g_arms = {}; }

}  // namespace coop::dev::laptop_part_drill::detail
