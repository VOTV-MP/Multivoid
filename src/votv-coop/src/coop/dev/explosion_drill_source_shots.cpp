// coop/dev/explosion_drill_source_shots.cpp -- see coop/dev/explosion_drill_source.h.
//
// The shots arm (source_shots): two run-time facts the weapons design rests on, measured through the game's own hand
// verbs, with both roles acting.
//   shots_rate (the minigun leg, the pistol leg): how many times the game's fire body, prop_funGun_C::fireBulletPrimary,
//     runs for the gun the local hand holds, and how fast. The minigun is pressed once and held (its Blueprint refires
//     it each tick while `hold` stays set); the pistol is clicked, a press and a release on each tick.
//   shots_host_rocket (the rocket leg): the host fires its rpg; the host says whether its spawn watcher expressed the
//     rocket as a prop, the client whether a prop_rocket_C stood on it and whether the blast reached it.
// A leg ends on an event (the 60th call, the 40th click, the blast) or on its own bound, which ends that leg alone; the
// arm says DONE PASS once every leg measured and ABANDONED INVALID otherwise. The legs keep the held legs' shape.

#include "coop/dev/explosion_drill_internal.h"

#include "explosion_drill_source.h"  // the source arms' shared types (co-located private header)

#include "coop/player/players_registry.h"
#include "coop/props/host_spawn_watcher.h"
#include "coop/props/prop_element_tracker.h"
#include "coop/world/explosion_sync.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace coop::dev::explosion_drill::detail {

namespace ES = coop::explosion_sync;
namespace SG = ue_wrap::script_gate;

namespace {

// The fire body of every hitscan gun: the minigun and the pistol inherit it, the launchers override it.
UE_FACT_FN(kRowShotsFire, "dev.explosion_drill", L"prop_funGun_C", L"fireBulletPrimary", Declared);

constexpr int kTag = 0x53485453;  // 'SHTS'
constexpr auto kRetry = std::chrono::seconds(1);
constexpr int  kTries = 30;

constexpr int  kMinigunCalls = 60;                       // the minigun's count ends on its 60th call
constexpr auto kMinigunBound = std::chrono::seconds(5);  // from the press
constexpr int  kPistolPresses = 40;                      // one press and release per tick
constexpr auto kRocketBound = std::chrono::seconds(20);  // from the rocket leg's start (host: from the shot)
constexpr size_t kMaxSeen = 32;

// The watch: registered once a session, retried each second; its state outlives the legs.
bool              g_watched = false, g_live = false, g_dead = false;
int               g_tries = 0;
Clock::time_point g_nextWatch{};

// One run of the arm.
struct Run {
    // The fire body's calls for the gun the leg holds (null between legs), first and last.
    void*             gun = nullptr;
    int               calls = 0;
    Clock::time_point first{}, last{};
    int               presses = 0;
    bool              pressed = false;  // the minigun's press has no release yet
    int               ammoBefore = -1, ammoAfter = -1;
    // The host's rocket: its element id once it has one, and whether its PropSpawn went out; the spawn record is armed
    // for the leg.
    uint32_t eid = 0;
    bool     expressed = false, armed = false;
    // The client's look at what the host's rocket does there, taken from the arm's first tick on: the blasts it had
    // applied then, every distinct rocket seen since, and whether a blast has been applied.
    bool                               looking = false, blast = false;
    uint32_t                           applied0 = 0;
    std::vector<ue_wrap::CachedObjRef> seen;
    std::vector<void*>                 scan;
};
Run g_run;

uint32_t Applied() {
    const ES::Counters c = ES::GetCounters();
    return c.applied[0] + c.applied[1] + c.applied[2];
}

// The fire body's POST: a call counts only when its object is the gun the leg holds.
void OnFirePost(const SG::Call& c) {
    if (!g_run.gun || c.object != g_run.gun) return;
    const Clock::time_point now = Clock::now();
    if (g_run.calls++ == 0) g_run.first = now;
    g_run.last = now;
}

// Registered under the install policy of the drill's other watch: a refused registration is retried each second, 30
// times, then the watch is dead for good; the name resolves on the game thread.
void EnsureWatch() {
    if (g_dead || g_live) return;
    if (!g_watched && Clock::now() >= g_nextWatch) {
        g_nextWatch = Clock::now() + kRetry;
        g_watched = SG::WatchName(kRowShotsFire, kTag, nullptr, &OnFirePost);
        if (!g_watched && ++g_tries >= kTries) {
            g_dead = true;
            Warn("source shots: the fire-body watch was refused %d times", kTries);
            return;
        }
    }
    if (!g_watched) return;
    SG::ResolvePendingNames();
    if (!SG::NameWatchSettled(kRowShotsFire, kTag)) return;
    if (SG::NameWatchLive(kRowShotsFire, kTag)) {
        g_live = true;
        return;
    }
    g_dead = true;
    Warn("source shots: the fire-body watch settled dead, so no call can be counted");
}

// The client's look: every tick of the arm, so a rocket the host fires while this peer is still on its own legs is
// seen. A rocket that stands here is the host's prop crossing (this peer fires none), counted once by identity.
void Look() {
    Run& g = g_run;
    if (g_src.phase == SP::Done || g.blast) return;
    if (!g.looking) {
        g.looking = true;
        g.applied0 = Applied();
    }
    g.scan.clear();
    Count(kRocketCls, true, &g.scan);
    for (void* a : g.scan) {
        bool known = false;
        for (const ue_wrap::CachedObjRef& q : g.seen) known = known || q.Is(a);
        if (known || g.seen.size() >= kMaxSeen) continue;
        ue_wrap::CachedObjRef ref;
        ref.Set(a);
        g.seen.push_back(ref);
    }
    if (Applied() > g.applied0) g.blast = true;
}

// A leg's own fields back to nothing; the look and the watch are the arm's.
void ResetLeg() {
    Run& g = g_run;
    g.gun = nullptr;
    g.calls = 0;
    g.first = g.last = Clock::time_point{};
    g.presses = 0;
    g.pressed = false;
    g.ammoBefore = g.ammoAfter = -1;
    g.eid = 0;
    g.expressed = false;
}

const char* YesNo(bool v) { return v ? "yes" : "no"; }

// The gun's count ends: the minigun's hold is released, the ammo read, and the leg goes to its line.
void FinishGun(const LegDef& d, void* held, void* player) {
    Run& g = g_run;
    if (d.kind == Kind::ShotsMinigun) {
        if (!CallHandVerb(held, player, L"playerHandRelease_LMB")) return Skip("playerHandRelease_LMB did not run");
        g.pressed = false;
    }
    ReadInt(held, L"ammo_primary", g.ammoAfter);
    g_src.r.fired = true;
    Enter(LStep::End);
}

}  // namespace

