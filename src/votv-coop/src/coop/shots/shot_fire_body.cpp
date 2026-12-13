// coop/shots/shot_fire_body.cpp -- see coop/shots/shot_fire_body.h.

#include "coop/shots/shot_fire_body.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/hit_target_creature.h"
#include "coop/element/element.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/hit_intent.h"
#include "coop/player/players_registry.h"
#include "coop/props/hit_target_prop.h"
#include "coop/shots/shot_counters.h"
#include "coop/shots/shot_cue.h"
#include "coop/shots/shot_effect.h"
#include "coop/shots/shot_hosted.h"
#include "coop/shots/shot_judge.h"
#include "coop/shots/shot_outbox.h"
#include "coop/shots/shot_registry.h"
#include "coop/shots/shot_rows.h"
#include "coop/shots/shot_show.h"
#include "coop/shots/shot_wire.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <string>

namespace coop::shots {
namespace {

namespace R  = ue_wrap::reflection;
namespace SG = ue_wrap::script_gate;
using ue_wrap::FRotator;
using ue_wrap::FVector;

// The twelve bodies: the base class's, which the pistol, the shotgun and the minigun run, the crossbow's own, the three
// launchers' and the seven hosted rows' (the fireball gun's among them). The rpg, the sticky launcher, the fireball gun, the kavotia gun, the Igetis gun
// and the doohickey each override the base's fire function without calling it; the witch car has no gun, its left mouse button spawns the
// rocket inline in its input event.
UE_FACT_FN(kRowFireGun,      "shots", L"prop_funGun_C",          L"fireBulletPrimary", Declared);
UE_FACT_FN(kRowFireCrossbow, "shots", L"prop_funGun_crossbow_C", L"fireBulletPrimary", Declared);
UE_FACT_FN(kRowFireRpg,      "shots", L"prop_funGun_rpg_C",      L"fireBulletPrimary", Declared);
UE_FACT_FN(kRowFireSticky,   "shots", L"prop_funGun_stickyLauncher_C", L"fireBulletPrimary", Declared);
UE_FACT_FN(kRowFireWitch,    "shots", L"car1_witch_C", L"InpActEvt_LeftMouseButton_K2Node_InputKeyEvent_0", Declared);
UE_FACT_FN(kRowFireFireball, "shots", L"prop_funGun_fireballgun_C", L"fireBulletPrimary", Declared);
// The hosted rows' bodies: three fun guns' own overrides of the fire, the sonic gun's left use and the evil Erie hold's hit.
UE_FACT_FN(kRowFireKavotia,  "shots", L"prop_funGun_kavotia_C",   L"fireBulletPrimary", Declared);
UE_FACT_FN(kRowFireIgetis,   "shots", L"prop_funGun_igetis_C",    L"fireBulletPrimary", Declared);
UE_FACT_FN(kRowFireDoohickey, "shots", L"prop_funGun_doohickey_C", L"fireBulletPrimary", Declared);
UE_FACT_FN(kRowSonicUse,     "shots", L"prop_sonicGun_C",         L"playerHandUse_LMB", Declared);
UE_FACT_FN(kRowEvilHit,      "shots", L"prop_erieHold_evil_C",    L"playerHitWith", Declared);
UE_FACT_FN(kRowPlungerThrow, "shots", L"prop_plunger_C",          L"playerHandUse_RMB", Declared);
// The effect rows' bodies: the left use of the inator the cookinator inherits (prop_inator_C owns it), the zero-g gun and the
// disintegrator. Each runs on a client as the game made it, and its effect is refused by what the call means (shot_effect.h).
UE_FACT_FN(kRowCookUse,      "shots", L"prop_inator_C",           L"playerHandUse_LMB", Declared);
UE_FACT_FN(kRowZeroGravityUse, "shots", L"prop_zerogun_C",        L"playerHandUse_LMB", Declared);
UE_FACT_FN(kRowDisintegrateUse, "shots", L"prop_arirDisint_C",    L"playerHandUse_LMB", Declared);

constexpr int kTagFire = 0x53484652;  // 'SHFR'

constexpr int kBodies = 15;

// One watched body, every per-body fact in one place (kDefs, below): its function row, the class name the log says, the row
// it fires for by id (0 where the gun's class names it: the base body is the pistol's, the shotgun's and the minigun's; a
// launcher's body is one row's, and a rapid rpg runs the rpg's body), and the pre and post of its instantiation.
struct BodyDef {
    const ue_wrap::facts::Function* row;
    const wchar_t*                  name;
    uint8_t                         rowId;
    SG::PreFn                       pre;
    SG::PostFn                      post;
};

// The row id of body `b`, defined with the table.
uint8_t RowIdOf(int b);

// The install runs off the pump every tick, so a watch that is refused is retried on a one-second throttle, at most 30
// tries, then said once; never a per-tick retry.
constexpr uint64_t kResolveRetryMs  = 1000;
constexpr int      kMaxResolveTries = 30;

struct Watch {
    bool registered = false;
    bool live       = false;
    bool gaveUp     = false;
    int  tries      = 0;
};
Watch    g_watch[kBodies];
uint64_t g_nextTryMs = 0;

std::atomic<coop::net::Session*> g_session{nullptr};

// The most distinct targets one shot can hit is its row's total of hits, one entry each.
constexpr size_t MaxEntries() {
    size_t most = 0;
    for (const Row& row : kRows)
        if (row.hitsPerShot > most) most = row.hitsPerShot;
    return most;
}
constexpr size_t kMaxEntries = MaxEntries();

// One watched body. `fn` is the body's UFunction as its PRE saw it, so the gate's scope can be asked about it; `gun` is
// the gun that ran the last body and `row` its row (null for a gun class no row names), found once per gun. `entries`
// are the hits the body's calls were claimed as, one per target.
struct Body {
    ue_wrap::CachedObjRef fn;
    ue_wrap::CachedObjRef gun;
    ue_wrap::CachedObjRef first;   // the first shot actor this body spawned: a launcher's origin is where it was made
    const Row*            row = nullptr;
    bool                  open = false;
    uint16_t              seq  = 0;
    bool                  viewRead = false;
    bool                  ask = false;     // a hosted row: the host will judge this body's shot, so it is cancelled or held and reported
    FVector               origin{};
    FVector               dir{};
    coop::net::ShotHitEntry entries[kMaxEntries] = {};
    uint8_t               nEntries = 0;
    uint8_t               nBorn    = 0;   // the shot actors this body spawned
    bool                  altBorn  = false;  // the first of them is the row's second class (the zeus bolt)
};
Body g_body[kBodies];

// The shot number of this peer's own shots: one counter, since a peer fires only its own guns. It skips 0, which the
// wire keeps for "no shot".
uint16_t g_lastSeq = 0;

// The bodies that began and never ended are the lane's shared count (shot_counters.h), the rest this module's own.
struct Counters {
    uint64_t bodies = 0, born = 0, unrowed = 0, claimed = 0, lost = 0;
};
Counters g_counters;

// The one-shot logs of a session.
bool g_orphanLogged = false;
bool g_unrowedLogged = false;
bool g_lostLogged = false;

// A session's first kSaidCap body lines and born lines are said, as the rest of the lane says its first lines; every one
// is counted (g_counters) for the totals line at the disconnect.
constexpr uint32_t kSaidCap = 20;
uint32_t           g_bodiesSaid = 0;
uint32_t           g_bornSaid   = 0;

// The registry's sticky bombs are looked at on every kRetireEveryTicks-th tick of a client.
constexpr uint32_t kRetireEveryTicks = 30;
uint32_t           g_retireTick      = 0;

// Developer red arm (config_registry_rows_dev_shots.inc): the fireball gun's fire body is not watched.
bool FireballBodyOff() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::shots_fireball_body_off);
    return s;
}

