// coop/dev/self_end_drill_acts.cpp -- see coop/dev/self_end_drill.h: what a player does in a leg (the hand's take, aim
// and throw; the walk to water; the straight walk over, onto and off a mine) and the small engine reads and writes
// around it. The host and the guest run the same act.

#include "self_end_drill_detail.h"  // co-located private header (src tree, not include/)

#include "drive_drill_verbs.h"  // Throw: the player's own throw (co-located private header)

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/director.h"
#include "coop/dev/director/stand_check.h"
#include "coop/dev/drill_hand.h"
#include "coop/dev/drill_props.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/teleport_client.h"

#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <cmath>
#include <memory>
#include <string>
#include <vector>

namespace coop::dev::self_end_drill::detail {
namespace {

namespace R  = ue_wrap::reflection;
namespace OI = ue_wrap::object_index;
namespace E  = ue_wrap::engine;
namespace CD = coop::director;

constexpr float kWallAheadCm = 100.f;  // a contact at once, before the thing's id has come back
// A flare's long throw goes 57 degrees up at 15 m/s. Its first 1.2 s are traced clear, three times what the guest's first
// row takes at 300 ms of ping; what it lands on after that does not matter.
constexpr float kLobCos = 0.545f, kLobSin = 0.839f;
constexpr float kThrowCmPerS = 1500.f;
constexpr float kClearS = 1.2f;
// A comet does not fall: it flies on in a line, its birth adding 10 m/s ahead to the throw. So it is aimed at something
// solid, 0.8 to 2.4 s away.
constexpr float kCometAddCmPerS = 1000.f, kCometNearCm = 2000.f, kCometFarCm = 6000.f;
constexpr float kCometCm = 40.f;      // the ball swept for it: wider than the comet, so a thin gap is no way through
constexpr int   kSteadyTicks = 30;     // the view holds the aim this long before the throw: it may still be turning
constexpr float kGravityCm = 980.f;
constexpr int   kArcSteps = 12;
constexpr float kPastMineCm = 600.f;
constexpr float kStepOffCm = 500.f;
constexpr float kShoreOutCm = 120.f;   // the stand's distance outside a water volume's side
constexpr float kShoreInCm = 150.f;    // and the aim's inside it
constexpr float kBesideCm = 200.f;     // an impostor beside a body

enum class Step : uint8_t { Idle, Water, WalkStart, Walk, Take, Held, Aim, MineWait, MineWalk };

Step g_step = Step::Idle;
int  g_steady = 0;
Act  g_act = Act::ThrowFlare;
ue_wrap::CachedObjRef g_target;
std::shared_ptr<CD::BackgroundWalk> g_walk;
Vec  g_stand{}, g_aim{}, g_approach{};  // the direction the mine was walked onto from
void (*g_onAct)() = nullptr;
int  g_frozen = -1;     // the frozen water volumes the last search for a stand saw

// The calendar's row, as this drill found it.
bool g_calendarHeld = false;
std::string g_calendarPrior;

Kind KindOfAct(Act act) {
    switch (act) {
    case Act::ThrowLithium: return Kind::Lithium;
    case Act::ThrowComet:   return Kind::Comet;
    case Act::ThrowFlare:
    case Act::ThrowFloor:   return Kind::Flare;
    default:                return Kind::Mine;
    }
}

void* ClassOfKind(Kind kind) {
    const KindDef& d = Def(kind);
    if (void* c = OI::ClassByName(d.cls)) return c;
    return ue_wrap::asset_load::LoadObjectByPath(d.path);
}

// The hand's actor when it is of the kind's class.
void* Held(void* player, Kind kind) {
    E::MainPlayerGrabState gs{};
    if (!player || !E::ReadMainPlayerGrabState(player, gs)) return nullptr;
    void* const h = gs.holdingActor;
    return h && R::IsLive(h) && R::NameEquals(R::NameOf(R::ClassOf(h)), Def(kind).cls) ? h : nullptr;
}

float AngDiff(float a, float b) {
    float d = std::fmod(a - b, 360.f);
    if (d > 180.f) d -= 360.f;
    if (d < -180.f) d += 360.f;
    return std::fabs(d);
}

void* ObjectField(void* o, const wchar_t* name) {
    const int32_t off = o ? R::FindPropertyOffset(R::ClassOf(o), name) : -1;
    return off >= 0 ? *reinterpret_cast<void**>(static_cast<uint8_t*>(o) + off) : nullptr;
}

// The mine's trigger takes overlaps once the game has switched its collision on, a second after its begin play.
bool MineCollides(void* mine) {
    void* const cylinder = ObjectField(mine, L"Cylinder");
    void* const fn = cylinder ? R::FindDispatchFunctionCached(R::ClassOf(cylinder), L"GetCollisionEnabled") : nullptr;
    ue_wrap::ParamFrame f(fn);
    return fn && f.valid() && ue_wrap::Call(cylinder, f) && f.Get<uint8_t>(L"ReturnValue") != 0;
}

// The nearest checked stand beside an unfrozen water volume, and a point in that water in front of it. `frozen` comes
// in as the count of frozen volumes at the last search (-1 before the first) and goes out as the count now; the search
// runs again only when it changed.
bool WaterStand(void* me, Vec& stand, Vec& aim, int& frozen) {
    void* const cls = OI::ClassByName(L"waterVolume_C");
    Vec at{};
    if (!cls || !E::TryGetActorLocation(me, at)) {
        frozen = 0;
        return false;
    }
    std::vector<void*> volumes;
    OI::ForEachInstance(cls, [](void* p, void* obj, int32_t) {
        if (obj && R::IsLive(obj) && !R::NameStartsWith(R::NameOf(obj), L"Default__"))
            static_cast<std::vector<void*>*>(p)->push_back(obj);
    }, &volumes);
    struct Box { Vec o, x; };
    std::vector<Box> open;
    int stillFrozen = 0;
    for (void* v : volumes) {
        Box b{};
        if (!E::GetActorBounds(v, false, b.o, b.x) || b.x.X < 100.f || b.x.Y < 100.f) continue;
        bool isFrozen = false;
        if (ReadFlag(v, L"frozen", isFrozen) && isFrozen) ++stillFrozen;
        else open.push_back(b);
    }
    if (stillFrozen == frozen) return false;
    frozen = stillFrozen;
    float best = -1.f;
    for (const Box& b : open) {
        const Vec &o = b.o, &x = b.x;
        const float top = o.Z + x.Z;
        for (int side = 0; side < 4; ++side) {
            const float nx = side == 0 ? 1.f : side == 1 ? -1.f : 0.f;
            const float ny = side == 2 ? 1.f : side == 3 ? -1.f : 0.f;
            for (const float along : {0.f, -0.5f, 0.5f}) {
                const Vec edge{o.X + nx * x.X - ny * x.X * along, o.Y + ny * x.Y + nx * x.Y * along, top};
                const Vec want{edge.X + nx * kShoreOutCm, edge.Y + ny * kShoreOutCm, top};
                Vec out{};
                const char* why = "";
                if (!CD::CheckedStand(me, want, top, nullptr, &out, &why)) continue;
                const float d = Dist(at, out);
                if (best >= 0.f && d >= best) continue;
                best = d;
                stand = out;
                aim = {edge.X - nx * kShoreInCm, edge.Y - ny * kShoreInCm, top};
            }
        }
    }
    return best >= 0.f;
}

// The sky line of a flare's long throw: a direction whose arc is clear for its first kClearS.
bool LobAim(void* me, Vec& aim) {
    const Vec eye = E::GetCameraLocation(), f = E::GetActorForwardVector(me);
    const float flat = std::hypot(f.X, f.Y);
    if (flat < 0.001f) return false;
    const float up = kThrowCmPerS * kLobSin, ahead = kThrowCmPerS * kLobCos;
    for (int k = 0; k < 8; ++k) {
        const float a = static_cast<float>(k) * 0.78539816f;
        const float x = (f.X * std::cos(a) - f.Y * std::sin(a)) / flat;
        const float y = (f.Y * std::cos(a) + f.X * std::sin(a)) / flat;
        Vec from = eye;
        int step = 1;
        for (; step <= kArcSteps; ++step) {
            const float t = kClearS * static_cast<float>(step) / kArcSteps, d = ahead * t;
            const Vec to{eye.X + x * d, eye.Y + y * d, eye.Z + up * t - 0.5f * kGravityCm * t * t};
            ue_wrap::trace::Hit hit;
            if (!ue_wrap::trace::LineHitStatDyn(me, from, to, &hit)) return false;
            if (hit.blocked) break;
            from = to;
        }
        if (step <= kArcSteps) continue;
        aim = {eye.X + x * kLobCos * 1000.f, eye.Y + y * kLobCos * 1000.f, eye.Z + kLobSin * 1000.f};
        return true;
    }
    return false;
}

// A comet's line: the first direction, near level, that meets something between kCometNearCm and kCometFarCm.
bool CometAim(void* me, Vec& aim) {
    static constexpr uint8_t kSolid[] = {0, 1, 3};
    void* const held = Held(me, Kind::Comet);
    const Vec eye = E::GetCameraLocation();
    for (const float pitch : {0.f, 0.06f, -0.06f, 0.15f, -0.12f, 0.3f}) {
        for (int k = 0; k < 16; ++k) {
            const float a = static_cast<float>(k) * 0.39269908f, x = std::cos(a), y = std::sin(a);
            const float flat = kThrowCmPerS * std::cos(pitch) + kCometAddCmPerS, up = kThrowCmPerS * std::sin(pitch);
            const float t = kCometFarCm / std::hypot(flat, up);
            ue_wrap::trace::Hit hit;
            // Loose props too (type 3): a comet blasts on them.
            if (!ue_wrap::trace::SphereHitForObjects(me, eye, {eye.X + x * flat * t, eye.Y + y * flat * t, eye.Z + up * t},
                                                     kCometCm, kSolid, 3, &held, held ? 1 : 0, &hit))
                return false;
            if (!hit.blocked || Dist(eye, hit.point) < kCometNearCm) continue;
            aim = {eye.X + x * std::cos(pitch) * 1000.f, eye.Y + y * std::cos(pitch) * 1000.f,
                   eye.Z + std::sin(pitch) * 1000.f};
            return true;
        }
    }
    return false;
}

// What a throw is aimed at: the floor just ahead for the short one, a clear sky line for a flare, a far wall for a comet.
bool ThrowAim(void* me, Act act, Vec& aim) {
    if (act == Act::ThrowComet) return CometAim(me, aim);
    if (act != Act::ThrowFloor) return LobAim(me, aim);
    Vec dir{}, at{};
    if (!ClearDir(me, kWallAheadCm, dir) || !E::TryGetActorLocation(me, at)) return false;
    aim = {at.X + dir.X * kWallAheadCm, at.Y + dir.Y * kWallAheadCm, at.Z - E::GetActorCharacterHalfHeight(me)};
    return true;
}

}  // namespace

float Dist(const Vec& a, const Vec& b) {
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

bool ReadFlag(void* obj, const wchar_t* name, bool& out) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!obj || !R::FindBoolProperty(R::ClassOf(obj), name, off, mask)) return false;
    out = (static_cast<const uint8_t*>(obj)[off] & mask) != 0;
    return true;
}

