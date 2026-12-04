// coop/shots/shot_show.cpp -- see coop/shots/shot_show.h.

#include "coop/shots/shot_show.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"
#include "coop/props/prop_echo_suppress.h"
#include "coop/shots/shot_counters.h"
#include "coop/shots/shot_rows.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/sdk_profile_names.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/facts/function_row.h"

#include <cmath>
#include <cstdint>
#include <cstring>

namespace coop::shots::show {
namespace {

namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace SG = ue_wrap::script_gate;
using ue_wrap::FRotator;
using ue_wrap::FVector;

// The kinematic red's evidence: a show copy whose own Blueprint ticks. The watches are made only while that red is on.
UE_FACT_FN(kRowRocketTick, "shots", L"prop_rocket_C",  L"ReceiveTick", Declared);
UE_FACT_FN(kRowBoltTick,   "shots", L"crossbowBolt_C", L"ReceiveTick", Declared);
constexpr int kTagTick = 0x53485453;  // 'SHTS'

// At most this many copies are held; past it the oldest is destroyed.
constexpr size_t kCopyCap = 64;

// The first lines of a session of each kind are said; every one is counted (shot_counters.h).
constexpr uint32_t kSaidCap = 20;
uint32_t           g_spawnSaid = 0;
uint32_t           g_endSaid   = 0;
uint32_t           g_cosSaid   = 0;
uint32_t           g_tickSaid  = 0;
uint32_t           g_noSndSaid = 0;
uint32_t           g_unsafeSaid = 0;
uint32_t           g_noClassSaid = 0;
bool               g_audiosetSaid = false;

// Per row and its class's alt bit: this world has no such class to show a shot with (said at most kSaidCap times).
bool g_noClass[kRowCount][2] = {};

// The audio set's header is read off the mirror raw, so it is trusted only within this: the game's own sets hold a handful.
constexpr int32_t kAudioSetMax = 64;

// A bolt that struck geometry stays where it struck this long, then ends.
constexpr uint64_t kBoltStickMs = 2000;

// A copy's world trace is made at most this far apart: 15 a second a copy, 67 ms. Its move is made every tick.
constexpr uint64_t kTraceEveryMs = 67;

// What stops a copy's move: {WorldStatic, WorldDynamic} as EObjectTypeQuery values, the set the tree's line of sight uses
// (ue_wrap/core/trace.h). Pawns are not in it, so a creature or a player does not stop a copy.
constexpr uint8_t kBlockTypes[2] = {0, 1};

// The engine's default gravity: the bolt falls this way on a watcher. The game's own per-tick lift on a bolt (an
// AddForce of 500 on its sphere) is not modelled; the copy is for show.
constexpr float kBoltGravityCmS2 = 980.0f;

constexpr float kRadToDeg = 57.2957795f;

// Developer red arm (config_registry_rows_dev_shots.inc): the copy keeps its tick, physics and collision and is not moved.
bool KinematicOff() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::shots_show_kinematic_off);
    return s;
}

struct Copy {
    ue_wrap::CachedObjRef actor;
    uint8_t               slot     = 0;
    uint16_t              seq      = 0;
    const Row*            row      = nullptr;
    uint64_t              bornMs   = 0;
    float                 origin[3] = {};
    float                 dir[3]    = {};
    float                 traced[3] = {};     // where the last trace ended: the start of the next one
    uint64_t              tracedMs  = 0;      // when it was made
    bool                  stuck     = false;  // a bolt that struck geometry and waits to end
    uint64_t              stuckMs   = 0;
};
Copy   g_copies[kCopyCap];
size_t g_n = 0;

// The newest spawning cue of each slot, by serial arithmetic (RFC 1982): the first of a slot always passes.
struct LastCue {
    bool     have = false;
    uint16_t seq  = 0;
};
coop::roster_ledger::PerSlotState<LastCue> g_last;

// A name a copy's end is said under.
const char* const kWhySpent   = "spent";
const char* const kWhyLife    = "life";
const char* const kWhyEvicted = "evicted";
const char* const kWhyGone    = "gone";
const char* const kWhyEnd     = "session end";
const char* const kWhyImpact  = "impact";
const char* const kWhyTrace   = "trace unreadable";