bool Running() {
    const coop::net::Session* s = g_session.load(std::memory_order_acquire);
    return s && s->running();
}

// Whether any peer is world-ready to be told of a shot: a client's host is, from its connect; a lone host has none.
bool AnyPeerReady() {
    const coop::net::Session* s = g_session.load(std::memory_order_acquire);
    return s && s->AnyWorldReadyPeer();
}

bool IsClient() {
    const coop::net::Session* s = g_session.load(std::memory_order_acquire);
    return s && s->role() == coop::net::Role::Client;
}

const char* RoleName() {
    const coop::net::Session* s = g_session.load(std::memory_order_acquire);
    return s && s->role() == coop::net::Role::Host ? "host" : "client";
}

uint16_t NextSeq() {
    ++g_lastSeq;
    if (g_lastSeq == 0) g_lastSeq = 1;
    return g_lastSeq;
}

// The row whose gun class `className` is, or any class below it; null for a gun no row names.
const Row* RowOfGunClass(const std::wstring& className) {
    for (const Row& row : kRows)
        if (!row.seat && coop::hand_item::ClassNameIsA(className, row.heldClass)) return &row;
    return nullptr;
}

// The unit forward of a rotation in degrees: (cos pitch cos yaw, cos pitch sin yaw, sin pitch).
FVector ForwardOf(const FRotator& rot) {
    constexpr float kDegToRad = 3.14159265358979f / 180.0f;
    const float p = rot.Pitch * kDegToRad;
    const float y = rot.Yaw * kDegToRad;
    return FVector{std::cos(p) * std::cos(y), std::cos(p) * std::sin(y), std::sin(p)};
}

// A place and a rotation become the shot's origin and aim; false when any part is not a number.
bool TakeView(const FVector& loc, const FRotator& rot, FVector& origin, FVector& dir) {
    const FVector fwd = ForwardOf(rot);
    if (!std::isfinite(loc.X) || !std::isfinite(loc.Y) || !std::isfinite(loc.Z) || !std::isfinite(fwd.X) ||
        !std::isfinite(fwd.Y) || !std::isfinite(fwd.Z))
        return false;
    origin = loc;
    dir    = fwd;
    return true;
}