bool RenderedLately(void* actor, bool& out) { return E::TryWasRecentlyRendered(actor, 5.f, out); }

// A written interval waits for the running cooldown to end; switching the tick off and on again drops the cooldown,
// so the next frame ticks and the new interval counts from there.
bool SetTickEvery(void* actor, float seconds) {
    void* const fn = actor ? R::FindDispatchFunctionCached(R::ClassOf(actor), L"SetActorTickInterval") : nullptr;
    ue_wrap::ParamFrame f(fn);
    if (!fn || !f.valid() || !f.Set<float>(L"TickInterval", seconds) || !ue_wrap::Call(actor, f)) return false;
    return E::SetActorTickEnabled(actor, false) && E::SetActorTickEnabled(actor, true);
}

void HoldTick(void* actor) {
    if (actor) E::SetActorTickEnabled(actor, false);
}

bool AimAt(const Vec& at) {
    void* const me = Me();
    if (!me) return false;
    const ue_wrap::FRotator want = CD::LookAt(E::GetCameraLocation(), at);
    E::SetControlRotation(E::GetController(me), want);
    const ue_wrap::FRotator got = E::GetCameraRotation();
    return AngDiff(got.Yaw, want.Yaw) < 5.f && AngDiff(got.Pitch, want.Pitch) < 5.f;
}

