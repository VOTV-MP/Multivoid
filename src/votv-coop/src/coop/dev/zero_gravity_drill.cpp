// coop/dev/zero_gravity_drill.cpp -- the zero gravity drill's frame: each peer's stand, the noted places and the
// [AGRAV] lines, and the `look` arm. The arms with a verdict are in zero_gravity_drill_arms.cpp and
// zero_gravity_drill_join.cpp. See coop/dev/zero_gravity_drill.h.

#include "coop/dev/zero_gravity_drill.h"

#include "zero_gravity_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/shelter_spot.h"
#include "coop/dev/director/director.h"
#include "coop/dev/director/stand_check.h"
#include "coop/props/join_membership_sweep.h"
#include "coop/props/prop_drive_host.h"
#include "coop/props/prop_snapshot.h"
#include "coop/session/teleport_client.h"
#include "coop/world/event_fire_sync.h"

#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/world/world_instances.h"

#include "harness/screenshot.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace coop::dev::zero_gravity_drill {
namespace {

using detail::Arm;
using detail::Dist;
using detail::EachProp;
using detail::Event;
using detail::ReadEvent;

namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;

constexpr float    kRoundCm    = 10000.f;  // the event's own circle
constexpr float    kArrivedCm  = 300.f;
constexpr float    kNearBedCm  = 5000.f;   // a client this near the bed is at its stand
constexpr float    kLeftCm     = 10.f;     // farther from where it lay: it left its place
constexpr float    kFloatCm    = 30.f;     // this far above it: it floats
constexpr float    kStillCm    = 2.f;      // the most a prop at rest moves between two looks
constexpr uint64_t kLookMs     = 1000;
constexpr uint64_t kSayMs      = 5000;
constexpr uint64_t kOverMs     = 25000;    // from the event's end to DONE: the last falls end, both peers say it again
constexpr uint64_t kSettleMs   = 5000;     // from the arrival to the note of the places
constexpr uint64_t kWindowMs   = 240000;   // from the fire
constexpr size_t   kPerLine    = 10;
constexpr int      kShots      = 40;
constexpr float    kFarCm      = 20000.f;  // the circle arm's host: at least this far from the bed

enum class Step : uint8_t { Go, Arrive, Note, Wait, Look, Arms, Over };
Step g_step = Step::Go;
std::atomic<coop::net::Session*> g_session{nullptr};
coop::shelter_spot::Target g_spot;   // the bed, the middle of what is watched
ue_wrap::FVector g_stand{}, g_look{};    // where this player stands, and (look, with pictures) what it faces
uint64_t g_arrivedMs = 0;                // when it stood there

struct Place { ue_wrap::FVector lay{}, last{}; };
std::map<uint32_t, Place> g_places;
uint64_t g_since = 0, g_lookedAt = 0, g_saidAt = 0;
bool g_floated = false;
int g_still = 0;
int g_shots = 0;
uint64_t g_overAt = 0;

Arm ArmNow() {
    static const Arm s = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::zero_gravity_drill);
        return v == "look" ? Arm::Look : v == "join" ? Arm::Join : v == "circle" ? Arm::Circle
               : v == "alone" ? Arm::Alone : Arm::Off;
    }();
    return s;
}

bool Shots() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::zero_gravity_shots);
    return s;
}

// How the copies move, read from memory on every tick for the first kSampled props that leave their place: a stand is no
// move for kStandMs to kRestedMs between two runs that each cover kRunCm. The first kSettleInMs of a prop's motion is
// left out: a stream's rate is not known before its second pose.
constexpr size_t   kSampled    = 60;
constexpr float    kRunCm      = 2.f;
constexpr uint64_t kStandMs    = 100;
constexpr uint64_t kRestedMs   = 1000;
constexpr uint64_t kSettleInMs = 2000;
struct Sample {
    void* actor = nullptr;
    R::SlotId idx{};
    ue_wrap::FVector at{}, runFrom{};
    uint64_t movedAt = 0, movingSince = 0, standMs = 0;
};
std::vector<Sample> g_samples;
int g_stands = 0;
uint64_t g_longestStand = 0, g_motionMs = 0;

void AddSample(void* actor, const ue_wrap::FVector& at, uint64_t ms) {
    if (g_samples.size() >= kSampled) return;
    for (const Sample& s : g_samples)
        if (s.actor == actor) return;
    g_samples.push_back(Sample{actor, R::SlotOf(actor), at, at, ms, ms, 0});
}