// A reflected function of `obj` that answers (OutLocation, OutRotation): the gun's getView, the character's
// GetActorEyesViewPoint.
bool CallView(void* obj, const wchar_t* fnName, FVector& loc, FRotator& rot) {
    void* fn = R::FindDispatchFunctionCached(R::ClassOf(obj), fnName);
    if (!fn) return false;
    ue_wrap::ParamFrame f(fn);
    if (!f.valid() || f.ParamOffset(L"OutLocation") < 0 || f.ParamOffset(L"OutRotation") < 0) return false;
    if (!ue_wrap::Call(obj, f)) return false;
    loc = f.Get<FVector>(L"OutLocation");
    rot = f.Get<FRotator>(L"OutRotation");
    return true;
}

// The gun's muzzle: the scene component its Blueprint spawns the flash at, in the world.
R::InstanceOffset g_muzzleOff{L"muzzle"};
bool MuzzleView(void* gun, FVector& loc, FRotator& rot) {
    const int32_t off = g_muzzleOff.Of(gun);
    if (off < 0) return false;
    void* comp = *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(gun) + off);
    return comp && R::IsLive(comp) && ue_wrap::engine::TryGetComponentLocation(comp, loc) &&
           ue_wrap::engine::TryGetComponentWorldRotation(comp, rot);
}

// Where the gun aims, as the gun itself reads it: its own getView, a pure Blueprint function that returns the camera of
// the player holding it (the camera manager's transform). When that does not answer, the local character's eye view
// point, and then the gun's muzzle; a shot of a body that reads none of the three has no origin to report.
bool ReadView(void* gun, FVector& origin, FVector& dir) {
    FVector  loc{};
    FRotator rot{};
    if (CallView(gun, L"getView", loc, rot) && TakeView(loc, rot, origin, dir)) return true;
    void* me = coop::players::Registry::Get().Local();
    if (me && CallView(me, L"GetActorEyesViewPoint", loc, rot) && TakeView(loc, rot, origin, dir)) return true;
    return MuzzleView(gun, loc, rot) && TakeView(loc, rot, origin, dir);
}

// A launcher's shot starts where its first projectile was made, not where its aim is read from: the witch car has no gun to
// read the view of, and the character's eye view point is not where its rocket leaves. Read when the body ends, with its
// spawn finished (the unfinished actor has no root yet). False when the actor is gone or its place does not read.
bool TakeBornOrigin(Body& b) {
    void*   actor = b.first.Get();
    FVector loc{};
    if (!actor || !ue_wrap::engine::TryGetActorLocation(actor, loc)) return false;
    if (!std::isfinite(loc.X) || !std::isfinite(loc.Y) || !std::isfinite(loc.Z)) return false;
    b.origin = loc;
    return true;
}

// The body ends: a launcher's origin is its first projectile's place (a body that made none reports nothing, so its view
// stays), and a body that read no aim, or whose projectile's place did not read, has no origin to report.
void SettleOrigin(Body& b) {
    if (b.row->kind == Kind::Launcher && b.nBorn > 0 && b.viewRead) b.viewRead = TakeBornOrigin(b);
}

// A shot's end as the body knows it when it ends. A hitscan shot's is its first hit's point, else its trace's length from
// the origin; a spawn row's is a direction hint, the point 0.1 s of its speed along the aim.
FVector EndOf(const Body& b) {
    const Row& row = *b.row;
    if (row.kind == Kind::Hitscan && b.nEntries > 0)
        return FVector{b.entries[0].hitLoc[0], b.entries[0].hitLoc[1], b.entries[0].hitLoc[2]};
    // A hosted shot's end is a direction hint a metre along the aim: the host makes the shot from the origin and the aim.
    const float len = row.kind == Kind::Hitscan ? row.rangeCm : row.kind == Kind::Hosted ? 100.f : row.speedCmS * 0.1f;
    return FVector{b.origin.X + b.dir.X * len, b.origin.Y + b.dir.Y * len, b.origin.Z + b.dir.Z * len};
}

// The shot of the host's own body that ended, cued to the watchers with no judge: the host is the authority on its own gun.
// A launcher's body that spawned nothing (a press the game refused) fired nothing, and cues nothing.
void CueOwnShot(const Body& b, const FVector& end) {
    if (b.row->kind == Kind::Launcher && b.nBorn == 0) return;
    if (b.row->hosted == HostedMode::Dissolve && b.nBorn == 0) return;   // a press or a hit that fired nothing
    const float origin[3] = {b.origin.X, b.origin.Y, b.origin.Z};
    const float dir[3]    = {b.dir.X, b.dir.Y, b.dir.Z};
    const float to[3]     = {end.X, end.Y, end.Z};
    coop::shots::cue::SendOwn(*b.row, b.seq, b.altBorn, origin, dir, to);
}