void AimSky() {
    void* const me = Me();
    if (!me) return;
    ue_wrap::FRotator up = E::GetCameraRotation();
    up.Pitch = 80.f;
    up.Roll = 0.f;
    E::SetControlRotation(E::GetController(me), up);
}

void* PuppetOf(uint8_t slot) {
    auto* const p = coop::players::Registry::Get().Puppet(slot);
    void* const a = p ? p->GetActor() : nullptr;
    return a && R::IsLive(a) ? a : nullptr;
}

bool ClearDir(void* body, float needCm, Vec& dir) {
    Vec at{};
    if (!body || !E::TryGetActorLocation(body, at)) return false;
    const Vec f = E::GetActorForwardVector(body);
    const float flat = std::hypot(f.X, f.Y);
    if (flat < 0.001f) return false;
    const float c0 = f.X / flat, s0 = f.Y / flat;
    float best = -1.f;
    for (int k = 0; k < 8; ++k) {
        const float a = static_cast<float>(k) * 0.78539816f;
        const Vec d{c0 * std::cos(a) - s0 * std::sin(a), s0 * std::cos(a) + c0 * std::sin(a), 0.f};
        ue_wrap::trace::Hit hit;
        const float probe = needCm + 100.f;
        if (!ue_wrap::trace::LineHitStatDyn(body, at, {at.X + d.X * probe, at.Y + d.Y * probe, at.Z}, &hit))
            return false;
        const float ahead = hit.blocked ? Dist(at, hit.point) - 100.f : needCm;
        if (ahead > best + 1.f) {
            best = ahead;
            dir = d;
        }
    }
    return best >= needCm;
}