void NoteEnded(const Copy& c, const char* why) {
    detail::MutCounters().lastEndWhy = why;
    ++detail::MutCounters().showsEnded;
    if (g_endSaid >= kSaidCap) return;
    ++g_endSaid;
    UE_LOGI("shots: show ended shooter=%u seq=%u why=%s", static_cast<unsigned>(c.slot), static_cast<unsigned>(c.seq), why);
}

// Copy `i` leaves. Its actor is destroyed unless it is already gone; the destroy is marked as ours, so the prop lane's
// destroy seam takes it for no world prop's death.
void End(size_t i, const char* why) {
    Copy& c = g_copies[i];
    if (void* actor = c.actor.Get()) {
        coop::prop_echo_suppress::MarkIncomingDestroy(actor);
        E::DestroyActor(actor);
    }
    NoteEnded(c, why);
    for (size_t j = i + 1; j < g_n; ++j) g_copies[j - 1] = g_copies[j];
    g_copies[--g_n] = Copy{};
}

// ---- the copy of a shot actor -----------------------------------------------------------------------------------------

FRotator FacingOf(const float dir[3]) {
    FRotator rot{};
    rot.Pitch = std::asin(dir[2] > 1.f ? 1.f : (dir[2] < -1.f ? -1.f : dir[2])) * kRadToDeg;
    rot.Yaw   = std::atan2(dir[1], dir[0]) * kRadToDeg;
    return rot;
}

// The class is the row's own, from this peer's own table, so a cue names no class: its alt bit picks the row's second one.
// A copy is a cue that cannot wait for a load budget (it is never replayed), so the class is loaded outside it.
void* ClassOfRow(const wchar_t* name) {
    namespace CR = ue_wrap::class_resolve;
    if (!name) return nullptr;
    const CR::Resolved found = CR::ResolveClass(name, CR::AnyFamily(), CR::Load::Immediate);
    return found.state == CR::ClassState::Found ? found.cls : nullptr;
}

// The copy's own tick, physics and collision off: the one layer that removes every world write of the rocket and the bolt.
// The step that did not take, or null when all three did and the tick reads off. A copy that is not off is not shown.
const char* TurnOff(void* actor) {
    if (!E::SetActorTickEnabled(actor, false)) return "tick";
    if (!E::SetActorSimulatePhysics(actor, false)) return "physics";
    if (!E::SetActorEnableCollision(actor, false)) return "collision";
    if (E::IsActorTickEnabled(actor)) return "tick still on";
    return nullptr;
}