// The shot of a client's body that ended: its report, with the first entries the wire's report carries and the rest as
// ShotHits behind it. A body that read no aim has no origin to report: its hits end unsent, and so does every later hit
// of its shot number. A launcher's damage is its blast, which its shot actor makes: a body that spawned none (a press the
// game refused) fired nothing, and reports nothing.
void SendShot(Body& b, const FVector& end) {
    const size_t n = b.nEntries;
    b.nEntries     = 0;
    if (b.row->kind == Kind::Launcher && b.nBorn == 0) return;
    if (b.row->hosted == HostedMode::Dissolve && b.nBorn == 0) return;
    if (b.row->kind == Kind::Hosted && !b.ask) return;   // the body ran as the game made it: nothing is asked of the host
    if (!b.viewRead) {
        coop::shots::outbox::Abandon(b.seq, b.entries, n);
        return;
    }
    coop::net::ShotReportPayload p{};
    p.row     = b.row->id;
    p.shotSeq = b.seq;
    p.origin[0] = b.origin.X;
    p.origin[1] = b.origin.Y;
    p.origin[2] = b.origin.Z;
    p.dir[0]    = b.dir.X;
    p.dir[1]    = b.dir.Y;
    p.dir[2]    = b.dir.Z;
    p.end[0]    = end.X;
    p.end[1]    = end.Y;
    p.end[2]    = end.Z;
    const size_t inReport = n < coop::net::kShotReportMaxHits ? n : coop::net::kShotReportMaxHits;
    p.nHits               = static_cast<uint8_t>(inReport);
    for (size_t i = 0; i < inReport; ++i) p.hits[i] = b.entries[i];
    coop::shots::outbox::QueueReport(*b.row, p);
    if (n > inReport) coop::shots::outbox::QueueHits(b.seq, b.entries + inReport, n - inReport);
}

// A body that began and never ended: counted, said once a session, closed; what it collected is sent, since its hits
// were claimed and the creature's copy of them cancelled.
void CloseOrphan(Body& b) {
    b.open = false;
    ++coop::shots::detail::MutCounters().orphaned;
    if (b.row && b.row->hosted == HostedMode::Effect) effect::Close(b.fn.Get());   // its report, if any, went at its start
    else if (IsClient() && b.row) {
        SettleOrigin(b);
        SendShot(b, b.viewRead ? EndOf(b) : FVector{});
        coop::shots::outbox::BodyClosed(b.seq);
    }
    b.nEntries = 0;
    if (g_orphanLogged) return;
    g_orphanLogged = true;
    UE_LOGW("shots: a fire body ended without its post seq=%u row=%u", static_cast<unsigned>(b.seq),
            b.row ? static_cast<unsigned>(b.row->id) : 0u);
}

// A dissolved shot leaves from where its item stands (the Erie hold's drag-off, a thrown item's projectile), along the aim.
bool ItemView(void* item, FVector& origin, FVector& dir) {
    FVector loc{};
    if (!ReadView(item, origin, dir) || !ue_wrap::engine::TryGetActorLocation(item, loc)) return false;
    if (!std::isfinite(loc.X) || !std::isfinite(loc.Y) || !std::isfinite(loc.Z)) return false;
    origin = loc;
    return true;
}

// A client's hosted shot of a cancelled body: the body never runs here, so it closes at its PRE and its report goes now;
// the host makes the shot (coop/shots/shot_hosted.h). The gun's own ammo, reload, sound and flash are its ubergraph's,
// around the cancelled override, and stay the shooter's.
SG::Verdict CancelHosted(Body& b) {
    b.open = false;
    ++g_counters.bodies;
    ++coop::shots::detail::MutCounters().hostedCancelled;
    if (g_bodiesSaid < kSaidCap) {
        ++g_bodiesSaid;
        UE_LOGI("shots: body seq=%u row=%u role=client cancelled (the host makes the shot)", static_cast<unsigned>(b.seq),
                static_cast<unsigned>(b.row->id));
    }
    // The beam the cancelled body would have drawn here, the shooter's own (Ghezra/Multivoid issue 78).
    if (b.viewRead) coop::shots::show::OwnBeam(*b.row, b.gun.Get(), b.origin, b.dir);
    SendShot(b, b.viewRead ? EndOf(b) : FVector{});
    return SG::Verdict::Cancel;
}