void* LayThing(Kind kind, const Vec& at) {
    void* const cls = ClassOfKind(kind);
    void* const me = Me();
    if (!cls || !me) return nullptr;
    void* out = nullptr;
    const auto r = coop::dev::drill_props::DropOnFloor(me, cls, nullptr, at.X, at.Y, at.Z + 100.f, 400.f, 30.f, 10.f,
                                                       &out);
    return r == coop::dev::drill_props::Drop::Spawned ? out : nullptr;
}

void* LayAhead(void* body, Kind kind, float aheadCm, float roomCm) {
    Vec at{}, dir{};
    if (!body || !E::TryGetActorLocation(body, at) || !ClearDir(body, roomCm, dir)) return nullptr;
    return LayThing(kind, {at.X + dir.X * aheadCm, at.Y + dir.Y * aheadCm, at.Z});
}

void* LayImpostor(void* body) {
    Vec at{};
    if (!body || !E::TryGetActorLocation(body, at)) return nullptr;
    const Vec f = E::GetActorForwardVector(body);
    void* const imp = LayThing(Kind::Impostor, {at.X + f.X * kBesideCm, at.Y + f.Y * kBesideCm, at.Z});
    HoldTick(imp);
    return imp;
}

void CalendarForce() {
    namespace cfg = coop::config;
    const auto& row = coop::config_registry::rows::world_holidays;
    if (g_calendarHeld) return;
    g_calendarPrior = cfg::ResolveString(row);
    if (g_calendarPrior == "none") return;
    g_calendarHeld = cfg::SetForSession(row, "none") != cfg::SetResult::Refused;
    UE_LOGI("[SELF-END] world.holidays over '%s': %s", g_calendarPrior.c_str(),
            g_calendarHeld ? "forced to none, so a winter date thaws the water" : "the session layer refused none");
}

void CalendarRestore() {
    if (!g_calendarHeld) return;
    g_calendarHeld = false;
    const bool back = coop::config::SetForSession(coop::config_registry::rows::world_holidays,
                                                  g_calendarPrior.c_str()) != coop::config::SetResult::Refused;
    UE_LOGI("[SELF-END] world.holidays %s '%s'", back ? "put back to" : "could not be put back to",
            g_calendarPrior.c_str());
}

void StartAct(Act act, void* target, void (*onAct)()) {
    CancelAct();
    g_act = act;
    g_onAct = onAct;
    g_target.Set(target);
    g_frozen = -1;
    if (act == Act::WalkMine || act == Act::StandMine || act == Act::StepOff) g_step = Step::MineWait;
    else g_step = act == Act::ThrowLithium ? Step::Water : Step::Take;
}

void CancelAct() {
    if (g_walk) CD::CancelBackgroundWalk(*g_walk);
    g_walk.reset();
    g_step = Step::Idle;
}

void EmptyHand(Kind kind) {
    if (Def(kind).row && Held(Me(), kind)) coop::dev::drill_hand::TakeIntoHandNow(L"None", nullptr);
}

Why ActWaitsFor() {
    switch (g_step) {
    case Step::Water:    return g_frozen > 0 ? Why::Frozen : Why::NoStand;
    case Step::Walk:
    case Step::MineWalk: return Why::NoWalk;
    case Step::MineWait: return Why::NoThing;
    case Step::Aim:      return Why::NoAim;
    default:             return Why::NoHand;
    }
}