void ShotsPump(bool host) {
    EnsureWatch();
    if (!host) Look();
}

void ShotsBegin(const LegDef& d, bool host) {
    ResetLeg();
    if (d.kind == Kind::ShotsRocket) {
        // The client has nothing to fire: it waits for the host's rocket to cross and its blast to arrive.
        if (!host) return Enter(LStep::Birth);
        coop::host_spawn_watcher::dev::ArmSpawnRecord(true);
        g_run.armed = true;
        return BeginItem(d);
    }
    if (g_dead) return Skip("the watch on prop_funGun_C.fireBulletPrimary is dead");
    if (!g_live) {
        if (Late(kStepBound)) Skip("the watch on prop_funGun_C.fireBulletPrimary never went live");
        return;
    }
    BeginItem(d);
}

// Blueprint prop_funGun: a gun the hand just took has no ammo (the hold record's ints are empty), so the leg writes
// ammo_primary = maxMagazine_primary as the family's rocket leg does; ammoBefore is that magazine, the count the shots
// start from. playerHandUse_LMB sets `hold`, then firePrimary runs fireBulletPrimary unless reload_primary is above 0.
void ShotsAct(const LegDef& d, void* player) {
    Run&     g = g_run;
    Reading& r = g_src.r;
    void*    held = HeldOf(player, d.cls);
    if (!held) return Skip("the held gun is gone before its first verb");
    int mag = -1;
    if (!ReadInt(held, L"maxMagazine_primary", mag) || mag <= 0) return Skip("maxMagazine_primary is unreadable or not above 0");
    if (!WriteInt(held, L"ammo_primary", mag)) return Skip("ammo_primary could not be written");
    Info("source leg=%s role=%s ammo set to %d (the reload's value)", d.name, RoleName(g_src.host), mag);
    ReadFloat(held, L"reload_primary", r.reload);
    ReadInt(held, L"ammo_primary", g.ammoBefore);
    if (r.reload > 0.f) return Skip("reload_primary is above 0, so firePrimary returns");
    if (g.ammoBefore <= 0) return Skip("ammo_primary is 0, so firePrimary only clicks");
    g.gun = held;
    g_src.verbAt = Clock::now();
    if (d.kind == Kind::ShotsMinigun) {
        if (!CallHandVerb(held, player, L"playerHandUse_LMB")) return Skip("playerHandUse_LMB did not run");
        g.pressed = true;
    }
    Enter(LStep::ShotsFire);
}

void ShotsFire(const LegDef& d, void* player) {
    Run&  g = g_run;
    void* held = HeldOf(player, d.cls);
    if (!held || held != g.gun) return Skip("the gun left the hand during its count");
    if (d.kind == Kind::ShotsMinigun) {
        int ammo = 1;
        // A magazine that runs dry ends the count short: a fact the line records, not a failure.
        const bool dry = ReadInt(held, L"ammo_primary", ammo) && ammo <= 0;
        if (g.calls >= kMinigunCalls || dry) return FinishGun(d, held, player);
        if (Past(g_src.verbAt, kMinigunBound)) {
            CallHandVerb(held, player, L"playerHandRelease_LMB");
            g.pressed = false;
            std::snprintf(g_src.r.skipText, sizeof(g_src.r.skipText), "the minigun made %d of %d calls within %lld s",
                          g.calls, kMinigunCalls,
                          static_cast<long long>(std::chrono::duration_cast<std::chrono::seconds>(kMinigunBound).count()));
            return Skip(g_src.r.skipText);
        }
        return;
    }
    // The pistol is clicked: a press and its release on each tick, so a call is one per press or fewer when the gun's
    // bulletReload gates it.
    ++g.presses;
    if (!CallHandVerb(held, player, L"playerHandUse_LMB") || !CallHandVerb(held, player, L"playerHandRelease_LMB"))
        return Skip("a pistol hand verb did not run");
    if (g.presses >= kPistolPresses) FinishGun(d, held, player);
}