void WatchSamples(uint64_t ms) {
    for (Sample& s : g_samples) {
        ue_wrap::FVector at{};
        ue_wrap::FRotator turn{};
        if (!s.actor) continue;
        if (!R::IsLiveAt(s.actor, s.idx) || !E::TryGetRootPoseRaw(s.actor, at, turn)) {
            s.actor = nullptr;
            continue;
        }
        if (Dist(at, s.at) < 0.02f) continue;
        const uint64_t gap = ms - s.movedAt;
        if (gap >= kStandMs) {
            const bool ran = Dist(s.at, s.runFrom) >= kRunCm;
            s.standMs = ran && gap < kRestedMs ? gap : 0;   // counted once the next run is as long
            s.runFrom = s.at;
            if (gap >= kRestedMs) s.movingSince = ms;
        } else {
            g_motionMs += gap;
        }
        s.at = at;
        s.movedAt = ms;
        if (s.standMs && Dist(at, s.runFrom) >= kRunCm) {
            if (ms - s.movingSince >= kSettleInMs) {
                ++g_stands;
                if (s.standMs > g_longestStand) g_longestStand = s.standMs;
            }
            s.standMs = 0;
        }
    }
}

void Invalid(const char* who, const char* why) {
    g_step = Step::Over;
    UE_LOGW("[AGRAV] INVALID (%s) -- %s", who, why);
    auto* const s = g_session.load(std::memory_order_acquire);
    if (s && ArmNow() != Arm::Look) detail::FrameInvalid(*s, ArmNow(), s->role() == coop::net::Role::Host, why);
}

void NotePlaces(const char* who) {
    const ue_wrap::FVector here{g_spot.x, g_spot.y, g_spot.z};
    g_places.clear();
    EachProp([&](uint32_t id, void*, const ue_wrap::FVector& at) {
        if (Dist(at, here) <= kRoundCm) g_places[id] = Place{at, at};
    });
    UE_LOGI("[AGRAV] %s: ms=%llu noted %zu shared props within 100 m of the bed", who,
            static_cast<unsigned long long>(::GetTickCount64()), g_places.size());
}

// One look at every noted prop; every kSayMs the ones that left their place are said by id.
void Look(const char* who, uint64_t ms) {
    if (ms - g_lookedAt < kLookMs) return;
    g_lookedAt = ms;
    const bool say = ms - g_saidAt >= kSayMs;
    if (say) g_saidAt = ms;
    size_t left = 0, floating = 0, moving = 0, inLine = 0;
    std::string line;
    EachProp([&](uint32_t id, void* actor, const ue_wrap::FVector& at) {
        const auto it = g_places.find(id);
        if (it == g_places.end()) return;
        Place& p = it->second;
        if (Dist(at, p.last) > kStillCm) ++moving;
        p.last = at;
        if (at.Z - p.lay.Z > kFloatCm) ++floating;
        if (Dist(at, p.lay) <= kLeftCm) return;
        ++left;
        AddSample(actor, at, ms);
        if (!say) return;
        char one[96];
        std::snprintf(one, sizeof(one), " %u:%.0f,%.0f,%.0f,%.0f", id, at.X, at.Y, at.Z, at.Z - p.lay.Z);
        line += one;
        if (++inLine < kPerLine) return;
        UE_LOGI("[AGRAV] %s: ms=%llu at%s", who, static_cast<unsigned long long>(ms), line.c_str());
        line.clear();
        inLine = 0;
    });
    if (floating) g_floated = true;
    // Pictures of the float, a second apart; writing one takes longer than a frame, so never in a run that times frames.
    if (Shots() && floating >= 10 && g_shots < kShots) {
        wchar_t file[64];
        std::swprintf(file, 64, L"agrav-%hs-%02d.png", who, ++g_shots);
        if (!harness::screenshot::CaptureNamed(file)) UE_LOGW("[AGRAV] %s: picture %d was not written", who, g_shots);
    }
    g_still = moving ? 0 : g_still + 1;
    if (!say) return;
    if (inLine) UE_LOGI("[AGRAV] %s: ms=%llu at%s", who, static_cast<unsigned long long>(ms), line.c_str());
    const Event ev = ReadEvent();
    size_t held = 0, falling = 0;
    coop::prop_drive_host::RowsOfCause(coop::prop_drive_host::CoastCause::Event, held, falling);
    UE_LOGI("[AGRAV] %s: ms=%llu ship %.2f shown (read=%d), light visible=%d, hum active=%d, %d props gathered; "
            "%zu left their place, %zu float, %zu move; event rows: %zu held, %zu falling; %zu sampled: %d stands of "
            "100 ms or more in %.0f s of motion, longest %llu ms",
            who, static_cast<unsigned long long>(ms), ev.shown, ev.read ? 1 : 0, ev.light ? 1 : 0, ev.hum ? 1 : 0,
            ev.props, left, floating, moving, held, falling, g_samples.size(), g_stands,
            static_cast<double>(g_motionMs) / 1000.0, static_cast<unsigned long long>(g_longestStand));
}

