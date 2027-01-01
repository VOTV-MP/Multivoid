// coop/dev/velocity_stick_drill.cpp -- see coop/dev/velocity_stick_drill.h.

#include "coop/dev/velocity_stick_drill.h"

#include "drive_drill_verbs.h"  // Pocket: the player's own verb (co-located private header)

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/aimed_grab.h"
#include "coop/dev/director/director.h"   // LookAt
#include "coop/dev/drill_chat.h"
#include "coop/dev/drill_fails.h"
#include "coop/dev/drill_hand.h"          // PressFire
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/net/wire_key_util.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_act_request.h"  // PendingId: a mirror's pocket is asked of the host
#include "coop/props/prop_syncer.h"
#include "coop/props/velocity_stick.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/prop_flags.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/engine/hit_result.h"

#include <windows.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <memory>
#include <string>

namespace coop::dev::velocity_stick_drill {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace N  = coop::net;
namespace DC = coop::dev::drill_chat;
namespace RV = coop::rig_verdict;
namespace VS = coop::velocity_stick;
namespace DV = coop::dev::drive_drill_verbs;
using ue_wrap::FRotator;
using ue_wrap::FVector;

enum class Arm { Off, Host, Client, Forged, Join, All };
Arm ArmOf() {
    static const Arm a = [] {
        const std::string v = coop::config::ResolveEnum(coop::config_registry::rows::velocity_stick_drill);
        return v == "host" ? Arm::Host : v == "client" ? Arm::Client : v == "forged" ? Arm::Forged : v == "join" ? Arm::Join
             : v == "all" ? Arm::All : Arm::Off;
    }();
    return a;
}

constexpr const char* kTag     = "vstick";
// all runs these arms in one game, in this order: the client arm first, in an untouched world, for its grab and throw.
constexpr Arm kLegs[] = {Arm::Client, Arm::Host, Arm::Forged};
constexpr const char* kLegNames[] = {"client", "host", "forged"};
constexpr float kLegSideCm[] = {0.f, 150.f, -150.f};   // each leg's props beside the others'
constexpr const char* kHead    = "[VSTICK-DRILL] ";
constexpr float       kAheadCm = 150.f;    // the blade's place in front of slot 1's puppet
constexpr float       kTakeCm = 100.f;     // the second blade's, within the use key's reach
constexpr float       kOnRayDeg = 6.f;     // the held blade this near the camera's ray to the bucket is on it
constexpr float       kStillDeg = 0.5f;    // and hangs still when its angle to that ray changes by less than this ...
constexpr uint64_t    kStillMs = 500;      // ... over this long
constexpr float       kGiveReachCm = 300.f;   // the thrown blade within a claim's reach of its thrower
constexpr float       kGiveStandCm = 150.f;   // the walk to one that lies farther stops this short of it
constexpr uint64_t    kBoundMs = 180000;   // any wait: past it the run says INVALID, never a verdict
constexpr uint64_t    kHostLaterMs = 20000;   // the host's own wait on top of it, so the client's reason comes first
constexpr const wchar_t* kBlade = L"prop_screwdriver_C";
constexpr const wchar_t* kTarget = L"prop_bucket_C";   // the struck prop, one that can be pocketed and does not break

// ThrowName onward is the client arm's second blade, thrown by the game's own throw, and then its end, the client
// pocketing the bucket: the host runs ThrowName, Thrown, Ending and Ended, the client ThrowName, Grab, Fire, Watch, Approach,
// Give, Stick, Pocket and Report. Whether a thrown blade meets the bucket tip first is the throw's luck, so one that rests
// unstuck is given its Hit on the bucket by the drill, as the first blade is: the client walks to it if it lies past a claim's
// reach, claims it, and calls the component's Hit once the host has granted.
enum class Step {
    Wait, Lay, Bind, Act, Read, ThrowName, Grab, Fire, Watch, Approach, Give, Stick, Thrown, Pocket, Report, Ending, Ended,
    Done
};
Step g_step = Step::Wait;
uint64_t g_stepMs = 0;
void* g_blade = nullptr;
void* g_target = nullptr;
ue_wrap::CachedObjRef g_thrown;                    // the second blade
uint32_t g_teid = 0;                               // the bucket's element id
std::unique_ptr<coop::director::AimedGrab> g_grab;   // CLIENT: its grab of the second blade
std::shared_ptr<coop::director::BackgroundWalk> g_walk;   // CLIENT: its walk to a thrown blade that lies far
bool g_given = false;                              // HOST: the thrown blade rested unstuck and is given its Hit
bool g_rowSeen = false;                            // CLIENT: the thrown blade's synced row has been open
uint32_t g_revokedBase = 0, g_restEndBase = 0;     // CLIENT: its rows revoked, and ended at rest, by the throw
uint32_t g_refusedBase = 0;                        // CLIENT: ActsRefused before the pocket
float g_nearestDeg = 180.f;                        // CLIENT: the nearest the held blade came to the view ray to the bucket
float g_stillDeg = 0.f;                            // CLIENT: its angle to that ray when it last moved, and when
uint64_t g_stillMs = 0;
float g_releaseDot = 2.f;                          // CLIENT: AxisDot of the blade at its throw
VS::Counts g_base{};
bool g_named2 = false;
bool g_saidStuck = false;   // the host arm: the host's copy is stuck and the client has been told

int g_leg = 0;                     // all: the arm running
coop::dev::DrillFails g_fails;     // HOST, all: the legs a red has failed

void Next(Step s) { g_step = s; g_stepMs = ::GetTickCount64(); }
bool Expired() { return g_stepMs && ::GetTickCount64() - g_stepMs > kBoundMs; }
Arm Leg() { return ArmOf() == Arm::All ? kLegs[g_leg] : ArmOf(); }
// The words that name a leg's props, apart from the other legs' in all.
std::string Word(const char* what) {
    return std::string("vstick ") + what + (ArmOf() == Arm::All ? "-" + std::to_string(g_leg) : std::string()) + " ";
}
// An all red's failed leg is recorded and the next runs; a green, or velocity_stick_off, which hides the others, ends here.
bool GoingOn() {
    return coop::config::ResolveFlag(coop::config_registry::rows::velocity_stick_ask_off) ||
           coop::config::ResolveFlag(coop::config_registry::rows::velocity_stick_judge_off) ||
           coop::config::ResolveFlag(coop::config_registry::rows::velocity_stick_hung_off);
}
void End(RV::Outcome o, const std::string& why) {
    UE_LOGI("%s%s", kHead, why.c_str());
    if (ArmOf() == Arm::All && (o == RV::Outcome::Pass || (o == RV::Outcome::Fail && GoingOn()))) {
        if (o == RV::Outcome::Fail) g_fails.Add(kTag, kLegNames[g_leg], why);
        if (g_leg + 1 < static_cast<int>(std::size(kLegs))) {
            ++g_leg;
            g_blade = g_target = nullptr;
            g_saidStuck = false;
            return Next(Step::Wait);
        }
    }
    if (g_fails.Any()) g_fails.Say(kTag);
    else RV::Say(kTag, o, "%s", why.c_str());
    Next(Step::Done);
}

template <typename T> T* FieldOf(void* o, const wchar_t* name) {
    const int32_t off = o ? R::FindPropertyOffset(R::ClassOf(o), name) : -1;
    return off >= 0 ? reinterpret_cast<T*>(static_cast<char*>(o) + off) : nullptr;
}
bool Frozen(void* p) { return p && R::IsLive(p) && ue_wrap::prop::IsFrozen(p); }
uint32_t EidOf(void* a) {
    const auto e = coop::element::Registry::Get().EidForActor(a);
    return e == coop::element::kInvalidId ? 0u : static_cast<uint32_t>(e);
}
void* CopyOf(uint32_t eid) {
    return eid ? coop::element::LiveActorOfType(static_cast<coop::element::ElementId>(eid), coop::element::ElementType::Prop)
               : nullptr;
}
// The blade's velocityStuck component (a drill's one look: no timed path).
void* StuckOf(void* prop) {
    for (void* c : R::FindObjectsByClass(L"velocityStuck_C"))
        if (c && R::IsLive(c) && !R::NameStartsWith(R::NameOf(c), L"Default__"))
            if (void** p = FieldOf<void*>(c, L"prop"); p && *p == prop) return c;
    return nullptr;
}
FVector Rotate(const FRotator& r, const FVector& v) {   // the engine's rotation matrix
    const float d = 3.14159265f / 180.f;
    const float cp = std::cos(r.Pitch * d), sp = std::sin(r.Pitch * d), cy = std::cos(r.Yaw * d), sy = std::sin(r.Yaw * d);
    const float cr = std::cos(r.Roll * d), sr = std::sin(r.Roll * d);
    const FVector x{cp * cy, cp * sy, sp}, y{sr * sp * cy - cr * sy, sr * sp * sy + cr * cy, -sr * cp};
    const FVector z{-(cr * sp * cy + sr * sy), cy * sr - cr * sp * sy, cr * cp};
    return FVector{v.X * x.X + v.Y * y.X + v.Z * z.X, v.X * x.Y + v.Y * y.Y + v.Z * z.Y, v.X * x.Z + v.Y * y.Z + v.Z * z.Z};
}
// A throw's end on `prop`'s own copy, through its component's Hit: an impulse well past its threshold, along its blade
// (a flipped component wants it against the blade, or square to it when its test takes the dot's size), on `struck`.
bool HardHit(void* prop, void* struck) {
    void* const vs = StuckOf(prop);
    void** const comp = vs ? FieldOf<void*>(vs, L"comp") : nullptr;
    const FVector* const vec = vs ? FieldOf<FVector>(vs, L"vec") : nullptr;
    const bool* const flip = vs ? FieldOf<bool>(vs, L"flip") : nullptr;
    const bool* const abs = vs ? FieldOf<bool>(vs, L"abs") : nullptr;
    const float* const thr = vs ? FieldOf<float>(vs, L"thr") : nullptr;
    FRotator rot{};
    FVector at{};
    if (!comp || !*comp || !vec || !struck || !E::TryGetComponentWorldRotation(*comp, rot) || !E::TryGetActorLocation(prop, at))
        return false;
    FVector n = Rotate(rot, *vec);
    const float len = std::sqrt(n.X * n.X + n.Y * n.Y + n.Z * n.Z);
    if (len > 0.f) n = FVector{n.X / len, n.Y / len, n.Z / len};
    if (flip && *flip) n = abs && *abs ? FVector{-n.Y, n.X, 0.f} : FVector{-n.X, -n.Y, -n.Z};
    const float push = (thr ? *thr : 1000.f) * 1000.f;
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(vs), L"Hit"));
    return f.valid() && f.Set<void*>(L"HitComponent", *comp) && f.Set<void*>(L"OtherActor", struck) &&
           f.Set<void*>(L"OtherComp", E::RootComponentOf(struck)) &&
           f.Set<FVector>(L"NormalImpulse", FVector{n.X * push, n.Y * push, n.Z * push}) &&
           ue_wrap::hit_result::WriteNormal(f, L"Hit", struck, E::RootComponentOf(struck), at, n) && ue_wrap::Call(vs, f);
}