template <int B>
SG::Verdict OnFirePre(const SG::Call& call) {
    static_assert(B >= 0 && B < kBodies, "a body's instantiation is a place of the per-body arrays");
    Body& b = g_body[B];
    if (!b.fn.Is(call.function)) b.fn.Set(call.function);
    if (!Running() || !call.object) return SG::Verdict::Run;
    if (b.open) CloseOrphan(b);
    if (!b.gun.Is(call.object)) {
        b.gun.Set(call.object);
        b.row = RowIdOf(B) != 0 ? FindRow(RowIdOf(B)) : RowOfGunClass(R::ClassNameOf(call.object));
    }
    if (!b.row) {
        ++g_counters.unrowed;
        if (!g_unrowedLogged) {
            g_unrowedLogged = true;
            UE_LOGI("shots: a fire body of a gun no row names class=%ls", R::ClassNameOf(call.object).c_str());
        }
        return SG::Verdict::Run;
    }
    b.seq       = NextSeq();
    b.open      = true;
    b.nEntries  = 0;
    b.nBorn     = 0;
    b.altBorn   = false;
    b.first.Reset();
    // A shot is told to a peer or to the host; with none world-ready it is told to no one, so its view is not read.
    // A dissolved shot of an item that is no gun is made where the item stands, facing its way: the Erie hold's drag-off at its
    // transform. A gun's is made where its own Blueprint makes it, at its view: the fireball at the camera.
    const bool fromItem = b.row->hosted == HostedMode::Dissolve && !b.row->heldIsGun;
    b.viewRead  = AnyPeerReady() && (fromItem ? ItemView(call.object, b.origin, b.dir) : ReadView(call.object, b.origin, b.dir));
    if (IsClient() && b.row->kind == Kind::Launcher) coop::shots::outbox::BodyOpened(b.seq);
    // A hosted row's shot is the host's only when the host will judge it AND a report will be sent (the view read): that one
    // decision cancels a cancel body, holds a dissolve body's actor and cuts a reach body's overlap. Otherwise the body runs as
    // the game made it and reports nothing: the shot plays locally and is not lost, and no judged copy is made beside it.
    b.ask = b.row->kind == Kind::Hosted && IsClient() && hosted::HostWillJudge() && b.viewRead &&
            (b.row->hosted != HostedMode::Effect || effect::Ready());
    if (b.ask && b.row->hosted == HostedMode::Cancel) {
        if (!hosted::CancelOff()) return CancelHosted(b);
        ++coop::shots::detail::MutCounters().hostedOwnRan;   // the red: the body runs here
    }
    // An effect row's effect is refused by what the call means while its body runs (the window closes at the body's post). A client
    // in a session never runs a world-changing effect itself: with the hook that refuses it not live the use is CANCELLED here, sound
    // and all; when the host cannot be asked the body runs and its effect is refused all the same, counted as held with its reason.
    // Only with no session does the body run as the game made it (the Running test above).
    if (b.row->hosted == HostedMode::Effect && IsClient()) {
        if (!effect::CanRefuse(*b.row)) {
            b.open = false;
            ++g_counters.bodies;
            effect::NoteCancelled(*b.row);
            return SG::Verdict::Cancel;
        }
        if (b.ask) SendShot(b, EndOf(b));
        effect::Open(*b.row, call.function, b.ask ? nullptr : effect::HeldWhy(hosted::HostWillJudge(), b.viewRead));
    }
    // The host's own item fires natively: nothing of it is refused, and its look is told to the near watchers at its post.
    if (b.row->hosted == HostedMode::Effect && !IsClient()) effect::OpenHost(*b.row, call.function);
    return SG::Verdict::Run;
}

template <int B>
void OnFirePost(const SG::Call& call) {
    static_assert(B >= 0 && B < kBodies, "a body's instantiation is a place of the per-body arrays");
    Body& b = g_body[B];
    if (!b.open) return;
    b.open = false;
    ++g_counters.bodies;
    // An effect row's report, if any, went at the body's start: its window closes and nothing more is sent.
    if (b.row->hosted == HostedMode::Effect && IsClient()) {
        effect::Close(call.function);
        return;
    }
    // The host's own effect row: the look of the add its body made is told to the near watchers (MTA relays a shot by its source,
    // whoever it is). The body then goes on to its cue as any hosted row's own shot does.
    if (b.row->hosted == HostedMode::Effect) {
        // With no peer ready there is nobody to tell: the window just closes.
        const float origin[3] = {b.origin.X, b.origin.Y, b.origin.Z};
        if (!AnyPeerReady()) effect::Close(call.function);
        else effect::CloseHost(call.function, coop::players::Registry::Get().LocalPeerId(), b.seq, b.viewRead ? origin : nullptr);
    }
    // A dissolve row's local actor is finished now: it is hidden and its tick off before the engine ticks it.
    if (IsClient() && b.row->hosted == HostedMode::Dissolve && b.nBorn > 0) hosted::PrepareHeld(b.seq);
    const bool say = g_bodiesSaid < kSaidCap;
    if (say) ++g_bodiesSaid;
    SettleOrigin(b);
    if (!b.viewRead) {
        if (say)
            UE_LOGI("shots: body seq=%u row=%u role=%s origin=unread end=unread hits=%u", static_cast<unsigned>(b.seq),
                    static_cast<unsigned>(b.row->id), RoleName(), static_cast<unsigned>(b.nEntries));
        if (IsClient()) {
            SendShot(b, FVector{});
            coop::shots::outbox::BodyClosed(b.seq);
        }
        return;
    }
    const FVector end = EndOf(b);
    if (say)
        UE_LOGI("shots: body seq=%u row=%u role=%s origin=(%.0f,%.0f,%.0f) end=(%.0f,%.0f,%.0f) hits=%u",
                static_cast<unsigned>(b.seq), static_cast<unsigned>(b.row->id), RoleName(), b.origin.X, b.origin.Y,
                b.origin.Z, end.X, end.Y, end.Z, static_cast<unsigned>(b.nEntries));
    if (IsClient()) {
        SendShot(b, end);
        coop::shots::outbox::BodyClosed(b.seq);
    } else {
        CueOwnShot(b, end);
    }
}