// For the pictures: a checked stand 3 m from where the most props lie on the bed's floor, facing them; the client a
// quarter turn from the host. The bed's own room shows a wall.
bool StandAtTheThickest(void* me, bool host) {
    constexpr float kCellCm = 400.f, kLevelCm = 150.f;
    const float floorZ = g_spot.z - 85.f;   // the spot is the capsule's centre
    std::map<std::pair<int, int>, std::vector<ue_wrap::FVector>> cells;
    EachProp([&](uint32_t, void*, const ue_wrap::FVector& at) {
        if (std::fabs(at.Z - floorZ) > kLevelCm || Dist(at, ue_wrap::FVector{g_spot.x, g_spot.y, g_spot.z}) > 4000.f) return;
        cells[{static_cast<int>(std::floor(at.X / kCellCm)), static_cast<int>(std::floor(at.Y / kCellCm))}].push_back(at);
    });
    std::vector<const std::vector<ue_wrap::FVector>*> order;
    for (const auto& c : cells) order.push_back(&c.second);
    std::sort(order.begin(), order.end(), [](const auto* a, const auto* b) { return a->size() > b->size(); });
    const char* why = "no prop lies on the bed's floor";
    for (size_t i = 0; i < order.size() && i < 12; ++i) {
        ue_wrap::FVector mid{};
        for (const auto& p : *order[i]) { mid.X += p.X; mid.Y += p.Y; }
        mid.X /= static_cast<float>(order[i]->size());
        mid.Y /= static_cast<float>(order[i]->size());
        mid.Z = floorZ;
        if (!coop::director::RingStand(me, mid, 300.f, host ? 1.f : 0.f, host ? 0.f : 1.f, floorZ, nullptr, &g_stand, &why))
            continue;
        g_look = ue_wrap::FVector{mid.X, mid.Y, floorZ + 120.f};
        UE_LOGI("[AGRAV] stand (%.0f,%.0f,%.0f) facing %zu props at (%.0f,%.0f)", g_stand.X, g_stand.Y, g_stand.Z,
                order[i]->size(), mid.X, mid.Y);
        return true;
    }
    UE_LOGW("[AGRAV] no stand among the props: %s", why);
    return false;
}

// A client stands near the bed, its world ready.
bool ClientStands(coop::net::Session& s) {
    auto& reg = coop::players::Registry::Get();
    for (int i = 1; i < static_cast<int>(coop::players::kMaxPeers); ++i) {
        if (!s.IsSlotWorldReady(i) || !coop::prop_snapshot::IsBracketClosed(i)) continue;
        coop::RemotePlayer* const rp = reg.Puppet(static_cast<uint8_t>(i));
        ue_wrap::FVector at{};
        if (rp && rp->valid() && rp->HasPose() && E::TryGetActorLocation(rp->GetActor(), at) &&
            Dist(at, ue_wrap::FVector{g_spot.x, g_spot.y, g_spot.z}) <= kNearBedCm)
            return true;
    }
    return false;
}

}  // namespace

namespace detail {
namespace {

// A component the trigger holds in the member at `off`; null when it did not resolve or the component is gone.
void* PartAt(const void* trig, int32_t off) {
    void* const part = off < 0 ? nullptr : *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(trig) + off);
    return part && R::IsLive(part) ? part : nullptr;
}

}  // namespace

void* Trigger() {
    void* one = nullptr;
    return ue_wrap::world_instances::Find(L"trigger_agrav_C", &one, 1) > 0 ? one : nullptr;
}

Event ReadEvent() {
    Event ev;
    void* const trig = Trigger();
    if (!trig) return ev;
    void* const cls = R::ClassOf(trig);
    static const int32_t shown = R::FindPropertyOffset(cls, L"aa");
    static const int32_t props = R::FindPropertyOffset(cls, L"props");
    if (shown < 0 || props < 0) return ev;
    auto* const at = static_cast<uint8_t*>(trig);
    ev.read = true;
    ev.shown = *reinterpret_cast<const float*>(at + shown);
    ev.props = *reinterpret_cast<const int32_t*>(at + props + 8);  // TArray: data, count, room
    static const int32_t light = R::FindPropertyOffset(cls, L"PointLight");
    static const int32_t hum = R::FindPropertyOffset(cls, L"arirHover_Cue");
    bool visible = false, active = false;
    if (void* const part = PartAt(trig, light)) ev.light = E::ReadComponentVisible(part, visible) && visible;
    if (void* const part = PartAt(trig, hum)) ev.hum = ue_wrap::component_calls::IsActive(part, active) && active;
    return ev;
}

bool Noted(uint32_t id) { return g_places.count(id) != 0; }

}  // namespace detail