// ---- THE CLIENT ARM'S THROW ----
// The blade's axis (its component's vec) against the line from it to `to`, 1 along it; 2 when either does not read. The
// game's own test sticks it for a dot of the axis and the struck face's normal from its `threshold` up.
float AxisDot(void* prop, const FVector& to) {
    void* const vs = StuckOf(prop);
    void** const comp = vs ? FieldOf<void*>(vs, L"comp") : nullptr;
    const FVector* const vec = vs ? FieldOf<FVector>(vs, L"vec") : nullptr;
    FRotator rot{};
    FVector at{};
    if (!comp || !*comp || !vec || !E::TryGetComponentWorldRotation(*comp, rot) || !E::TryGetActorLocation(prop, at)) return 2.f;
    const FVector n = Rotate(rot, *vec), d{to.X - at.X, to.Y - at.Y, to.Z - at.Z};
    const float len = std::sqrt((n.X * n.X + n.Y * n.Y + n.Z * n.Z) * (d.X * d.X + d.Y * d.Y + d.Z * d.Z));
    return len > 0.f ? (n.X * d.X + n.Y * d.Y + n.Z * d.Z) / len : 2.f;
}

// What the wait for the thrown blade has seen: whether its Hit ran, how it was turned at the release, where it lies now.
void SayThrow(const char* when) {
    void* const bucket = CopyOf(g_teid);
    FVector at{}, rockAt{};
    float away = -1.f;
    if (bucket && g_thrown.Get() && E::TryGetActorLocation(bucket, rockAt) && E::TryGetActorLocation(g_thrown.Get(), at))
        away = std::sqrt((at.X - rockAt.X) * (at.X - rockAt.X) + (at.Y - rockAt.Y) * (at.Y - rockAt.Y));
    UE_LOGI("%sclient: the thrown blade %s: %.0f cm from the bucket, its Hit ran %d (0 never, 1 ran), its axis at the release "
            "%.2f to the line to the bucket, its row granted %d", kHead, when, away, VS::dev::WatchedHit(), g_releaseDot,
            g_rowSeen ? 1 : 0);
}