// ---- the claim -------------------------------------------------------------------------------------------------------

// The open body whose own gun is `gun`, while the gate says its function runs.
Body* BodyOfGun(void* gun) {
    for (Body& b : g_body) {
        if (!b.open || !b.row || !b.gun.Is(gun)) continue;
        void* fn = b.fn.Get();
        if (fn && SG::IsBodyActive(fn)) return &b;
    }
    return nullptr;
}

coop::net::ShotHitEntry EntryOf(uint32_t eid, const coop::hit_intent::Swing& swing, bool byProp) {
    coop::net::ShotHitEntry e{};
    e.targetEid = eid;
    e.propSeq   = byProp ? swing.seq : uint16_t{0};
    e.count     = 1;
    e.damage    = swing.damage;
    e.hitLoc[0] = swing.hitLoc.X;
    e.hitLoc[1] = swing.hitLoc.Y;
    e.hitLoc[2] = swing.hitLoc.Z;
    e.impact[0] = swing.impact.X;
    e.impact[1] = swing.impact.Y;
    e.impact[2] = swing.impact.Z;
    return e;
}

// One hit into the body's entries: the target's entry counts it, sums its damage and impulse and keeps the last swing a
// prop minted, since each mint replaces the record; a new target takes an entry, and past the table the hit is lost,
// its swing ended.
void Aggregate(Body& b, const coop::net::ShotHitEntry& hit, void* actor) {
    for (uint8_t i = 0; i < b.nEntries; ++i) {
        coop::net::ShotHitEntry& e = b.entries[i];
        if (e.targetEid != hit.targetEid) continue;
        if (e.count < UINT8_MAX) ++e.count;
        e.damage += hit.damage;
        for (int k = 0; k < 3; ++k) e.impact[k] += hit.impact[k];
        if (hit.propSeq != 0) e.propSeq = hit.propSeq;
        return;
    }
    if (b.nEntries < kMaxEntries) {
        b.entries[b.nEntries++] = hit;
        return;
    }
    ++g_counters.lost;
    if (hit.propSeq != 0 && actor) coop::hit_target_prop::NoteUnsent(actor);
    if (g_lostLogged) return;
    g_lostLogged = true;
    UE_LOGW("shots: a hit of shot %u was lost: its row's entries are full", static_cast<unsigned>(b.seq));
}

// The addDamage calls of a shot, for hit_intent's watch: a call the open body's own gun makes inside it (the gun's
// frame is the call's caller), or a call a registered shot actor makes (a bolt's tick). The verdict is the hit lane's
// claims' own: Cancel for a creature, whose damage is the host's, Run for a prop, whose copy takes the shove. A call that
// no target claims still belongs to the shot: it runs, and no melee intent is made of it.
bool RouteShotCall(const SG::Call& c, SG::Verdict& verdict) {
    if (!c.callerObject) return false;
    Body* body = BodyOfGun(c.callerObject);
    registry::Info info{};
    if (!body && !registry::Find(c.callerObject, info)) return false;

    coop::hit_intent::Swing swing;
    bool                    byProp = false;
    uint32_t eid = coop::hit_target_creature::ClientClaim(c, swing);
    if (eid == coop::element::kInvalidId) {
        eid    = coop::hit_target_prop::ClientClaim(c, swing);
        byProp = true;
    }
    verdict = SG::Verdict::Run;
    if (eid == coop::element::kInvalidId) return true;
    if (eid == coop::hit_intent::kClaimedUnsent) {
        verdict = SG::Verdict::Cancel;
        return true;
    }
    verdict = byProp ? SG::Verdict::Run : SG::Verdict::Cancel;
    ++g_counters.claimed;
    const coop::net::ShotHitEntry hit = EntryOf(eid, swing, byProp);
    if (body)
        Aggregate(*body, hit, c.object);
    else
        coop::shots::outbox::QueueHits(info.seq, &hit, 1);
    return true;
}