bool SpawnCopy(const coop::net::ShotCuePayload& p, const Row& row) {
    const bool     alt  = (p.flags & coop::net::kShotCueAlt) != 0;
    const wchar_t* name = alt ? row.shotClassAlt : row.shotClass;
    // A class this world has no place for is looked for once: every later cue of the row is refused at the latch.
    bool& noClass = g_noClass[RowIndex(row)][alt ? 1 : 0];
    if (noClass) return false;
    void* cls = ClassOfRow(name);
    if (!cls) {
        noClass = true;
        if (g_noClassSaid < kSaidCap) {
            ++g_noClassSaid;
            UE_LOGW("shots: show of row %u has no class %ls here", static_cast<unsigned>(row.id), name ? name : L"(none)");
        }
        return false;
    }
    const FVector  loc{p.origin[0], p.origin[1], p.origin[2]};
    const FRotator rot = FacingOf(p.dir);
    // The begin dispatches through ProcessEvent, so the spawn observers run inside it, before the actor exists to be
    // marked; the mirror-spawn scope tells them it is a display's, as hand_item's mirror spawn does.
    void* actor = nullptr;
    {
        coop::prop_echo_suppress::ScopedMirrorSpawn scope;
        actor = E::BeginDeferredSpawn(cls, loc, rot);
    }
    if (!actor) return false;
    // Never a world element: marked before the finish, so the init seam and the censuses leave it alone.
    coop::prop_echo_suppress::MarkMirrorSpawn(actor);
    if (!E::FinishDeferredSpawn(actor, loc, rot)) {
        coop::prop_echo_suppress::MarkIncomingDestroy(actor);
        E::DestroyActor(actor);
        return false;
    }
    // Their Blueprints write the world in their tick and their physics body, so a copy that is not turned off is destroyed
    // at once, never shown: tick, physics and collision off, then the lane moves it.
    if (!KinematicOff()) {
        if (const char* step = TurnOff(actor)) {
            ++detail::MutCounters().showUnsafe;
            if (g_unsafeSaid < kSaidCap) {
                ++g_unsafeSaid;
                UE_LOGW("shots: show copy unsafe, destroyed seq=%u class=%ls step=%s", static_cast<unsigned>(p.shotSeq),
                        name, step);
            }
            coop::prop_echo_suppress::MarkIncomingDestroy(actor);
            E::DestroyActor(actor);
            return false;
        }
    }
    if (g_n == kCopyCap) End(0, kWhyEvicted);
    Copy& c = g_copies[g_n++];
    c.actor.Set(actor);
    c.slot   = p.slot;
    c.seq    = p.shotSeq;
    c.row    = &row;
    c.bornMs = coop::net::NowMs();
    std::memcpy(c.origin, p.origin, sizeof(c.origin));
    std::memcpy(c.dir, p.dir, sizeof(c.dir));
    std::memcpy(c.traced, p.origin, sizeof(c.traced));
    c.tracedMs = c.bornMs;
    detail::MutCounters().lastShowClass = name;
    ++detail::MutCounters().showsSpawned;
    if (g_spawnSaid < kSaidCap) {
        ++g_spawnSaid;
        UE_LOGI("shots: show spawned shooter=%u seq=%u row=%u class=%ls kinematic=%d", static_cast<unsigned>(p.slot),
                static_cast<unsigned>(p.shotSeq), static_cast<unsigned>(row.id), name, KinematicOff() ? 0 : 1);
    }
    return true;
}

bool IsBolt(const Copy& c) { return c.row->kind == Kind::Spawn; }

// Where the copy is `t` seconds after its birth: the rocket flies the aim at its row's speed; the bolt leaves at the speed
// of the gun's launch and falls.
FVector PositionAt(const Copy& c, float t) {
    const float speed = c.row->speedCmS;
    const float fall  = IsBolt(c) ? 0.5f * kBoltGravityCmS2 * t * t : 0.f;
    return FVector{c.origin[0] + c.dir[0] * speed * t, c.origin[1] + c.dir[1] * speed * t,
                   c.origin[2] + c.dir[2] * speed * t - fall};
}

// The way a bolt faces `t` seconds after its birth: along its velocity. A rocket's is its spawn rotation, never set again.
FRotator BoltFacingAt(const Copy& c, float t) {
    const float speed = c.row->speedCmS;
    const float v[3]  = {c.dir[0] * speed, c.dir[1] * speed, c.dir[2] * speed - kBoltGravityCmS2 * t};
    const float len   = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    const float unit[3] = {v[0] / len, v[1] / len, v[2] / len};
    return FacingOf(unit);
}

// AActor::K2_SetActorLocationAndRotation as a teleport (no sweep): one call for a bolt's place and facing. Each call builds
// its own frame (ParamFrame allocates it), so nothing here is reused between calls.
bool MoveBolt(void* actor, const FVector& at, const FRotator& facing) {
    void* fn = R::FindDispatchFunctionCached(R::ClassOf(actor), L"K2_SetActorLocationAndRotation");
    if (!fn) return false;
    ue_wrap::ParamFrame f(fn);
    if (!f.valid()) return false;
    f.SetRaw(L"NewLocation", &at, sizeof(at));
    f.SetRaw(L"NewRotation", &facing, sizeof(facing));
    f.Set<bool>(L"bSweep", false);
    f.Set<bool>(L"bTeleport", true);
    return ue_wrap::Call(actor, f);
}