// A second blade in front of slot 1 on its line to the bucket, for it to take and throw.
bool LaySecondBlade() {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(1);
    FVector at{}, rockAt{};
    if (!rp || !rp->valid() || !E::TryGetActorLocation(rp->GetActor(), at) || !g_target ||
        !E::TryGetActorLocation(g_target, rockAt))
        return false;
    const float dx = rockAt.X - at.X, dy = rockAt.Y - at.Y;
    const float len = std::sqrt(dx * dx + dy * dy);
    if (len <= 1.f) return false;
    g_thrown.Set(ue_wrap::item_spawn::Spawn(kBlade, FVector{at.X + dx / len * kTakeCm, at.Y + dy / len * kTakeCm, at.Z + 20.f}));
    return g_thrown.Get() != nullptr;
}

// CLIENT: the asks of this peer's own hand the host has refused, of any reason.
uint32_t ActsRefused() {
    uint32_t n = 0;
    for (size_t i = 0; i < N::kPropActReasons; ++i)
        n += coop::prop_act_request::dev::RefusedCount(static_cast<N::PropActReason>(i));
    return n;
}

// CLIENT: it cannot go on. The host is told why at once, and its verdict names it.
void Quit(const std::string& why) {
    UE_LOGW("%sclient: cannot go on: %s", kHead, why.c_str());
    DC::Say("vstick quit " + why);
    Next(Step::Done);
}