ActState TickAct(Why& why) {
    auto fail = [&why](Why w) {
        why = w;
        CancelAct();
        return ActState::Failed;
    };
    void* const me = Me();
    if (!me) return ActState::Working;
    const Kind kind = KindOfAct(g_act);
    switch (g_step) {
    case Step::Idle:
        return ActState::Done;
    case Step::Water: {
        if (WaterStand(me, g_stand, g_aim, g_frozen)) {
            g_step = Step::WalkStart;
            return ActState::Working;
        }
        if (g_frozen <= 0) return fail(Why::NoStand);
        return ActState::Working;  // the game thaws the water by its own loop once no holiday is set
    }
    case Step::WalkStart:
        g_walk = CD::StartBackgroundWalk(g_stand, 60.f, 90);
        g_step = Step::Walk;
        return ActState::Working;
    case Step::Walk: {
        const int state = g_walk->state.load();
        if (!state) return ActState::Working;
        g_walk.reset();
        if (state != 1) {  // no walk there: the game's own teleport onto the checked stand
            Vec now{};
            if (!coop::teleport_client::ApplyLocally({g_stand.X, g_stand.Y, g_stand.Z, 0.f, 0.f, 0.f}) ||
                !E::TryGetActorLocation(me, now) || std::hypot(now.X - g_stand.X, now.Y - g_stand.Y) > 150.f)
                return fail(Why::NoStand);
            UE_LOGI("[SELF-END] %s reached the water stand by the game's teleport", Peer());
        }
        g_step = Step::Take;
        return ActState::Working;
    }
    case Step::Take: {
        if (!ClassOfKind(kind)) return fail(Why::NoClass);
        if (!coop::dev::drill_hand::TakeIntoHandNow(Def(kind).row, Def(kind).cls)) return fail(Why::NoHand);
        g_step = Step::Held;
        return ActState::Working;
    }
    case Step::Held: {
        void* const held = Held(me, kind);
        if (!held) return ActState::Working;
        Exclude(held);
        if (g_act != Act::ThrowLithium && !ThrowAim(me, g_act, g_aim)) return fail(Why::NoRoom);
        g_steady = 0;
        g_step = Step::Aim;
        return ActState::Working;
    }
    case Step::Aim: {
        g_steady = AimAt(g_aim) ? g_steady + 1 : 0;
        if (g_steady < kSteadyTicks) return ActState::Working;
        if (g_onAct) g_onAct();
        if (!coop::dev::drive_drill_verbs::Throw(me)) return fail(Why::NoThrow);
        g_step = Step::Idle;
        return ActState::Done;
    }
    case Step::MineWait: {
        void* const mine = g_target.Get();
        if (!mine) return fail(Why::NoThing);
        Vec at{}, m{};
        if (!E::TryGetActorLocation(me, at) || !E::TryGetActorLocation(mine, m)) return ActState::Working;
        Vec end{};
        if (g_act == Act::StepOff) {
            end = {m.X + g_approach.X * kStepOffCm, m.Y + g_approach.Y * kStepOffCm, at.Z};
        } else {
            if (!MineCollides(mine)) return ActState::Working;
            const float len = std::hypot(m.X - at.X, m.Y - at.Y);
            if (len < 100.f) return fail(Why::NoRoom);
            g_approach = {(m.X - at.X) / len, (m.Y - at.Y) / len, 0.f};
            const float past = g_act == Act::WalkMine ? kPastMineCm : 0.f;
            end = {m.X + g_approach.X * past, m.Y + g_approach.Y * past, at.Z};
        }
        if (g_onAct) g_onAct();
        // The straight line: a NavMesh route could pass beside the mine, and the walk must cross it.
        g_walk = CD::StartBackgroundWalk(end, g_act == Act::StandMine ? 40.f : 80.f, 40, false, mine, true);
        g_step = Step::MineWalk;
        return ActState::Working;
    }
    case Step::MineWalk: {
        const int state = g_walk->state.load();
        if (!state) return ActState::Working;
        g_walk.reset();
        // The mine's end may be what stopped the walk: then the walk did its work.
        if (state != 1 && !ReadView().ended) return fail(Why::NoWalk);
        g_step = Step::Idle;
        return ActState::Done;
    }
    }
    return ActState::Working;
}

}  // namespace coop::dev::self_end_drill::detail
