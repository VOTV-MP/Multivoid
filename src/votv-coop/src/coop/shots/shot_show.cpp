// coop/shots/shot_show.cpp -- see coop/shots/shot_show.h.

#include "coop/shots/shot_show.h"
#include "shot_show_rpg.h"
#include "shot_view.h"
#include "coop/dev/rpg_guidance_drill.h"
#include "coop/dev/rpg_hardening_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"
#include "coop/props/prop_echo_suppress.h"
#include "coop/shots/shot_counters.h"
#include "coop/shots/shot_hosted.h"
#include "coop/shots/shot_rows.h"

#include "ue_wrap/core/asset_load.h"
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
#include "ue_wrap/devices/fun_gun.h"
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

// Keep flying RPG actors ahead of ordinary copies when the display is full.
constexpr size_t kCopyCap = 64;
bool             g_fullSaid = false;  // a display full of flying rockets is said once a world

// A beam asset that did not load is asked for again no sooner than this.
constexpr uint64_t kBeamRetryMs = 1000;
// An RPG copy lives on its shooter's poses, 60 a second while it flies: silence this long means its end was lost.
constexpr uint64_t kRpgSilenceMs = 5000;

// The first lines of a session of each kind are said; every one is counted (shot_counters.h).
constexpr uint32_t kSaidCap = 20;
uint32_t           g_spawnSaid = 0;
uint32_t           g_endSaid   = 0;
uint32_t           g_cosSaid   = 0;
uint32_t           g_tickSaid  = 0;
uint32_t           g_noSndSaid = 0;
uint32_t           g_failSaid  = 0;
bool               g_audiosetSaid = false;

// Per row and its class's alt bit: this world has no such class to show a shot with (looked for once). The RPG's class is
// looked for again, since a pose's copy may be made once it loads, but at most once a second (by its alt bit).
bool g_noClass[kRowCount][2] = {};
constexpr uint64_t kRpgClassRetryMs = 1000;
uint64_t g_rpgClassRetryMs[2] = {};

// The audio set's header is read off the mirror raw, so it is trusted only within this: the game's own sets hold a handful.
constexpr int32_t kAudioSetMax = 64;

// A bolt that struck geometry stays where it struck this long, then ends.
constexpr uint64_t kBoltStickMs = 2000;

// A copy's world trace reaches this far ahead of its age, and is made again once the copy's age reaches the end of the last
// one: 15 a second a copy, 67 ms. Its move is made every tick.
constexpr uint64_t kTraceEveryMs = 67;

// The copies that ended last, for a SPENT that comes after its copy ended on its own: a SPENT counts as late only for a
// copy that ended this long ago or less.
constexpr size_t   kEndedCap    = 16;
constexpr uint64_t kLateSpentMs = 10000;

// What stops a copy's move: {WorldStatic, WorldDynamic} as EObjectTypeQuery values, the set the tree's line of sight uses
// (ue_wrap/core/trace.h). Pawns are not in it, so a creature or a player does not stop a copy.
constexpr uint8_t kBlockTypes[2] = {0, 1};

// The engine's default gravity: the bolt falls this way on a watcher. The game's own per-tick lift on a bolt (an
// AddForce of 500 on its sphere) is not modelled; the copy is for show.
constexpr float kBoltGravityCmS2 = 980.0f;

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
    uint64_t              posedMs  = 0;       // an RPG copy's last pose, or its birth
    float                 origin[3] = {};
    float                 dir[3]    = {};
    float                 traced[3] = {};     // where the path is verified to: the start of the next trace
    uint64_t              verifiedMs = 0;     // the age the path is verified to
    bool                  hit       = false;  // a blocker was found ahead: struck when the copy's age reaches hitMs
    uint64_t              hitMs     = 0;
    float                 hitAt[3]  = {};
    bool                  stuck     = false;  // a bolt that struck geometry and waits to end
    uint64_t              stuckMs   = 0;
};
Copy   g_copies[kCopyCap];
size_t g_n = 0;

struct Ended {
    bool     used = false;
    uint8_t  slot = 0;
    uint16_t seq  = 0;
    uint64_t atMs = 0;
};
Ended  g_ended[kEndedCap];
size_t g_endedNext = 0;

void NoteEndedCopy(const Copy& c) {
    g_ended[g_endedNext] = Ended{true, c.slot, c.seq, coop::net::NowMs()};
    g_endedNext          = (g_endedNext + 1) % kEndedCap;
}