// The twelve bodies, one row each: the count is asserted against kBodies, which sizes every per-body array, so a body added
// here and not there (or the reverse) does not build.
constexpr BodyDef kDefs[] = {
    {&kRowFireGun,      L"prop_funGun_C",                0, &OnFirePre<0>, &OnFirePost<0>},
    {&kRowFireCrossbow, L"prop_funGun_crossbow_C",       0, &OnFirePre<1>, &OnFirePost<1>},
    {&kRowFireRpg,      L"prop_funGun_rpg_C",            5, &OnFirePre<2>, &OnFirePost<2>},
    {&kRowFireSticky,   L"prop_funGun_stickyLauncher_C", 6, &OnFirePre<3>, &OnFirePost<3>},
    {&kRowFireWitch,    L"car1_witch_C",                 7, &OnFirePre<4>, &OnFirePost<4>},
    {&kRowFireFireball, L"prop_funGun_fireballgun_C",    8, &OnFirePre<5>, &OnFirePost<5>},
    {&kRowFireKavotia,  L"prop_funGun_kavotia_C",        9, &OnFirePre<6>, &OnFirePost<6>},
    {&kRowFireIgetis,   L"prop_funGun_igetis_C",        10, &OnFirePre<7>, &OnFirePost<7>},
    {&kRowFireDoohickey, L"prop_funGun_doohickey_C",    11, &OnFirePre<8>, &OnFirePost<8>},
    {&kRowSonicUse,     L"prop_sonicGun_C",             12, &OnFirePre<9>, &OnFirePost<9>},
    {&kRowEvilHit,      L"prop_erieHold_evil_C",        13, &OnFirePre<10>, &OnFirePost<10>},
    {&kRowPlungerThrow, L"prop_plunger_C",              15, &OnFirePre<11>, &OnFirePost<11>},
    // The inator's body is every inator's: the row is the class's (the cookinator's), and another inator has none.
    {&kRowCookUse,      L"prop_inator_C",                0, &OnFirePre<12>, &OnFirePost<12>},
    {&kRowZeroGravityUse, L"prop_zerogun_C",            17, &OnFirePre<13>, &OnFirePost<13>},
    {&kRowDisintegrateUse, L"prop_arirDisint_C",        18, &OnFirePre<14>, &OnFirePost<14>},
};
static_assert(sizeof(kDefs) / sizeof(kDefs[0]) == kBodies, "every watched body has one row of kDefs");

uint8_t RowIdOf(int b) { return kDefs[b].rowId; }

bool AllSettled() {
    for (const Watch& w : g_watch)
        if (!w.live && !w.gaveUp) return false;
    return true;
}

bool AnyOpen() {
    for (const Body& b : g_body)
        if (b.open) return true;
    return false;
}

void ForgetBodies() {
    for (Body& b : g_body) {
        b.open     = false;
        b.nEntries = 0;
        b.gun.Reset();
        b.first.Reset();
        b.row = nullptr;
    }
}

// A sticky bomb whose actor died with no blast ask is told to the host, which stops counting its shot among the open ones.
// The registry is read on every thirtieth tick, and only while it holds a sticky bomb or one's death waits: nothing is
// done when none was ever fired, and on a host, whose bombs the host judges itself, nothing is sent.
void SendRetired() {
    if (!IsClient() || !registry::WatchingStickies()) return;
    if (++g_retireTick < kRetireEveryTicks) return;
    g_retireTick = 0;
    uint16_t seqs[registry::kCap];
    const size_t n = registry::TakeRetired(seqs, registry::kCap);
    for (size_t i = 0; i < n; ++i) outbox::QueueRetire(seqs[i]);
}

}  // namespace

void Install(coop::net::Session* s) {
    g_session.store(s, std::memory_order_release);
    judge::Install(s);
    cue::Install(s);
    outbox::Install(s);
    hosted::Install(s);
    effect::Install(s);
    coop::hit_intent::SetShotRouter(&RouteShotCall);
    if (AllSettled()) return;
    const uint64_t now = coop::net::NowMs();
    if (now < g_nextTryMs) return;
    g_nextTryMs = now + kResolveRetryMs;
    bool anyRegistered = false;
    for (int i = 0; i < kBodies; ++i) {
        Watch& w = g_watch[i];
        if (w.live || w.gaveUp) continue;
        if (kDefs[i].row == &kRowFireFireball && FireballBodyOff()) {
            w.gaveUp = true;   // the red: the fireball gun's body is not watched
            continue;
        }
        if (!w.registered) {
            if (SG::WatchName(*kDefs[i].row, kTagFire, kDefs[i].pre, kDefs[i].post)) {
                w.registered = true;
            } else if (++w.tries >= kMaxResolveTries) {
                w.gaveUp = true;
                UE_LOGE("shots: fire watch %ls gave up: the script gate refused it %d times", kDefs[i].name,
                        kMaxResolveTries);
            }
        }
        anyRegistered = anyRegistered || w.registered;
    }
    // WatchName returns at registration; the watch intercepts only once its name resolved.
    if (!anyRegistered) return;
    SG::ResolvePendingNames();
    for (int i = 0; i < kBodies; ++i) {
        Watch& w = g_watch[i];
        if (!w.registered || w.live || w.gaveUp) continue;
        if (SG::NameWatchLive(*kDefs[i].row, kTagFire)) {
            w.live = true;
            UE_LOGI("shots: fire watch %ls live", kDefs[i].name);
        } else if (SG::NameWatchSettled(*kDefs[i].row, kTagFire)) {
            w.gaveUp = true;
            UE_LOGE("shots: fire watch %ls gave up: it settled dead in the script gate", kDefs[i].name);
        }
    }
}