// CLIENT: what its throw's step waits for, its reason when the wait passes the bound.
const char* Awaited() {
    switch (g_step) {
    case Step::ThrowName: return "the second blade to take never came";
    case Step::Grab:      return "its grab of the second blade never ended";
    case Step::Fire:      return "the held blade neither came onto the view nor hung still";
    case Step::Watch:     return "the thrown blade's row never closed";
    case Step::Approach:  return "its walk to the thrown blade never ended";
    case Step::Give:      return "its claim of the thrown blade was never granted";
    case Step::Stick:     return "the given Hit made no stick";
    case Step::Pocket:    return "the host's word to pocket never came";
    default:              return "its pocket of the bucket was never answered";
    }
}

// CLIENT: the second blade taken by the use key's grab and thrown at the bucket by the fire key, as a player does.
void ThrowTick() {
    if (Expired()) {
        if (g_step == Step::Fire)
            UE_LOGI("%sclient: the held blade never came within %.0f deg of the ray to the bucket, nearest %.1f", kHead,
                    kOnRayDeg, g_nearestDeg);
        if (g_step == Step::Watch || g_step == Step::Give || g_step == Step::Stick) SayThrow("was still waited for at its bound");
        return Quit(Awaited());
    }
    void* const player = coop::players::Registry::Get().Local();
    if (!player) return;
    switch (g_step) {
    case Step::ThrowName: {
        std::string eid;
        if (!DC::SeenRestOf("vstick throwit ", &eid)) return;
        g_thrown.Set(CopyOf(std::strtoul(eid.c_str(), nullptr, 10)));
        if (!g_thrown.Get()) return;
        g_grab = std::make_unique<coop::director::AimedGrab>(player, g_thrown.Get());
        Next(Step::Grab);
        return;
    }
    case Step::Grab: {
        const coop::director::GrabState got = g_grab->Tick();
        if (got == coop::director::GrabState::Working) return;
        if (got == coop::director::GrabState::Failed) return Quit(g_grab->Why());
        void* const bucket = CopyOf(g_teid);
        FVector at{};
        if (!bucket || !E::TryGetActorLocation(bucket, at)) return Quit("its copy of the bucket is gone");
        E::SetControlRotation(E::GetController(player), coop::director::LookAt(E::GetCameraLocation(), at));
        g_nearestDeg = 180.f;
        g_stillMs = 0;
        Next(Step::Fire);   // the throw waits for the held blade to swing onto the view
        return;
    }
    case Step::Fire: {
        // The held body swings to the view after the turn, and a throw flies from where the body is: fired off the ray to
        // the bucket, it passes beside it. The blade hangs off the point it is held by, so its middle can come to rest past
        // kOnRayDeg: one that hangs still is thrown from there, and a miss is given its Hit below.
        void* const bucket = CopyOf(g_teid);
        if (!bucket) return Quit("its copy of the bucket is gone");
        FVector at{}, centre{}, extent{};
        if (!E::TryGetActorLocation(bucket, at) || !g_thrown.Get() || !E::GetActorBounds(g_thrown.Get(), true, centre, extent))
            return;
        const FVector eye = E::GetCameraLocation();
        const float off = E::RotatorAngleDeg(coop::director::LookAt(eye, centre), coop::director::LookAt(eye, at));
        g_nearestDeg = off < g_nearestDeg ? off : g_nearestDeg;
        if (off > kOnRayDeg) {
            const uint64_t now = ::GetTickCount64();
            if (!g_stillMs || std::fabs(off - g_stillDeg) >= kStillDeg) {
                g_stillDeg = off;
                g_stillMs = now;
                return;
            }
            if (now - g_stillMs < kStillMs) return;
        }
        UE_LOGI("%sclient: throws the held blade %.1f deg off the ray to the bucket", kHead, off);
        g_releaseDot = AxisDot(g_thrown.Get(), at);
        if (!coop::dev::drill_hand::PressFire(player) || coop::director::Grabbing(player) == g_thrown.Get())
            return Quit("the fire key did not throw the held blade");
        VS::dev::WatchHit(g_thrown.Get());
        g_rowSeen = false;
        g_revokedBase = coop::prop_syncer::dev::CountOf(coop::prop_syncer::dev::Count::Revoked);
        g_restEndBase = coop::prop_syncer::dev::CountOf(coop::prop_syncer::dev::Count::RestEnds);
        Next(Step::Watch);
        return;
    }
    case Step::Watch: {
        if (Frozen(g_thrown.Get())) {
            DC::Say("vstick c1 threw stuck");
            return Next(Step::Pocket);
        }
        if (VS::dev::WatchedHit() < 0) {
            DC::Say("vstick c1 threw skipped");
            return Next(Step::Done);
        }
        // The thrown blade's synced row is open from the host's grant to its rest: closed with the copy free, it missed.
        const auto st = coop::prop_syncer::dev::EntryOf(EidOf(g_thrown.Get())).state;
        if (st != coop::prop_syncer::dev::EntryState::None) {
            if (st == coop::prop_syncer::dev::EntryState::Syncing) g_rowSeen = true;
            return;
        }
        if (!g_rowSeen) return;
        // The row is closed. Only this client's own rest End says at rest, and the drill gives a Hit only to a blade whose own
        // Hit its watch has seen.
        SayThrow("closed its row unstuck");
        namespace CS = coop::prop_syncer::dev;
        const char* const why =
            CS::CountOf(CS::Count::Revoked) != g_revokedBase    ? "the host revoked the thrown blade's row"
            : CS::CountOf(CS::Count::RestEnds) == g_restEndBase ? "the thrown blade's row closed with no rest End"
            : VS::dev::WatchedHit() == 0                        ? "the thrown blade's own Hit was never seen"
                                                                : nullptr;
        if (why) return Quit(why);
        UE_LOGI("%sclient: it rests unstuck, and the drill gives it its Hit", kHead);
        DC::Say("vstick c1 given");
        FVector at{}, me{};
        if (!E::TryGetActorLocation(g_thrown.Get(), at) || !E::TryGetActorLocation(player, me))
            return Quit("where the thrown blade lies did not read");
        const float dx = me.X - at.X, dy = me.Y - at.Y, away = std::sqrt(dx * dx + dy * dy);
        if (away <= kGiveReachCm) return Next(Step::Give);
        g_walk = coop::director::StartBackgroundWalk(
            FVector{at.X + dx / away * kGiveStandCm, at.Y + dy / away * kGiveStandCm, me.Z}, 40.f, 20, /*carry=*/false, nullptr,
            /*straight=*/false, /*walkFromHere=*/true);
        Next(Step::Approach);
        return;
    }
    case Step::Approach: {
        const int state = g_walk ? g_walk->state.load() : 2;
        if (state == 0) return;
        g_walk.reset();
        if (state != 1) return Quit("the walk to the thrown blade failed");
        Next(Step::Give);
        return;
    }
    case Step::Give: {
        // The host's grant, as for the first blade: a refused claim's entry closes, and the claim is sent again once its
        // backoff passes (the host coasts the blade until it sleeps).
        const auto st = coop::prop_syncer::dev::EntryOf(EidOf(g_thrown.Get())).state;
        if (st == coop::prop_syncer::dev::EntryState::None)
            coop::prop_syncer::Claim(g_thrown.Get(), N::PropSyncReason::DevDrill);
        if (st != coop::prop_syncer::dev::EntryState::Syncing) return;
        void* const bucket = CopyOf(g_teid);
        if (!bucket) return Quit("its copy of the bucket is gone");
        VS::dev::WatchHit(g_thrown.Get());
        if (!HardHit(g_thrown.Get(), bucket)) return Quit("the drill's Hit on the thrown blade did not run");
        UE_LOGI("%sclient: the drill gave the thrown blade its Hit on the bucket", kHead);
        Next(Step::Stick);
        return;
    }
    case Step::Stick:   // the stick commits some frames after the Hit
        if (Frozen(g_thrown.Get())) {
            DC::Say("vstick c1 threw stuck");
            return Next(Step::Pocket);
        }
        if (VS::dev::WatchedHit() < 0) {
            DC::Say("vstick c1 threw skipped");
            return Next(Step::Done);
        }
        return;
    case Step::Pocket: {
        if (!DC::SeenHas("vstick endit")) return;
        void* const bucket = CopyOf(g_teid);
        if (!bucket) return Quit("its copy of the bucket is gone before the pocket");
        g_refusedBase = ActsRefused();
        // A mirror's pocket is cancelled and asked of the host: false at once, with the act pending.
        if (!DV::Pocket(player, bucket) && coop::prop_act_request::dev::PendingId() == 0) {
            DC::Say("vstick c1 nopocket");
            return Next(Step::Done);
        }
        Next(Step::Report);
        return;
    }
    case Step::Report:
        // This copy of the bucket went before the host's did, and the host's freed row is ahead of its word "gone".
        if (!DC::SeenHas("vstick gone")) {
            if (ActsRefused() == g_refusedBase) return;
            DC::Say("vstick c1 nopocket");   // the host's log names the term that refused it
            return Next(Step::Done);
        }
        DC::Say(std::string("vstick c1 loose=") + (Frozen(g_blade) ? "0" : "1"));
        Next(Step::Done);
        return;
    default:
        return;
    }
}