// One tick of a copy's flight. The copy is moved every tick, one call (a rocket sets its location, a bolt its location and
// facing). The world is traced at most kTraceEveryMs apart, the segment from where the last trace ended to where the age
// puts the copy now, so no geometry between two traces is skipped; the game's own projectiles stop at what they strike, and
// the copy may fly on past it for the one interval before the trace that finds it. Null when the copy goes on; else why it
// ends. A bolt that strikes is placed at the strike and waits there (Tick ends it); a rocket ends at once, its blast being
// the SPENT.
const char* Advance(Copy& c, void* actor, uint64_t age, uint64_t now) {
    const float   t    = static_cast<float>(age) / 1000.0f;
    const FVector at   = PositionAt(c, t);
    const bool    bolt = IsBolt(c);
    if (now - c.tracedMs >= kTraceEveryMs) {
        c.tracedMs = now;
        const FVector from{c.traced[0], c.traced[1], c.traced[2]};
        // The copy itself is ignored, and the shooter's hand mirror, which the shot leaves from.
        void*   ignore[2] = {actor, nullptr};
        int32_t nIgnore   = 1;
        if (void* gun = coop::hand_item::MirrorActorForSlot(c.slot)) ignore[nIgnore++] = gun;
        ue_wrap::trace::Hit hit;
        if (!ue_wrap::trace::LineHitForObjects(actor, from, at, kBlockTypes, 2, ignore, nIgnore, &hit)) return kWhyTrace;
        if (hit.blocked) {
            if (!bolt) return kWhyImpact;
            MoveBolt(actor, hit.point, BoltFacingAt(c, t));
            c.traced[0] = hit.point.X;
            c.traced[1] = hit.point.Y;
            c.traced[2] = hit.point.Z;
            c.stuck     = true;
            c.stuckMs   = now;
            return nullptr;
        }
        c.traced[0] = at.X;
        c.traced[1] = at.Y;
        c.traced[2] = at.Z;
    }
    if (bolt)
        MoveBolt(actor, at, BoltFacingAt(c, t));
    else
        E::SetActorLocation(actor, at);
    return nullptr;
}

bool EndBySpent(uint8_t slot, uint16_t seq) {
    for (size_t i = 0; i < g_n; ++i) {
        if (g_copies[i].slot != slot || g_copies[i].seq != seq) continue;
        End(i, kWhySpent);
        return true;
    }
    return false;
}

// ---- the cosmetic of a trace row ---------------------------------------------------------------------------------------

R::InstanceOffset g_flashOff{L"muzzleFlash"};
R::InstanceOffset g_muzzleOff{L"muzzle"};
R::InstanceOffset g_setOff{L"audioset_bulletPrimary"};
R::InstanceOffset g_counterOff{L"audiosetCounter_bulletPrimary"};

// A TArray as the engine lays it out: the buffer, how many it holds and how many it has room for.
struct TArrayRaw {
    void*   data;
    int32_t num;
    int32_t max;
};
static_assert(sizeof(TArrayRaw) == 16, "TArray's layout");

bool ReadAt(void* obj, int32_t off, void* out, size_t size) {
    if (off < 0) return false;
    std::memcpy(out, static_cast<const uint8_t*>(obj) + off, size);
    return true;
}