// Whether the slot's shot `seq` had a copy that ended within kLateSpentMs.
bool EndedRecently(uint8_t slot, uint16_t seq) {
    const uint64_t now = coop::net::NowMs();
    for (const Ended& e : g_ended)
        if (e.used && e.slot == slot && e.seq == seq && now - e.atMs <= kLateSpentMs) return true;
    return false;
}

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
const char* const kWhySilent  = "no pose";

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
    NoteEndedCopy(c);
    for (size_t j = i + 1; j < g_n; ++j) g_copies[j - 1] = g_copies[j];
    g_copies[--g_n] = Copy{};
}

// ---- the copy of a shot actor -----------------------------------------------------------------------------------------

// The class is the row's own, from this peer's own table, so a cue names no class: its alt bit picks the row's second one.
// Cues and pose recovery resolve the local class synchronously before spawning.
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

// A copy that was not made: counted every time, said for the first kSaidCap with the step that failed. Returns false.
bool Failed(const coop::net::ShotCuePayload& p, const wchar_t* name, const char* step) {
    ++detail::MutCounters().showFailed;
    if (g_failSaid < kSaidCap) {
        ++g_failSaid;
        UE_LOGW("shots: show copy not made shooter=%u seq=%u row=%u class=%ls step=%s", static_cast<unsigned>(p.slot),
                static_cast<unsigned>(p.shotSeq), static_cast<unsigned>(p.row), name ? name : L"(none)", step);
    }
    return false;
}