void Install(coop::net::Session* session) {
    if (ArmNow() == Arm::Off) return;
    g_session.store(session, std::memory_order_release);
    static bool s_arms = false;
    if (!s_arms && ArmNow() != Arm::Look) {
        s_arms = true;
        detail::ArmsInstall();
    }
}

void Tick() {
    const Arm arm = ArmNow();
    if (arm == Arm::Off || g_step == Step::Over) return;
    auto* const s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running()) return;
    const bool host = s->role() == coop::net::Role::Host;
    const char* const who = host ? "host" : "client";
    if (!host && (!s->connected() || !coop::join_membership_sweep::HasLoadTailQuiesced())) return;
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    if (!me || !E::TryGetActorLocation(me, at)) return;
    const uint64_t ms = ::GetTickCount64();
    WatchSamples(ms);
    if (arm == Arm::Look && Shots() && g_step > Step::Arrive)
        if (void* const ctrl = ue_wrap::world_identity::LocalController())
            E::SetControlRotation(ctrl, coop::director::LookAt(E::GetCameraLocation(), g_look));
    switch (g_step) {
    case Step::Go:
        g_spot = coop::shelter_spot::Choose(me);
        if (g_spot.kind != coop::shelter_spot::Kind::Bed) return Invalid(who, "no spot at the bed");
        g_stand = ue_wrap::FVector{g_spot.x, g_spot.y, g_spot.z};
        if (arm == Arm::Circle && host) {   // it stays where a fresh game starts
            if (Dist(at, g_stand) < kFarCm) return Invalid(who, "the host starts under 200 m from the bed");
            g_since = ms;
            g_step = Step::Note;
            return;
        }
        if (arm == Arm::Look && Shots() && !StandAtTheThickest(me, host)) return Invalid(who, "no stand among the props");
        if (!coop::teleport_client::ApplyLocally({g_stand.X, g_stand.Y, g_stand.Z, 0.f, 0.f, 0.f}))
            return Invalid(who, "the teleport to the stand did not run");
        g_since = ms;
        g_step = Step::Arrive;
        return;
    case Step::Arrive:
        if (Dist(at, g_stand) <= kArrivedCm) {
            g_since = g_arrivedMs = ms;
            g_step = Step::Note;
        } else if (ms - g_since >= kWindowMs) {
            Invalid(who, "the teleport did not bring me to the stand");
        }
        return;
    case Step::Note:
        if (ms - g_since < kSettleMs || (arm == Arm::Look && host && !ClientStands(*s))) return;
        NotePlaces(who);
        g_since = ms;
        g_step = arm != Arm::Look ? Step::Arms : host ? Step::Wait : Step::Look;
        return;
    case Step::Wait:
        // The client notes its places kSettleMs after its own arrival; twice that is past it.
        if (ms - g_since < 2 * kSettleMs) return;
        if (!coop::event_fire_sync::HostFire(coop::event_fire_sync::FireKind::RunEvent, L"agrav", L"None"))
            return Invalid(who, "the event was not fired");
        UE_LOGI("[AGRAV] host: ms=%llu fired the event", static_cast<unsigned long long>(ms));
        g_since = ms;
        g_step = Step::Look;
        return;
    case Step::Look:
        Look(who, ms);
        if (!host) return;  // the client looks until the run ends
        // The end: the event is over and either nothing moves or, for the few props that tremble for good, a while has gone.
        if (!g_overAt && g_floated && ms - g_since > 30000 && ReadEvent().shown <= 0.f) g_overAt = ms;
        if (g_overAt && ms - g_overAt >= kOverMs) {
            g_step = Step::Over;
            UE_LOGI("[AGRAV] host DONE -- %.0f s after the fire, %d looks without a move",
                    static_cast<double>(ms - g_since) / 1000.0, g_still);
        } else if (ms - g_since >= kWindowMs) {
            Invalid(who, g_floated ? "the props did not come to rest" : "no shared prop floated here");
        }
        return;
    case Step::Arms: {
        Look(who, ms);
        const detail::Tick t{s, arm, host, me, at, {g_spot.x, g_spot.y, g_spot.z}, ms, g_arrivedMs};
        if (detail::ArmTick(t)) g_step = Step::Over;
        return;
    }
    case Step::Over:
        return;
    }
}

void OnDisconnect() {
    g_step = Step::Go;
    g_places.clear();
    g_since = g_lookedAt = g_saidAt = g_arrivedMs = 0;
    g_floated = false;
    g_still = 0;
    g_shots = 0;
    g_overAt = 0;
    g_samples.clear();
    g_stands = 0;
    g_longestStand = g_motionMs = 0;
    if (ArmNow() != Arm::Off && ArmNow() != Arm::Look) detail::ArmsReset();
}

}  // namespace coop::dev::zero_gravity_drill