// The muzzle flash the gun's own Blueprint spawns at its muzzle (prop_funGun, fireBulletPrimary's cosmetic tail), here on
// the mirror: its own flash asset on its own muzzle component. False when either is not there.
bool PlayMuzzle(void* mirror) {
    void* flash = nullptr;
    void* comp  = nullptr;
    if (!ReadAt(mirror, g_flashOff.Of(mirror), &flash, sizeof(flash)) || !flash) return false;
    if (!ReadAt(mirror, g_muzzleOff.Of(mirror), &comp, sizeof(comp)) || !comp || !R::IsLive(comp)) return false;
    static void* s_statics = nullptr;
    if (!s_statics) s_statics = R::FindClassDefaultObject(ue_wrap::profile::name::GameplayStaticsClass);
    if (!s_statics) return false;
    void* fn = R::FindDispatchFunctionCached(R::ClassOf(s_statics), L"SpawnEmitterAttached");
    if (!fn) return false;
    ue_wrap::ParamFrame f(fn);
    if (!f.valid()) return false;
    const FVector  none{0.f, 0.f, 0.f};
    const FRotator noRot{};
    const FVector  one{1.f, 1.f, 1.f};
    f.Set<void*>(L"EmitterTemplate", flash);
    f.Set<void*>(L"AttachToComponent", comp);
    f.SetRaw(L"Location", &none, sizeof(none));
    f.SetRaw(L"Rotation", &noRot, sizeof(noRot));
    f.SetRaw(L"Scale", &one, sizeof(one));
    f.Set<uint8_t>(L"LocationType", 0);   // EAttachLocation::KeepRelativeOffset
    f.Set<bool>(L"bAutoDestroy", true);
    f.Set<uint8_t>(L"PoolingMethod", 0);  // EPSCPoolMethod::None
    f.Set<bool>(L"bAutoActivate", true);
    return ue_wrap::Call(s_statics, f);
}

// The shot's sound, as the gun's own Blueprint plays it: playSoundFromAudioset with the gun's own primary audio set and its
// counter, here the mirror's. The function takes both by reference; the call is made on copies of the array's header and the
// counter, and the counter it advanced is written back, so the next shot plays the next component of the set. An empty set
// is said and is the lead's to decide: the mirror's Blueprint may never have built it.
bool PlaySound(void* mirror) {
    TArrayRaw set{};
    int32_t   counter = 0;
    const int32_t counterOff = g_counterOff.Of(mirror);
    if (!ReadAt(mirror, g_setOff.Of(mirror), &set, sizeof(set)) || !ReadAt(mirror, counterOff, &counter, sizeof(counter)))
        return false;
    if (!g_audiosetSaid) {
        g_audiosetSaid = true;
        UE_LOGI("shots: cue sound audioset num=%d counter=%d class=%ls", static_cast<int>(set.num),
                static_cast<int>(counter), R::ClassNameOf(mirror).c_str());
    }
    // The header is the mirror's raw memory: it plays only when it counts something and is sound.
    const char* unusable = nullptr;
    if (!set.data || set.num <= 0)
        unusable = "mirror audioset empty";
    else if (set.num > set.max || set.max > kAudioSetMax)
        unusable = "mirror audioset header out of bounds";
    if (unusable) {
        ++detail::MutCounters().showNoSound;
        if (g_noSndSaid < kSaidCap) {
            ++g_noSndSaid;
            UE_LOGI("shots: cue sound unavailable (%s) num=%d max=%d", unusable, static_cast<int>(set.num),
                    static_cast<int>(set.max));
        }
        return false;
    }
    if (counter < 0 || counter >= set.num) counter = 0;
    void* fn = R::FindDispatchFunctionCached(R::ClassOf(mirror), L"playSoundFromAudioset");
    if (!fn) return false;
    ue_wrap::ParamFrame f(fn);
    if (!f.valid() || f.ParamOffset(L"audioSet") < 0 || f.ParamOffset(L"counter") < 0) return false;
    f.SetRaw(L"audioSet", &set, sizeof(set));
    f.Set<int32_t>(L"counter", counter);
    if (!ue_wrap::Call(mirror, f)) return false;
    const int32_t next = f.Get<int32_t>(L"counter");
    if (next >= 0 && next < set.num)
        std::memcpy(static_cast<uint8_t*>(mirror) + counterOff, &next, sizeof(next));
    return true;
}