bool SpawnCopy(const coop::net::ShotCuePayload& p, const Row& row) {
    size_t victim = g_n;
    if (g_n == kCopyCap) {
        if (dev::rpg_hardening_drill::Red(dev::rpg_hardening_drill::Fault::CopyCapacity)) {
            victim = 0;
        } else {
            for (size_t i = 0; i < g_n; ++i) {
                if (g_copies[i].actor.Get()) continue;
                victim = i;
                break;
            }
            for (size_t i = 0; victim == g_n && i < g_n; ++i)
                if (g_copies[i].row->id != kRpgRow) victim = i;
        }
        if (victim == g_n) {
            ++detail::MutCounters().showFailed;
            if (!g_fullSaid) {
                g_fullSaid = true;
                UE_LOGW("shots: show copy not made shooter=%u seq=%u: all %zu copies are flying rockets; counted from here on",
                        static_cast<unsigned>(p.slot), static_cast<unsigned>(p.shotSeq), kCopyCap);
            }
            return false;
        }
    }
    const bool     alt  = (p.flags & coop::net::kShotCueAlt) != 0;
    const wchar_t* name = alt ? row.shotClassAlt : row.shotClass;
    if (row.id == kRpgRow && dev::rpg_hardening_drill::FailSpawn(p.shotSeq))
        return Failed(p, name, "drill refused spawn");
    bool& noClass = g_noClass[RowIndex(row)][alt ? 1 : 0];
    if (noClass) return Failed(p, name, "no class here");
    uint64_t& retryAt = g_rpgClassRetryMs[alt ? 1 : 0];
    const uint64_t now = coop::net::NowMs();
    if (row.id == kRpgRow && now < retryAt) return Failed(p, name, "no class here");
    void* cls = ClassOfRow(name);
    if (!cls) {
        noClass = row.id != kRpgRow;
        if (row.id == kRpgRow) retryAt = now + kRpgClassRetryMs;
        return Failed(p, name, "no class here");
    }
    const FVector  loc{p.origin[0], p.origin[1], p.origin[2]};
    const FRotator rot = row.id == kRpgRow ? FRotator{p.end[0], p.end[1], p.end[2]} : FacingOf(p.dir);
    // The begin dispatches through ProcessEvent, so the spawn observers run inside it, before the actor exists to be
    // marked; the mirror-spawn scope tells them it is a display's, as hand_item's mirror spawn does.
    void* actor = nullptr;
    {
        coop::prop_echo_suppress::ScopedMirrorSpawn scope;
        actor = E::BeginDeferredSpawn(cls, loc, rot);
    }
    if (!actor) return Failed(p, name, "begin spawn returned no actor");
    // Never a world element: marked before the finish, so the init seam and the censuses leave it alone.
    coop::prop_echo_suppress::MarkMirrorSpawn(actor);
    if (!E::FinishDeferredSpawn(actor, loc, rot)) {
        coop::prop_echo_suppress::MarkIncomingDestroy(actor);
        E::DestroyActor(actor);
        return Failed(p, name, "finish spawn failed");
    }
    // Their Blueprints write the world in their tick and their physics body, so a copy that is not turned off is destroyed
    // at once, never shown: tick, physics and collision off, then the lane moves it.
    if (!KinematicOff()) {
        if (const char* step = TurnOff(actor)) {
            ++detail::MutCounters().showUnsafe;
            coop::prop_echo_suppress::MarkIncomingDestroy(actor);
            E::DestroyActor(actor);
            return Failed(p, name, step);
        }
    }
    if (g_n == kCopyCap) End(victim, kWhyEvicted);
    Copy& c = g_copies[g_n++];
    c.actor.Set(actor);
    c.slot   = p.slot;
    c.seq    = p.shotSeq;
    c.row    = &row;
    c.bornMs = c.posedMs = coop::net::NowMs();
    std::memcpy(c.origin, p.origin, sizeof(c.origin));
    std::memcpy(c.dir, p.dir, sizeof(c.dir));
    std::memcpy(c.traced, p.origin, sizeof(c.traced));
    c.verifiedMs = 0;
    detail::MutCounters().lastShowClass = name;
    ++detail::MutCounters().showsSpawned;
    if (row.id == kRpgRow && coop::dev::rpg_guidance_drill::Measuring())
        coop::dev::rpg_guidance_drill::ObserveRocket(actor, p.shotSeq, p.rpgSample,
            (p.flags & coop::net::kShotCueRpgReplay) != 0, loc, rot);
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

float Dist3(const FVector& a, const FVector& b) {
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// The world ahead of the copy: the segment from where the path is verified to, to where the copy will be one trace step
// after its age now. A blocker found in it is struck when the copy's own age reaches it (c.hitMs, placed along the segment
// by the share of its length the hit lies at). False when the trace could not be made.
bool VerifyAhead(Copy& c, void* actor, uint64_t age) {
    const uint64_t to = age + kTraceEveryMs;
    const FVector  from{c.traced[0], c.traced[1], c.traced[2]};
    const FVector  ahead = PositionAt(c, static_cast<float>(to) / 1000.0f);
    // The copy itself is ignored, and the shooter's hand mirror, which the shot leaves from.
    void*   ignore[2] = {actor, nullptr};
    int32_t nIgnore   = 1;
    if (void* gun = coop::hand_item::MirrorActorForSlot(c.slot)) ignore[nIgnore++] = gun;
    ue_wrap::trace::Hit hit;
    if (!ue_wrap::trace::LineHitForObjects(actor, from, ahead, kBlockTypes, 2, ignore, nIgnore, &hit)) return false;
    if (!hit.blocked) {
        c.traced[0]  = ahead.X;
        c.traced[1]  = ahead.Y;
        c.traced[2]  = ahead.Z;
        c.verifiedMs = to;
        return true;
    }
    const float whole = Dist3(from, ahead);
    float       share = whole > 0.f ? Dist3(from, hit.point) / whole : 0.f;
    if (share > 1.f) share = 1.f;
    c.hit    = true;
    c.hitMs  = c.verifiedMs + static_cast<uint64_t>(share * static_cast<float>(to - c.verifiedMs));
    c.hitAt[0] = hit.point.X;
    c.hitAt[1] = hit.point.Y;
    c.hitAt[2] = hit.point.Z;
    return true;
}

// One tick of a copy's flight. The copy is moved every tick, one call (a rocket sets its location, a bolt its location and
// facing). The world is traced one step ahead of the copy (kTraceEveryMs), again once its age reaches the end of the last
// trace and before it moves, so the copy never moves through space no trace covered. A blocker found ahead is struck when
// the copy's own position reaches it, as the game's projectiles stop at what they strike. Null when the copy goes on; else
// why it ends. A bolt that strikes is placed at the strike and waits there (Tick ends it); a rocket ends at once, its blast
// being the SPENT.
const char* Advance(Copy& c, void* actor, uint64_t age, uint64_t now) {
    const bool bolt = IsBolt(c);
    if (!c.hit && age >= c.verifiedMs && !VerifyAhead(c, actor, age)) return kWhyTrace;
    if (c.hit && age >= c.hitMs) {
        if (!bolt) return kWhyImpact;
        const FVector at{c.hitAt[0], c.hitAt[1], c.hitAt[2]};
        ue_wrap::engine::SetActorLocationAndRotation(actor, at, BoltFacingAt(c, static_cast<float>(c.hitMs) / 1000.0f));
        c.stuck   = true;
        c.stuckMs = now;
        return nullptr;
    }
    const float   t  = static_cast<float>(age) / 1000.0f;
    const FVector at = PositionAt(c, t);
    if (bolt)
        ue_wrap::engine::SetActorLocationAndRotation(actor, at, BoltFacingAt(c, t));
    else
        E::SetActorLocation(actor, at);
    return nullptr;
}

bool EndBySpent(uint8_t slot, uint16_t seq) {
    for (size_t i = 0; i < g_n; ++i) {
        if (g_copies[i].slot != slot || g_copies[i].seq != seq) continue;
        End(i, kWhySpent);
        if (coop::dev::rpg_guidance_drill::Measuring()) coop::dev::rpg_guidance_drill::AfterSpent(slot, seq);
        return true;
    }
    return false;
}

size_t RpgCopyIndex(uint8_t slot, uint16_t seq) {
    for (size_t i = 0; i < g_n; ++i)
        if (g_copies[i].slot == slot && g_copies[i].seq == seq && g_copies[i].row->id == kRpgRow) return i;
    return g_n;
}

// ---- the cosmetic of a trace row ---------------------------------------------------------------------------------------

R::InstanceOffset g_flashOff{L"muzzleFlash"};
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
    if (!ReadAt(mirror, g_flashOff.Of(mirror), &flash, sizeof(flash)) || !flash) return false;
    void* comp = ue_wrap::fun_gun::MuzzleComponent(mirror);
    if (!comp) return false;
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

const ue_wrap::facts::Function* const kTickRows[] = {&kRowRocketTick, &kRowBoltTick};
bool g_tickWatchTried = false;

// The red's two ReceiveTick watches, asked once at the first tick of the red: a refusal is final for this game build.
void InstallTickWatches() {
    if (g_tickWatchTried) return;
    g_tickWatchTried = true;
    for (const ue_wrap::facts::Function* row : kTickRows) {
        if (SG::WatchName(*row, kTagTick, &OnCopyTick, nullptr))
            UE_LOGI("shots: show tick watch %ls is registered", row->Class());
        else
            UE_LOGE("shots: show tick watch %ls was refused by the script gate", row->Class());
    }
}

}  // namespace

// Their fire body's cosmetic: eff_kavotiaShoot attached at the muzzle, its beam (emitter 5) to the first static or dynamic
// surface along the aim within 500 m, else the trace's end, as the body draws it (prop_funGun_kavotia / _igetis,
// fireBulletPrimary 14-17). False when the asset, the muzzle or a call did not resolve.
bool PlayBeam(void* gun, const float origin[3], const float dir[3]) {
    static const bool s_off = coop::config::ResolveFlag(coop::config_registry::rows::shots_beam_off);
    if (s_off) return false;   // the drill's red: no beam drawn
    // Held by slot and serial: the collector may take the asset with the last gun class that names it.
    static ue_wrap::CachedObjRef s_beam;
    static uint64_t s_beamRetryAt = 0;
    static bool s_beamSaid = false;
    if (const uint64_t now = coop::net::NowMs(); !s_beam.Alive() && now >= s_beamRetryAt) {
        s_beam.Set(ue_wrap::asset_load::LoadObjectByPath(L"/Game/particles/eff_kavotiaShoot.eff_kavotiaShoot"));
        if (!s_beam.Alive()) s_beamRetryAt = now + kBeamRetryMs;
    }
    void* const beam = s_beam.Get();
    if (!beam) {
        if (!s_beamSaid) UE_LOGW("shots: the fun guns' beam asset did not load -- their shots show no beam");
        s_beamSaid = true;
        return false;
    }
    void* const comp = ue_wrap::fun_gun::MuzzleComponent(gun);
    if (!comp) return false;
    const FVector from{origin[0], origin[1], origin[2]};
    const FVector to{origin[0] + dir[0] * 50000.f, origin[1] + dir[1] * 50000.f, origin[2] + dir[2] * 50000.f};
    ue_wrap::trace::Hit hit{};
    const FVector end = ue_wrap::trace::LineHitStatDyn(gun, from, to, &hit) && hit.blocked ? hit.point : to;
    static void* s_statics = nullptr;
    if (!s_statics) s_statics = R::FindClassDefaultObject(ue_wrap::profile::name::GameplayStaticsClass);
    ue_wrap::ParamFrame f(s_statics ? R::FindDispatchFunctionCached(R::ClassOf(s_statics), L"SpawnEmitterAttached") : nullptr);
    if (!f.valid()) return false;
    const FVector none{0.f, 0.f, 0.f}, one{1.f, 1.f, 1.f};
    const FRotator noRot{};
    f.Set<void*>(L"EmitterTemplate", beam);
    f.Set<void*>(L"AttachToComponent", comp);
    f.SetRaw(L"Location", &none, sizeof(none));
    f.SetRaw(L"Rotation", &noRot, sizeof(noRot));
    f.SetRaw(L"Scale", &one, sizeof(one));
    f.Set<uint8_t>(L"LocationType", 0);
    f.Set<bool>(L"bAutoDestroy", true);
    f.Set<uint8_t>(L"PoolingMethod", 0);
    f.Set<bool>(L"bAutoActivate", true);
    if (!ue_wrap::Call(s_statics, f)) return false;
    void* const psc = f.Get<void*>(L"ReturnValue");
    ue_wrap::ParamFrame t(psc ? R::FindDispatchFunctionCached(R::ClassOf(psc), L"SetBeamTargetPoint") : nullptr);
    const bool ok = t.valid() && t.Set<int32_t>(L"EmitterIndex", 5) && t.SetRaw(L"NewTargetPoint", &end, sizeof(end)) &&
                    t.Set<int32_t>(L"TargetIndex", 0) && ue_wrap::Call(psc, t);
    static uint32_t s_drawn = 0;
    if (ok && ++s_drawn <= 3)
        UE_LOGI("shots: a fun gun's beam drawn to (%.0f,%.0f,%.0f), %.0f cm (#%u)", end.X, end.Y, end.Z,
                std::sqrt((end.X - from.X) * (end.X - from.X) + (end.Y - from.Y) * (end.Y - from.Y) + (end.Z - from.Z) * (end.Z - from.Z)),
                s_drawn);
    return ok;
}

void OwnBeam(const Row& row, void* gun, const FVector& origin, const FVector& dir) {
    const float o[3] = {origin.X, origin.Y, origin.Z}, d[3] = {dir.X, dir.Y, dir.Z};
    if (row.beam && PlayBeam(gun, o, d)) ++detail::MutCounters().beamsOwn;
}

bool Play(const coop::net::ShotCuePayload& p) {
    const Row* row = FindRow(p.row);
    if (!row) return false;
    if (row->id == kRpgRow) return PlayRpg(p);
    if (p.flags & coop::net::kShotCueSpent) return EndBySpent(p.slot, p.shotSeq);
    // A hosted shot's actor is the host's, mirrored where it is a world actor: its cue is the shooter's flash and sound, and
    // an item that is no gun (the sonic gun, the Erie hold) has neither, so its cue is counted and nothing is played.
    if (row->kind == Kind::Hosted && !row->heldIsGun) {
        ++detail::MutCounters().showCosmetic;
        return true;
    }
    if (row->kind == Kind::Hitscan || row->kind == Kind::Hosted) {
        PlayHitscan(p);
        // The fun guns' beam, which their body drew on the shooter's screen alone (Ghezra/Multivoid issue 78).
        if (row->beam && PlayBeam(coop::hand_item::MirrorActorForSlot(p.slot), p.origin, p.dir)) ++detail::MutCounters().beamsMirror;
        return true;
    }
    return RowHasShowCopy(*row) && SpawnCopy(p, *row);
}

const char* OnCue(const coop::net::ShotCuePayload& p) {
    if (p.slot == coop::players::Registry::Get().LocalPeerId()) {
        // The host's confirm of a dissolve row's shot, sent to its shooter with the cue (shot_cue.cpp): the shooter's held
        // local body is dissolved and no second copy is shown. Any other cue naming this peer is no peer's to send.
        const Row* own = FindRow(p.row);
        if (!own || own->hosted != HostedMode::Dissolve || (p.flags & coop::net::kShotCueSpent))
            return "ShotCue names this peer's own slot";
        ++detail::MutCounters().hostedConfirmsTaken;
        hosted::Confirm(p.shotSeq);
        return nullptr;
    }
    // A SPENT that finds no copy is no refusal. It is late when its shot's copy ended on its own (impact, life, silence, evicted) in the
    // last kLateSpentMs, the end it asks for having happened; else the shot had no copy to end (a sticky bomb's).
    if (p.flags & coop::net::kShotCueSpent) {
        if (!Play(p)) {
            if (EndedRecently(p.slot, p.shotSeq))
                ++detail::MutCounters().spentLate;
            else
                ++detail::MutCounters().spentNoCopy;
        }
        return nullptr;
    }
    if (p.flags & coop::net::kShotCueRpgReplay) {
        Play(p);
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
        if (kinematic && c.row->id == kRpgRow && now - c.posedMs >= kRpgSilenceMs) {
            End(i, kWhySilent);
            continue;
        }
        if (kinematic && c.row->id != kRpgRow) {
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
    rpg_cues::ClearAll();
    for (int slot = 0; slot < g_last.size(); ++slot) g_last[slot] = LastCue{};
    std::memset(g_noClass, 0, sizeof(g_noClass));
    std::memset(g_rpgClassRetryMs, 0, sizeof(g_rpgClassRetryMs));
    for (Ended& e : g_ended) e = Ended{};
    g_fullSaid = false;
}

void OnDisconnect() {
    const LaneCounters& lane = GetCounters();
    if (lane.showsSpawned || lane.showNoMirror || lane.showNoSound || lane.showUnsafe || lane.showFailed)
        UE_LOGI("shots: show end spawned=%llu ended=%llu ticked=%llu no_mirror=%llu no_sound=%llu unsafe=%llu failed=%llu "
                "spent_late=%llu spent_no_copy=%llu",
                static_cast<unsigned long long>(lane.showsSpawned), static_cast<unsigned long long>(lane.showsEnded),
                static_cast<unsigned long long>(lane.showTicked), static_cast<unsigned long long>(lane.showNoMirror),
                static_cast<unsigned long long>(lane.showNoSound), static_cast<unsigned long long>(lane.showUnsafe),
                static_cast<unsigned long long>(lane.showFailed), static_cast<unsigned long long>(lane.spentLate),
                static_cast<unsigned long long>(lane.spentNoCopy));
    while (g_n > 0) End(g_n - 1, kWhyEnd);
    rpg_cues::ClearAll();
    for (int slot = 0; slot < g_last.size(); ++slot) g_last[slot] = LastCue{};
    g_spawnSaid    = 0;
    g_endSaid      = 0;
    g_cosSaid      = 0;
    g_tickSaid     = 0;
    g_noSndSaid    = 0;
    g_failSaid     = 0;
    std::memset(g_noClass, 0, sizeof(g_noClass));
    std::memset(g_rpgClassRetryMs, 0, sizeof(g_rpgClassRetryMs));
    for (Ended& e : g_ended) e = Ended{};
    g_endedNext    = 0;
    g_audiosetSaid = false;
    g_fullSaid     = false;
}

namespace copies {

const char* const kWhyGone = show::kWhyGone;
const char* const kWhyEnd  = show::kWhyEnd;

bool KinematicOff() { return show::KinematicOff(); }
const char* TurnOff(void* actor) { return show::TurnOff(actor); }
bool Failed(const coop::net::ShotCuePayload& p, const wchar_t* name, const char* step) { return show::Failed(p, name, step); }
bool Spawn(const coop::net::ShotCuePayload& p, const Row& row) { return SpawnCopy(p, row); }
bool EndBySpent(uint8_t slot, uint16_t seq) { return show::EndBySpent(slot, seq); }

void* RpgActor(uint8_t slot, uint16_t seq, bool* held) {
    const size_t i = RpgCopyIndex(slot, seq);
    if (held) *held = i != g_n;
    return i == g_n ? nullptr : g_copies[i].actor.Get();
}

void Posed(uint8_t slot, uint16_t seq) {
    if (const size_t i = RpgCopyIndex(slot, seq); i != g_n) g_copies[i].posedMs = coop::net::NowMs();
}

void EndRpg(uint8_t slot, uint16_t seq, const char* why) {
    if (const size_t i = RpgCopyIndex(slot, seq); i != g_n) End(i, why);
}

void EndRpgOf(int slot, const char* why) {
    for (size_t i = g_n; i > 0; --i)
        if (g_copies[i - 1].slot == slot && g_copies[i - 1].row->id == kRpgRow) End(i - 1, why);
}

}  // namespace copies

}  // namespace coop::shots::show