// A body still open while the gate's scope of its function is gone lost its post: the tick runs from the pump, outside
// the body. A tick that did run inside the body leaves it open.
void Tick() {
    FlushRefusals();
    if (AnyOpen()) {
        for (Body& b : g_body) {
            if (!b.open) continue;
            void* fn = b.fn.Get();
            if (!fn || !SG::IsBodyActive(fn)) CloseOrphan(b);
        }
    }
    SendRetired();
    hosted::TickHeld();
    effect::Tick();
    // A client lets go what the hand announce held; the host serves its senders' queues. Each is idle on the other role.
    outbox::Tick();
    judge::Tick();
    // The watchers' side: the host's own rockets still unspent, and the show copies this peer holds.
    cue::Tick();
    show::Tick();
}

bool OnBirth(void* sourceObject, void* born) {
    if (!born || !AnyOpen()) return false;
    void* cls = R::ClassOf(born);
    if (!IsShotActorClass(cls)) return false;
    for (Body& b : g_body) {
        if (!b.open || !b.row) continue;
        void* fn = b.fn.Get();
        if (!fn || !SG::IsBodyActive(fn) || !ShotClassMatches(*b.row, cls)) continue;
        // A hosted shot is the host's to make: a client's own birth is held for the confirm (a dissolve row) or counted as
        // one this client made (a cancel row whose cancel the red turned off, or a body that asked nothing of the host); the
        // host's own is its world's, held by no registry.
        if (b.row->kind == Kind::Hosted) {
            if (b.nBorn < UINT8_MAX) ++b.nBorn;
            if (!IsClient()) return false;
            if (b.row->hosted == HostedMode::Dissolve && b.ask && !hosted::DissolveOff()) {
                // The red: dissolved at its birth, before any cue.
                if (hosted::DissolveEarly()) {
                    ++coop::shots::detail::MutCounters().hostedDissolvedEarly;
                    return true;
                }
                // The body waits, hidden, for the host's confirm (hosted::Confirm), or its row's lifetime bound.
                hosted::HoldLocal(b.seq, born, b.row->maxLifeMs);
                return false;
            }
            ++coop::shots::detail::MutCounters().hostedOwnMade;
            return false;
        }
        const uint8_t slot = coop::players::Registry::Get().LocalPeerId();
        registry::Add(born, registry::Info{slot, b.seq, b.row->id});
        ++g_counters.born;
        if (b.nBorn == 0) {
            b.first.Set(born);
            b.altBorn = ShotClassIsAlt(*b.row, cls);
        }
        if (b.nBorn < UINT8_MAX) ++b.nBorn;
        if (g_bornSaid < kSaidCap) {
            ++g_bornSaid;
            UE_LOGI("shots: born class=%ls seq=%u row=%u slot=%u src=%ls held=%zu", R::ClassNameOf(born).c_str(),
                    static_cast<unsigned>(b.seq), static_cast<unsigned>(b.row->id), static_cast<unsigned>(slot),
                    sourceObject ? R::ClassNameOf(sourceObject).c_str() : L"?", registry::Size());
        }
        return false;
    }
    return false;
}

bool HostedReachBodyActive() {
    for (const Body& b : g_body) {
        if (!b.open || !b.row || b.row->hosted != HostedMode::Reach || !b.ask) continue;
        void* fn = b.fn.Get();
        if (fn && SG::IsBodyActive(fn)) return true;
    }
    return false;
}

uint16_t LastSeq() { return g_lastSeq; }

uint16_t SeqOf(void* actor) {
    registry::Info info{};
    return registry::Find(actor, info) ? info.seq : uint16_t{0};
}

void OnWorldChange() {
    hosted::Forget();
    registry::Clear();
    ForgetBodies();
    outbox::OnWorldChange();
    judge::OnWorldChange();
    cue::OnWorldChange();
    effect::OnDisconnect();
    show::OnWorldChange();
}

void OnDisconnect() {
    const uint64_t orphaned = coop::shots::detail::MutCounters().orphaned;
    if (g_counters.bodies || orphaned || g_counters.born || g_counters.unrowed || g_counters.claimed || g_counters.lost)
        UE_LOGI("shots: session end bodies=%llu orphaned=%llu born=%llu unrowed=%llu claimed=%llu lost=%llu",
                static_cast<unsigned long long>(g_counters.bodies), static_cast<unsigned long long>(orphaned),
                static_cast<unsigned long long>(g_counters.born),
                static_cast<unsigned long long>(g_counters.unrowed),
                static_cast<unsigned long long>(g_counters.claimed),
                static_cast<unsigned long long>(g_counters.lost));
    hosted::Forget();
    registry::Clear();
    ForgetBodies();
    outbox::OnDisconnect();
    judge::OnDisconnect();
    cue::OnDisconnect();
    effect::OnDisconnect();
    show::OnDisconnect();
    ResetWire();
    coop::shots::detail::ResetCounters();
    g_counters      = Counters{};
    g_lastSeq       = 0;
    g_bornSaid      = 0;
    g_orphanLogged  = false;
    g_unrowedLogged = false;
    g_lostLogged    = false;
    g_bodiesSaid    = 0;
    g_retireTick    = 0;
}

}  // namespace coop::shots