// A trace row's cue: the muzzle and the sound on the shooter's hand mirror, or nothing when this peer holds none for the
// slot (it is the shooter's own, or the mirror has not spawned). An impact needs a surface this peer has not traced, and
// the game plays one only for an int_objects hit, so none is made.
// MTA CClientPlayer.cpp:278-293: a receiver re-fires the bullet from the synced start and end and so plays its impacts. Here
// only the muzzle and the sound are shown; the impact effects of a watcher's trace are a tracked follow-up.
void PlayHitscan(const coop::net::ShotCuePayload& p) {
    void* mirror = coop::hand_item::MirrorActorForSlot(p.slot);
    if (!mirror) {
        ++detail::MutCounters().showNoMirror;
        if (g_cosSaid < kSaidCap) {
            ++g_cosSaid;
            UE_LOGI("shots: show cosmetic shooter=%u seq=%u row=%u mirror=0", static_cast<unsigned>(p.slot),
                    static_cast<unsigned>(p.shotSeq), static_cast<unsigned>(p.row));
        }
        return;
    }
    const bool muzzle = PlayMuzzle(mirror);
    const bool sound  = PlaySound(mirror);
    ++detail::MutCounters().showCosmetic;
    if (muzzle) ++detail::MutCounters().showMuzzle;
    if (g_cosSaid < kSaidCap) {
        ++g_cosSaid;
        UE_LOGI("shots: show cosmetic shooter=%u seq=%u row=%u mirror=1 muzzle=%d sound=%d", static_cast<unsigned>(p.slot),
                static_cast<unsigned>(p.shotSeq), static_cast<unsigned>(p.row), muzzle ? 1 : 0, sound ? 1 : 0);
    }
}

// ---- the red's watch ---------------------------------------------------------------------------------------------------

// A show copy's own tick ran: the thing the lane turns off, so under the red it is the evidence, and otherwise it never
// fires (the watch is not made).
SG::Verdict OnCopyTick(const SG::Call& c) {
    if (!c.object) return SG::Verdict::Run;
    for (size_t i = 0; i < g_n; ++i) {
        if (!g_copies[i].actor.Is(c.object)) continue;
        ++detail::MutCounters().showTicked;
        if (g_tickSaid < kSaidCap) {
            ++g_tickSaid;
            UE_LOGI("shots: show copy ticked shooter=%u seq=%u class=%ls", static_cast<unsigned>(g_copies[i].slot),
                    static_cast<unsigned>(g_copies[i].seq), R::ClassNameOf(c.object).c_str());
        }
        break;
    }
    return SG::Verdict::Run;
}

struct TickWatch {
    const ue_wrap::facts::Function* row;
    bool registered = false;
    bool live       = false;
    bool gaveUp     = false;
    int  tries      = 0;
};
TickWatch g_tickWatch[] = {{&kRowRocketTick}, {&kRowBoltTick}};
uint64_t  g_nextWatchTryMs = 0;
constexpr uint64_t kResolveRetryMs  = 1000;
constexpr int      kMaxResolveTries = 30;

// The red's two ReceiveTick watches, registered on a one-second throttle, at most 30 tries, then said once.
void InstallTickWatches() {
    bool settled = true;
    for (const TickWatch& w : g_tickWatch)
        if (!w.live && !w.gaveUp) settled = false;
    if (settled) return;
    const uint64_t now = coop::net::NowMs();
    if (now < g_nextWatchTryMs) return;
    g_nextWatchTryMs = now + kResolveRetryMs;
    bool anyRegistered = false;
    for (TickWatch& w : g_tickWatch) {
        if (w.live || w.gaveUp) continue;
        if (!w.registered) {
            if (SG::WatchName(*w.row, kTagTick, &OnCopyTick, nullptr)) {
                w.registered = true;
            } else if (++w.tries >= kMaxResolveTries) {
                w.gaveUp = true;
                UE_LOGE("shots: show tick watch %ls gave up: the script gate refused it %d times", w.row->Class(),
                        kMaxResolveTries);
            }
        }
        anyRegistered = anyRegistered || w.registered;
    }
    if (!anyRegistered) return;
    SG::ResolvePendingNames();
    for (TickWatch& w : g_tickWatch) {
        if (!w.registered || w.live || w.gaveUp) continue;
        if (SG::NameWatchLive(*w.row, kTagTick)) {
            w.live = true;
            UE_LOGI("shots: show tick watch %ls live", w.row->Class());
        } else if (SG::NameWatchSettled(*w.row, kTagTick)) {
            w.gaveUp = true;
            UE_LOGE("shots: show tick watch %ls gave up: it settled dead in the script gate", w.row->Class());
        }
    }
}

}  // namespace