void ShotsBirth(bool host) {
    Run&     g = g_run;
    Reading& r = g_src.r;
    if (!host) {
        if (g.blast) {
            r.birth = true;
            r.rocketMax = static_cast<int>(g.seen.size());
            return Enter(LStep::End);
        }
        if (Late(kRocketBound)) {
            std::snprintf(r.skipText, sizeof(r.skipText), "no ExplosionSpawn reached the client within %lld s (rockets seen %d)",
                          static_cast<long long>(std::chrono::duration_cast<std::chrono::seconds>(kRocketBound).count()),
                          static_cast<int>(g.seen.size()));
            Skip(r.skipText);
        }
        return;
    }
    g_scan.clear();
    r.rocketMax = (std::max)(r.rocketMax, Count(kRocketCls, true, &g_scan));
    if (!r.track.Raw() && !g_scan.empty()) Track(g_scan[0]);
    // The rocket's element id appears when host_spawn_watcher expresses the birth; its PropSpawn has gone out when the
    // session's spawn record holds that id.
    if (void* a = r.track.Get()) {
        if (g.eid == 0) g.eid = static_cast<uint32_t>(coop::prop_element_tracker::GetPropElementIdForActor(a));
    }
    if (g.eid != 0 && !g.expressed) g.expressed = coop::host_spawn_watcher::dev::SpawnSent(g.eid);
    if (BirthSeen(true)) {
        r.birth = true;
        r.ms = Since(g_src.verbAt);
        return Enter(LStep::End);
    }
    if (Past(g_src.verbAt, kRocketBound)) {
        std::snprintf(r.skipText, sizeof(r.skipText), "no blast captured within %lld s of the shot (rockets seen %d, expressed %s)",
                      static_cast<long long>(std::chrono::duration_cast<std::chrono::seconds>(kRocketBound).count()),
                      r.rocketMax, YesNo(g.expressed));
        Skip(r.skipText);
    }
}

void EmitShots(const LegDef& d, bool host) {
    const Run&     g = g_run;
    const Reading& r = g_src.r;
    if (d.kind == Kind::ShotsRocket) {
        if (host) Info("MEASURE shots_host_rocket fired=%s rocketExpressed=%s", YesNo(r.fired), YesNo(g.expressed));
        else Info("MEASURE shots_host_rocket crossedAsProp=%s rocketsSeen=%d blastSeen=%s", YesNo(!g.seen.empty()),
                  static_cast<int>(g.seen.size()), YesNo(g.blast));
        return;
    }
    long long spanMs = 0;
    if (g.calls >= 2)
        spanMs = static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(g.last - g.first).count());
    char rate[24] = "none";
    if (g.calls >= 2 && spanMs > 0) std::snprintf(rate, sizeof(rate), "%.1f", (g.calls - 1) * 1000.0 / static_cast<double>(spanMs));
    if (d.kind == Kind::ShotsMinigun)
        Info("MEASURE shots_rate gun=minigun calls=%d spanMs=%lld ratePerS=%s ammoBefore=%d ammoAfter=%d", g.calls, spanMs,
             rate, g.ammoBefore, g.ammoAfter);
    else
        Info("MEASURE shots_rate gun=pistol presses=%d calls=%d spanMs=%lld ratePerS=%s ammoBefore=%d ammoAfter=%d",
             g.presses, g.calls, spanMs, rate, g.ammoBefore, g.ammoAfter);
}

// The leg's put-back: a minigun still held down is released (the leg may have ended on a refused verb or a disconnect),
// the counted gun is forgotten, and the host's spawn record is disarmed.
void CleanupShots(const LegDef& d, bool /*host*/) {
    if (!IsShots(d.kind)) return;
    Run& g = g_run;
    if (g.pressed) {
        void* player = coop::players::Registry::Get().Local();
        if (void* held = HeldOf(player, d.cls)) CallHandVerb(held, player, L"playerHandRelease_LMB");
        g.pressed = false;
    }
    g.gun = nullptr;
    if (g.armed) {
        coop::host_spawn_watcher::dev::ArmSpawnRecord(false);
        g.armed = false;
    }
}

void ShotsFinish(bool host, int measured, int legs) {
    if (measured == legs) Info("%s DONE PASS arm=source_shots measured=%d", RoleName(host), measured);
    else Warn("ABANDONED INVALID %s arm=source_shots measured=%d of %d", RoleName(host), measured, legs);
}

void ShotsReset() {
    if (g_run.armed) coop::host_spawn_watcher::dev::ArmSpawnRecord(false);
    g_run = Run{};
}

}  // namespace coop::dev::explosion_drill::detail
