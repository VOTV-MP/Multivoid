// coop/dev/end_drill_alone.cpp -- see coop/dev/end_drill.h: the arm of a host with no guest. A creature, a rain clump, an
// eye, a hook, a prop and a burst of props are ended by their lifespans, one after the other; no lane's table may still
// hold one, and the player stays at the controls. A thousand props ended at once say what their drain costs, with no
// verdict. With no peer the trash channel opens no carry for a clump and the hook lane takes no hook, so
// those two legs can only say that nothing is held; each says in the log what was held before the end.

#include "end_drill_detail.h"  // co-located private header (src tree, not include/)

#include "coop/creatures/npc_sync.h"
#include "coop/creatures/owner_entity_sync.h"
#include "coop/dev/hook_plant.h"
#include "coop/dev/set_clock.h"
#include "coop/element/mirror_managers.h"
#include "coop/element/npc.h"
#include "coop/items/hook_sync.h"
#include "coop/net/session.h"
#include "coop/props/prop_element_tracker.h"
#include "coop/props/registry_reaper.h"
#include "coop/session/host_world_settle.h"
#include "coop/props/trash_channel.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <windows.h>

namespace coop::dev::end_drill::detail {
namespace {

namespace E  = ue_wrap::engine;
namespace HD = coop::hook_sync::dev;
namespace OD = coop::owner_entity_sync::dev;
namespace TC = coop::trash_channel;

constexpr uint64_t kBoundMs = 90000;       // a step whose event never comes says INVALID after this
constexpr uint64_t kWorldBoundMs = 180000;  // and so does a world that never comes up

enum class Thing : uint8_t { Npc, Clump, Eye, Hook, Prop, Burst, Cost, World };
constexpr const char* kNames[] = {"npc", "clump", "eyer", "hook", "prop", "burst", "cost"};

Thing    g_thing = Thing::Npc;
Leg      g_leg;
uint64_t g_first = 0;
bool     g_started = false;
ue_wrap::CachedObjRef g_rain;
uint64_t g_scans = 0, g_episodes = 0;   // the scan's counts a prop and a burst are judged against

void Next() {
    UE_LOGI("end-drill: alone, leg %s passed", kNames[static_cast<int>(g_thing)]);
    g_thing = static_cast<Thing>(static_cast<int>(g_thing) + 1);
    g_leg = Leg{};
    g_leg.since = ::GetTickCount64();
}

// The thing made is ended by its lifespan, and the step after waits for the drain.
void End(void* actor, int step) {
    Watch(actor);
    if (!E::SetActorLifeSpan(actor, kLifeS)) return Invalid("alone: the thing could not be ended");
    Step(g_leg, step, "its end of play");
}

void Npc(void* me) {
    if (g_leg.step == 0) {
        void* const creature = SpawnCreature(me);
        if (!creature) return Invalid("alone: the creature did not spawn");
        Take(g_leg, creature);
        return Step(g_leg, 1, "the creature's element id");
    }
    if (g_leg.step == 1) {
        if (!g_leg.actor.Get()) return Remake(g_leg, "the creature ended before its leg");
        const coop::element::ElementId eid = coop::npc_sync::GetNpcIdForActor(g_leg.raw);
        if (eid == coop::element::kInvalidId) return;
        g_leg.eid = static_cast<uint32_t>(eid);
        UE_LOGI("end-drill: alone, the creature lane holds eid %u before the end", g_leg.eid);
        return End(g_leg.raw, 2);
    }
    if (!EndSeen()) return;
    coop::element::Npc* const el = coop::element::NpcMirrors().Get(g_leg.eid);
    if ((el && el->GetActor() == g_leg.raw) || coop::npc_sync::GetNpcIdForActor(g_leg.raw) != coop::element::kInvalidId)
        return Fail("alone: the creature lane still holds eid %u", g_leg.eid);
    Next();
}

void Clump() {
    if (g_leg.step == 0) {
        if (!g_rain.Get()) g_rain.Set(SpawnRain());
        if (!g_rain.Get()) return Invalid("alone: the flesh rain did not spawn");
        return Step(g_leg, 1, "a falling clump with its carry open");
    }
    if (g_leg.step == 1) {
        uint32_t eid = 0;
        void* const clump = PickClump(/*carried=*/true, eid);
        if (!clump) return;
        if (!HearClass(ue_wrap::prop::GarbageClumpClass())) return Invalid("alone: the clumps' ends are not heard");
        Take(g_leg, clump);
        g_leg.eid = eid;
        UE_LOGI("end-drill: alone, the clump's eid is %u, its carry open=%d before the end", eid,
                eid && TC::IsCarrying(eid) ? 1 : 0);
        return End(clump, 2);
    }
    if (!EndSeen()) return;
    if (g_leg.eid && TC::IsCarrying(g_leg.eid))
        return Fail("alone: the trash channel still holds a carry for clump eid %u", g_leg.eid);
    Next();
}

void Eye(void* me) {
    if (g_leg.step == 0) {
        if (!coop::dev::set_clock::ApplyTimeFraction(kNight)) return Invalid("the clock could not be set to night");
        void* const eye = SpawnEye(me);
        if (!eye) return Invalid("alone: the eye did not spawn");
        Take(g_leg, eye);
        return Step(g_leg, 1, "the eye's row");
    }
    if (g_leg.step == 1) {
        if (!g_leg.actor.Get()) return Remake(g_leg, "the eye ended before its leg");
        g_leg.seq = OD::OwnedSeq(g_leg.raw);
        if (!g_leg.seq) return;
        UE_LOGI("end-drill: alone, the owner lane holds the eye as %u before the end", g_leg.seq);
        return End(g_leg.raw, 2);
    }
    if (!EndSeen() || OD::OwnedPending(g_leg.seq)) return;
    if (OD::OwnedHeld(g_leg.seq)) return Fail("alone: the owner lane still holds the ended eye");
    Next();
}

void Hook(void* me) {
    if (g_leg.step == 0) {
        void* const cup = SpawnCup(Beside(me, 150.f, 0.f, 40.f));
        if (!cup) return Invalid("alone: the cup for the hook did not spawn");
        g_leg.other = cup;
        const char* note = "";
        void* const hook = coop::dev::hook_plant::Plant(me, cup, &note);
        if (!hook) return Invalid("alone: the hook was not planted: %s", note);
        Take(g_leg, hook);
        UE_LOGI("end-drill: alone, the hook lane holds %zu own hook(s) before the end", HD::OwnedCount());
        return End(hook, 1);
    }
    if (!EndSeen()) return;
    if (HD::OwnedCount()) return Fail("alone: the hook lane still holds a row");
    coop::dev::hook_plant::Release(me, nullptr);   // the field the item wrote
    E::DestroyActor(g_leg.other);
    Next();
}

void Prop(void* me) {
    if (g_leg.step == 0) {
        void* const prop = SpawnCup(Beside(me, 200.f, 0.f, 40.f));
        if (!prop) return Invalid("alone: the prop did not spawn");
        Take(g_leg, prop);
        return Step(g_leg, 1, "the prop's element id");
    }
    if (g_leg.step == 1) {
        if (!g_leg.actor.Get()) return Remake(g_leg, "the prop ended before its leg");
        const coop::element::ElementId eid = coop::prop_element_tracker::GetPropElementIdForActor(g_leg.raw);
        if (eid == coop::element::kInvalidId) return;
        g_leg.eid = static_cast<uint32_t>(eid);
        g_scans = coop::registry_reaper::dev::ScanCount();
        return End(g_leg.raw, 2);
    }
    if (!EndSeen()) return;
    coop::element::Prop* const el = coop::element::PropMirrors().Get(g_leg.eid);
    if (el && el->GetActor() == g_leg.raw) return Fail("alone: the element table still holds the ended prop");
    // Gone, but a scan ran since the end: it, not the end's handler, may have taken the element.
    if (coop::registry_reaper::dev::ScanCount() != g_scans)
        return Remake(g_leg, "a scan of dead elements may have taken the ended prop");
    Next();
}

// The burst of the leg's size, ended in one tick. The cost burst only says its drain's time.
void Burst(void* me, int count) {
    namespace RD = coop::registry_reaper::dev;
    if (g_leg.step == 0) {
        if (!MakeBurst(me, count)) return Invalid("alone: a prop of the burst did not spawn");
        return Step(g_leg, 1, "the burst's element ids");
    }
    if (g_leg.step == 1) {
        if (!BurstStands()) {
            DropBurst();
            return Remake(g_leg, "a prop of the burst ended before its leg");
        }
        if (!BurstEnrolled()) return;
        g_episodes = RD::PurgeEpisodesBegun();
        if (!EndBurst()) return Invalid("alone: the burst could not be ended");
        return Step(g_leg, 2, "the burst's ends of play");
    }
    if (g_leg.step == 2) {
        if (!BurstEnded()) return;
        UE_LOGI("end-drill: alone, the drain that handed out %d ends took %.2f ms", count, BurstMs());
        if (count != kBurst) return Next();
        g_scans = RD::ScanCount();
        return Step(g_leg, 3, "a scan after the ends");
    }
    if (RD::ScanCount() == g_scans) return;
    if (BurstHeld()) return Fail("alone: the element table still holds %d of the ended burst", BurstHeld());
    if (RD::PurgeEpisodesBegun() != g_episodes) return Fail("alone: a burst of announced ends read as a purge");
    Next();
}

}  // namespace

void AloneTick() {
    coop::net::Session* const s = Sess();
    if (s->connected()) return Invalid("a guest is in: the alone arm wants none");
    const uint64_t now = ::GetTickCount64();
    void* const me = Me();
    if (!g_started) {
        if (!g_first) g_first = now;
        // The creature lane finds its spawn functions a few ticks after the host's world stands.
        coop::npc_sync::DevSpawnRefs refs;
        if (!me || !coop::host_world_settle::Settled() || !coop::npc_sync::GetDevSpawnRefs(refs)) {
            if (now - g_first > kWorldBoundMs) Invalid("alone: the host's world or the creature lane did not come up");
            return;
        }
        g_started = true;
        g_leg.since = now;
    }
    if (g_thing == Thing::World) {
        if (!me) return Fail("alone: the player is not at the controls after the ends");
        // With no peer the hook lane takes no hook, so that one had no row to lose.
        return Pass("alone: the creature's row, the clump's carry, the eye's row and the props' elements went with "
                    "their ends, a hook ended unheld, and the player stands at the controls");
    }
    if (!me) return Fail("alone: the player is not at the controls");
    switch (g_thing) {
    case Thing::Npc:   Npc(me); break;
    case Thing::Clump: Clump(); break;
    case Thing::Eye:   Eye(me); break;
    case Thing::Hook:  Hook(me); break;
    case Thing::Prop:  Prop(me); break;
    case Thing::Burst: Burst(me, kBurst); break;
    case Thing::Cost:  Burst(me, kCostBurst); break;
    case Thing::World: break;
    }
    if (!Ended() && g_thing != Thing::World && ::GetTickCount64() - g_leg.since > kBoundMs)
        Invalid("alone, leg %s: %s did not come", kNames[static_cast<int>(g_thing)], g_leg.what);
}

void ResetAlone() {
    g_thing = Thing::Npc;
    g_leg = Leg{};
    g_first = 0;
    g_started = false;
    g_rain.Reset();
}

}  // namespace coop::dev::end_drill::detail