// ---- HOST ----
void HostTick(N::Session& s, Arm arm) {
    std::string quit;   // a client that cannot go on says why, at any step
    if (DC::SeenRestOf("vstick quit ", &quit)) return End(RV::Outcome::Invalid, "the client could not go on: " + quit);
    switch (g_step) {
    case Step::Wait: {
        if (!coop::host_world_settle::Settled() || !s.IsSlotWorldReady(1) || !DC::SeenHas("vstick c1 ready")) return;
        if (!g_stepMs) g_stepMs = ::GetTickCount64();
        coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(1);
        FVector at{};
        if (!rp || !rp->valid() || !rp->HasPose() || !E::TryGetActorLocation(rp->GetActor(), at)) {
            if (Expired()) End(RV::Outcome::Invalid, "slot 1's puppet never took a pose");
            return;
        }
        const FVector f = E::GetActorForwardVector(rp->GetActor());
        const float side = ArmOf() == Arm::All ? kLegSideCm[g_leg] : 0.f;
        const FVector spot{at.X + f.X * kAheadCm - f.Y * side, at.Y + f.Y * kAheadCm + f.X * side, at.Z + 20.f};
        g_blade = ue_wrap::item_spawn::Spawn(kBlade, spot);
        const bool bucket = arm != Arm::Forged;
        if (bucket) g_target = ue_wrap::item_spawn::Spawn(kTarget, FVector{spot.X, spot.Y + 60.f, spot.Z});
        if (!g_blade || (bucket && !g_target)) return End(RV::Outcome::Invalid, "the drill's props did not spawn");
        Next(Step::Bind);
        return;
    }
    case Step::Bind: {
        const uint32_t eid = EidOf(g_blade), teid = g_target ? EidOf(g_target) : 0;
        if (!eid || (g_target && !teid)) {
            if (Expired()) End(RV::Outcome::Invalid, "a laid prop never took an element id");
            return;
        }
        g_base = VS::GetCounts();
        g_teid = teid;
        DC::Say(Word("armed") + std::to_string(eid) + " " + std::to_string(teid));
        UE_LOGI("%shost: laid the blade (eid %u)%s", kHead, eid, teid ? " and the bucket it will stick into" : "");
        Next(Step::Act);
        return;
    }
    case Step::Act: {
        if (arm == Arm::Join) {   // the host's own stick, before the joiner comes
            if (!HardHit(g_blade, g_target)) return End(RV::Outcome::Invalid, "the hard hit did not run");
            Next(Step::Read);
            return;
        }
        if (!DC::SeenHas(Word("c1 seen"))) {
            if (Expired()) End(RV::Outcome::Invalid, "the client never saw its copy");
            return;
        }
        if (arm == Arm::Host && !HardHit(g_blade, g_target)) return End(RV::Outcome::Invalid, "the hard hit did not run");
        Next(Step::Read);
        return;
    }
    case Step::Read: {
        const VS::Counts c = VS::GetCounts();
        std::string rest;
        if (arm == Arm::Host) {
            // The stick commits some frames after the hit; its row leaves at the commit, ahead of this word on the same lane.
            if (!g_saidStuck && Frozen(g_blade)) {
                DC::Say("vstick host stuck");
                g_saidStuck = true;
            }
            if (!DC::SeenRestOf("vstick c1 frozen=", &rest)) break;
            void* parent = nullptr;
            const bool host = Frozen(g_blade) && E::GetAttachParentActor(g_blade, parent) && parent == g_target;
            return End(host && rest == "1 attached=1" ? RV::Outcome::Pass : RV::Outcome::Fail,
                       std::string("a hard hit on the host's blade into a bucket: the host's copy stuck and hung=") +
                           (host ? "1" : "0") + ", the client's frozen=" + rest);
        }
        if (arm == Arm::Client) {
            // The client's ask is sent ahead of its word on the same lane: none counted by now means none was sent.
            if (!DC::SeenHas("vstick c1 stuck here")) break;
            if (c.asked == g_base.asked)
                return End(RV::Outcome::Fail, "the client's blade stuck on its own copy and the host was never asked");
            if (c.granted == g_base.granted && c.refused == g_base.refused) break;   // queued, not judged yet
            // The frozen flag rides the client's own rows; the hang from the bucket is the granted stick's alone.
            void* parent = nullptr;
            const bool host = Frozen(g_blade) && E::GetAttachParentActor(g_blade, parent) && parent == g_target;
            if (!host || c.granted == g_base.granted)
                return End(RV::Outcome::Fail, std::string("the client's stick of the blade it drives into a bucket: the host "
                                                          "granted ") +
                                                  std::to_string(c.granted - g_base.granted) +
                                                  ", the host's copy stuck and hung=" + (host ? "1" : "0"));
            if (!LaySecondBlade()) return End(RV::Outcome::Invalid, "the second blade did not spawn");
            Next(Step::ThrowName);
            return;
        }
        if (arm == Arm::Forged) {
            if (c.granted > g_base.granted)
                return End(RV::Outcome::Fail, "a stick asked for a blade the client does not drive was granted");
            if (c.refused > g_base.refused)
                return End(Frozen(g_blade) ? RV::Outcome::Fail : RV::Outcome::Pass,
                           std::string("a stick asked for a blade the client does not drive: refused, the host's copy frozen=") +
                               (Frozen(g_blade) ? "1" : "0"));
            break;
        }
        // Join: once slot 2's world is up the host names the blade again, since a joiner reads no chat from before it came.
        if (!g_named2 && s.IsSlotWorldReady(2)) {
            DC::Say("vstick armed2 " + std::to_string(EidOf(g_blade)) + " " + std::to_string(EidOf(g_target)));
            g_named2 = true;
        }
        // The joiner's copy hangs from its copy of the bucket, as the host's does.
        if (!DC::SeenRestOf("vstick c2 joined ", &rest)) break;
        void* parent = nullptr;
        const bool hostOn = E::GetAttachParentActor(g_blade, parent) && parent == g_target && Frozen(g_blade);
        return End(hostOn && rest == "frozen=1 attached=1" ? RV::Outcome::Pass : RV::Outcome::Fail,
                   std::string("the host's blade stuck in the bucket before the join (host attached=") + (hostOn ? "1" : "0") +
                       "): the joiner's copy " + rest);
    }
    case Step::ThrowName: {
        const uint32_t eid = EidOf(g_thrown.Get());
        if (!eid) break;
        g_base = VS::GetCounts();
        DC::Say("vstick throwit " + std::to_string(eid));
        Next(Step::Thrown);
        return;
    }
    case Step::Thrown: {
        if (DC::SeenHas("vstick c1 threw skipped"))
            return End(RV::Outcome::Fail, "the client's own thrown blade got a Hit, and it did not run on the client");
        if (!g_given && DC::SeenHas("vstick c1 given")) {
            g_given = true;
            UE_LOGI("%shost: the thrown blade rested unstuck: the drill gives it its Hit, it is no natural stick", kHead);
        }
        if (!DC::SeenHas("vstick c1 threw stuck")) break;
        const VS::Counts c = VS::GetCounts();
        if (c.asked == g_base.asked)
            return End(RV::Outcome::Fail, "the client's thrown blade stuck on its own copy and the host was never asked");
        if (c.granted == g_base.granted && c.refused == g_base.refused) break;   // queued, not judged yet
        const bool stuck = Frozen(g_thrown.Get());
        if (!stuck || c.granted == g_base.granted)
            return End(RV::Outcome::Fail, std::string("the client's blades, one driven into a bucket and one thrown at it: of the "
                                                      "thrown one the host granted ") +
                                              std::to_string(c.granted - g_base.granted) + ", the host's copy stuck=" +
                                              (stuck ? "1" : "0"));
        void* parent = nullptr;
        if (!Frozen(g_blade) || !E::GetAttachParentActor(g_blade, parent) || parent != g_target)
            return End(RV::Outcome::Invalid, "the first blade no longer hung from the bucket before the bucket's end");
        DC::Say("vstick endit");
        Next(Step::Ending);
        return;
    }
    case Step::Ending:
        if (DC::SeenHas("vstick c1 nopocket")) return End(RV::Outcome::Invalid, "the client could not pocket the bucket");
        if (CopyOf(g_teid)) break;   // the pocket's grant has not ended the host's bucket yet
        // The lane frees the blade ahead of the bucket's destroy, in the same call: what it is now it stays.
        if (Frozen(g_blade))
            return End(RV::Outcome::Fail, "the client pocketed the bucket its blade hung from, and the host's blade stayed "
                                          "frozen in the air");
        DC::Say("vstick gone");
        Next(Step::Ended);
        return;
    case Step::Ended: {
        std::string loose;
        if (!DC::SeenRestOf("vstick c1 loose=", &loose)) break;
        return End(loose == "1" ? RV::Outcome::Pass : RV::Outcome::Fail,
                   std::string("both of the client's blades stuck as it asked (") +
                       (g_given ? "the thrown one on a Hit the drill gave it after its throw rested unstuck"
                                : "the thrown one on its own Hit") +
                       "), and with the bucket in its pocket the host's blade came loose and the client's loose=" + loose);
    }
    default:
        return;
    }
    if (g_stepMs && ::GetTickCount64() - g_stepMs > kBoundMs + kHostLaterMs)
        End(RV::Outcome::Invalid, "the other side's word never came");
}