bool Play(const coop::net::ShotCuePayload& p) {
    const Row* row = FindRow(p.row);
    if (!row) return false;
    if (p.flags & coop::net::kShotCueSpent) return EndBySpent(p.slot, p.shotSeq);
    if (row->kind == Kind::Hitscan) {
        PlayHitscan(p);
        return true;
    }
    return RowHasShowCopy(*row) && SpawnCopy(p, *row);
}

const char* OnCue(const coop::net::ShotCuePayload& p) {
    if (p.slot == coop::players::Registry::Get().LocalPeerId()) return "ShotCue names this peer's own slot";
    // A SPENT that finds no copy came after the copy ended on its own (impact, life, evicted): the end it asks for happened.
    if (p.flags & coop::net::kShotCueSpent) {
        if (!Play(p)) ++detail::MutCounters().spentLate;
        return nullptr;
    }
    LastCue& last = g_last[p.slot];
    if (last.have && static_cast<int16_t>(static_cast<uint16_t>(p.shotSeq - last.seq)) <= 0)
        return "ShotCue seq not newer than the slot's last";
    last.have = true;
    last.seq  = p.shotSeq;
    Play(p);
    return nullptr;
}

void Tick() {
    if (KinematicOff()) InstallTickWatches();
    if (g_n == 0) return;
    const uint64_t now = coop::net::NowMs();
    const bool     kinematic = !KinematicOff();
    for (size_t i = 0; i < g_n;) {
        Copy& c = g_copies[i];
        void* actor = c.actor.Get();
        if (!actor) {
            End(i, kWhyGone);
            continue;
        }
        const uint64_t age = now - c.bornMs;
        if (age >= c.row->maxLifeMs) {
            End(i, kWhyLife);
            continue;
        }
        if (kinematic) {
            if (c.stuck) {
                if (now - c.stuckMs >= kBoltStickMs) {
                    End(i, kWhyImpact);
                    continue;
                }
            } else if (const char* why = Advance(c, actor, age, now)) {
                End(i, why);
                continue;
            }
        }
        ++i;
    }
}

bool IsCopy(void* actor) {
    if (!actor) return false;
    for (size_t i = 0; i < g_n; ++i)
        if (g_copies[i].actor.Is(actor)) return true;
    return false;
}

void OnWorldChange() {
    // The copies' actors belong to the world that ended: it takes them, so none is destroyed here.
    for (size_t i = 0; i < g_n; ++i) g_copies[i] = Copy{};
    g_n = 0;
    for (int slot = 0; slot < g_last.size(); ++slot) g_last[slot] = LastCue{};
    std::memset(g_noClass, 0, sizeof(g_noClass));
}

void OnDisconnect() {
    const LaneCounters& lane = GetCounters();
    if (lane.showsSpawned || lane.showNoMirror || lane.showNoSound || lane.showUnsafe)
        UE_LOGI("shots: show end spawned=%llu ended=%llu ticked=%llu no_mirror=%llu no_sound=%llu unsafe=%llu",
                static_cast<unsigned long long>(lane.showsSpawned), static_cast<unsigned long long>(lane.showsEnded),
                static_cast<unsigned long long>(lane.showTicked), static_cast<unsigned long long>(lane.showNoMirror),
                static_cast<unsigned long long>(lane.showNoSound), static_cast<unsigned long long>(lane.showUnsafe));
    while (g_n > 0) End(g_n - 1, kWhyEnd);
    for (int slot = 0; slot < g_last.size(); ++slot) g_last[slot] = LastCue{};
    g_spawnSaid    = 0;
    g_endSaid      = 0;
    g_cosSaid      = 0;
    g_tickSaid     = 0;
    g_noSndSaid    = 0;
    g_unsafeSaid   = 0;
    g_noClassSaid  = 0;
    std::memset(g_noClass, 0, sizeof(g_noClass));
    g_audiosetSaid = false;
}

}  // namespace coop::shots::show