// ---- CLIENTS ----
void ClientTick(N::Session& s, uint8_t me) {
    if (ArmOf() == Arm::All && g_leg + 1 < static_cast<int>(std::size(kLegs)) &&
        DC::SeenHas("vstick armed-" + std::to_string(g_leg + 1) + " ")) {
        ++g_leg;
        g_blade = nullptr;
        g_grab.reset();
        g_thrown.Reset();
        Next(Step::Bind);
    }
    const Arm arm = Leg();
    std::string armed;
    if (g_step == Step::Wait) {
        if (!coop::net_pump::HasAnnouncedWorldReady()) return;
        if (me == 1) DC::Say("vstick c1 ready");
        Next(Step::Bind);
        return;
    }
    if (g_step == Step::ThrowName || g_step == Step::Grab || g_step == Step::Fire || g_step == Step::Watch ||
        g_step == Step::Approach || g_step == Step::Give || g_step == Step::Stick || g_step == Step::Pocket ||
        g_step == Step::Report)
        return ThrowTick();
    if (g_step != Step::Bind && g_step != Step::Act && g_step != Step::Read) return;
    const bool mine = arm == Arm::Join ? me == 2 : me == 1;   // this client takes part in the leg
    // A wait past its bound: the client the leg is about says why, any other just ends.
    const auto giveUp = [mine](const char* why) { mine ? Quit(why) : Next(Step::Done); };
    if (!DC::SeenRestOf(arm == Arm::Join ? "vstick armed2 " : Word("armed"), &armed)) {
        if (Expired()) giveUp("the host's word on the laid props never came");
        return;
    }
    char* end = nullptr;
    const uint32_t eid = std::strtoul(armed.c_str(), &end, 10);
    const uint32_t teid = std::strtoul(end, nullptr, 10);
    g_teid = teid;
    g_blade = CopyOf(eid);
    if (!g_blade) {
        if (g_step != Step::Bind) return Quit("its copy of the blade is gone");
        if (Expired()) giveUp("its copy of the blade never came");
        return;
    }
    if (arm == Arm::Join) {   // slot 2 alone, the joiner: its copy and its copy of the bucket, once its world is up
        if (me != 2) return;   // the host's replay of its stick is ahead of the word that named the blade again
        void* const bucket = CopyOf(teid);
        if (!bucket) {   // the row waits for both copies, so nothing is said before both are here
            if (Expired()) Quit("its copy of the bucket never came");
            return;
        }
        void* parent = nullptr;
        const bool attached = E::GetAttachParentActor(g_blade, parent) && parent == bucket;
        DC::Say(std::string("vstick c2 joined frozen=") + (Frozen(g_blade) ? "1" : "0") + " attached=" + (attached ? "1" : "0"));
        Next(Step::Done);
        return;
    }
    if (me != 1) return;
    if (g_step == Step::Bind) {
        if (teid && !CopyOf(teid)) {   // the bucket's copy too, so that one missing later is gone
            if (Expired()) Quit("its copy of the bucket never came");
            return;
        }
        DC::Say(Word("c1 seen"));
        Next(Step::Act);
        return;
    }
    if (teid && !CopyOf(teid)) return Quit("its copy of the bucket is gone");
    if (g_step == Step::Act) {
        if (arm == Arm::Host) { Next(Step::Read); return; }
        if (arm == Arm::Client) {
            // The host's grant, not the pending claim: until it lands the host drives its own copy. A refused claim's
            // entry closes, and the claim is sent again once its backoff passes.
            const auto st = coop::prop_syncer::dev::EntryOf(eid).state;
            if (st == coop::prop_syncer::dev::EntryState::None) coop::prop_syncer::Claim(g_blade, N::PropSyncReason::DevDrill);
            if (st != coop::prop_syncer::dev::EntryState::Syncing) {
                if (Expired()) Quit("its claim of the blade was never granted");
                return;
            }
            if (!HardHit(g_blade, CopyOf(teid))) return Quit("its hard hit did not run");
            Next(Step::Read);
            return;
        }
        // Forged: a raw ask for the host's blade, which this client does not drive.
        N::VelocityStickPayload p{};
        N::WireKeyFromString(ue_wrap::prop::GetInteractableKeyString(g_blade), p.key);
        p.eid = eid;
        p.stuck = N::kVelocityStuck;
        FVector at{};
        E::TryGetActorLocation(g_blade, at);
        p.x = at.X; p.y = at.Y; p.z = at.Z;
        s.SendReliable(N::ReliableKind::VelocityStickAsk, &p, sizeof(p));
        UE_LOGI("%sclient: a raw VelocityStickAsk sent for eid %u", kHead, eid);
        Next(Step::Done);
        return;
    }
    if (arm == Arm::Host) {
        // The host's row is ahead of its word "stuck": at the word, this copy has taken whatever the host sent.
        if (!DC::SeenHas("vstick host stuck")) {
            if (Expired()) Quit("the host's word on its stuck blade never came");
            return;
        }
        void* parent = nullptr;
        const bool hung = E::GetAttachParentActor(g_blade, parent) && parent == CopyOf(teid);
        DC::Say(std::string("vstick c1 frozen=") + (Frozen(g_blade) ? "1" : "0") + " attached=" + (hung ? "1" : "0"));
        Next(Step::Done);
        return;
    }
    if (Frozen(g_blade)) {
        DC::Say("vstick c1 stuck here");
        return Next(Step::ThrowName);
    }
    if (Expired()) Quit("its own blade never stuck");
}

}  // namespace

void Tick(N::Session* s) {
    const Arm arm = ArmOf();
    if (arm == Arm::Off || !s || !s->running() || !s->connected()) return;
    const bool host = s->role() == N::Role::Host;
    if (g_step == Step::Done && (host || arm != Arm::All)) return;   // a client of all waits for the next leg
    if (host) HostTick(*s, Leg());
    else ClientTick(*s, coop::players::Registry::Get().LocalPeerId());
}

void OnDisconnect() {
    if (g_step == Step::Done) return;
    g_step = Step::Wait;
    g_stepMs = 0;
    g_blade = g_target = nullptr;
    g_thrown.Reset();
    g_grab.reset();
    g_given = false;
    g_named2 = false;
    g_saidStuck = false;
    g_leg = 0;
}

}  // namespace coop::dev::velocity_stick_drill
