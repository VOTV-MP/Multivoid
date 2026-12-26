// coop/dev/end_drill_trash.cpp -- see coop/dev/end_drill.h: the host's rain clump legs. One clump is ended by its
// lifespan while it falls with its carry open; then twenty are left to land, and the trash channel's end handler must
// close none of their carries.

#include "end_drill_detail.h"  // co-located private header (src tree, not include/)

#include "coop/dev/end_red.h"
#include "coop/element/mirror_managers.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/props/prop_element_tracker.h"
#include "coop/props/trash_channel.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <windows.h>

#include <vector>

namespace coop::dev::end_drill::detail {
namespace {

namespace E  = ue_wrap::engine;
namespace ER = coop::dev::end_red;
namespace TC = coop::trash_channel;

constexpr int    kLandings = 20;
constexpr size_t kTrackCap = 256;

struct Tracked {
    uint32_t eid;
    bool     landed;
};

ue_wrap::CachedObjRef g_rain;
std::vector<Tracked>  g_tracked;
int      g_landed = 0;
uint32_t g_closed = 0;   // a tracked clump's eid whose carry the end handler closed though it lives on; 0 = none

// Told as the handler closes a carry. A clump the game consumed is over, and its close is right.
void OnEndClose(uint32_t eid) {
    for (size_t i = 0; i < g_tracked.size(); ++i) {
        if (g_tracked[i].eid != eid) continue;
        if (TC::LiveActorOf(eid)) g_closed = eid;
        else g_tracked.erase(g_tracked.begin() + static_cast<ptrdiff_t>(i));
        return;
    }
}

bool Rain() {
    if (g_rain.Get()) return true;
    g_rain.Set(SpawnRain());
    if (g_rain.Get()) return true;
    Invalid("the flesh rain did not spawn");
    return false;
}

// The leg's clump as it was picked: falling, its carry open, no land under way.
bool StillFalls(const Leg& leg) {
    return leg.actor.Get() && TC::IsCarrying(leg.eid) && !TC::HasPendingSettle(leg.eid) &&
           TC::LiveActorOf(leg.eid) == leg.raw && Falling(leg.raw);
}

bool LivePile(uint32_t eid) {
    void* const a = TC::LiveActorOf(eid);
    return a && ue_wrap::prop::IsChipPile(a);
}

void JudgeClump(Leg& leg, uint32_t result) {
    const bool stands = (result & kStandsBit) != 0;
    const uint32_t told = result >> kCountShift;
    if (leg.control) {
        if (!stands || !leg.held)
            return Fail("the check is blind: clump (with the handler muted the guest's copy stands=%d, the carry is "
                        "open=%d)", stands ? 1 : 0, leg.held ? 1 : 0);
        // The lane's own reset of the row, and the destroy its handler would have told.
        TC::ForgetEid(leg.eid);
        coop::net::PropDestroyPayload gone{};
        gone.elementId = leg.eid;
        Sess()->SendPropDestroy(gone);
        return;
    }
    if (leg.held) return Fail("the carry of clump eid %u is still open on the host after its end", leg.eid);
    if (stands) return Fail("the guest's copy of the clump stands after its end was told");
    if (told != 1) Fail("the guest had received %u PropDestroy for eid %u by the marker, not one", told, leg.eid);
}

// The clumps the host streams now join the tracked ones; a tracked one that is a settled pile has landed.
void TrackLandings(Leg& leg) {
    static void* found[1024];
    const size_t n = Clumps(found, 1024);
    for (size_t i = 0; i < n && g_tracked.size() < kTrackCap; ++i) {
        const coop::element::ElementId id = coop::prop_element_tracker::GetPropElementIdForActor(found[i]);
        if (id == coop::element::kInvalidId || !TC::IsCarrying(id)) continue;
        bool known = false;
        for (const Tracked& t : g_tracked) known = known || t.eid == static_cast<uint32_t>(id);
        if (!known) g_tracked.push_back(Tracked{static_cast<uint32_t>(id), false});
    }
    for (Tracked& t : g_tracked) {
        if (t.landed || g_landed >= kLandings || TC::IsCarrying(t.eid) || TC::HasPendingSettle(t.eid) ||
            !LivePile(t.eid))
            continue;
        t.landed = true;
        ++g_landed;
        leg.since = ::GetTickCount64();   // each landing is the step's progress
    }
}

}  // namespace

bool ClumpTick(Leg& leg) {
    Word w{};
    uint32_t v = 0;
    switch (leg.step) {
    case 0:
        if (Rain()) Step(leg, 1, "a falling clump with its carry open");
        return false;
    case 1: {
        uint32_t eid = 0;
        void* const clump = PickClump(/*carried=*/true, eid);
        if (!clump) return false;
        Take(leg, clump);
        leg.eid = eid;
        Send(Word::kClumpMade, eid);
        Step(leg, 2, "the guest's copy of the clump");
        return false;
    }
    case 2:
        if (!StillFalls(leg)) Remake(leg, "the clump landed before its leg");
        else if (NextWord(w, v) && w == Word::kStands && v == leg.eid) Step(leg, 3, "the end");
        return false;
    case 3:
        if (!StillFalls(leg)) {
            Remake(leg, "the clump landed before its leg");
            return false;
        }
        Watch(leg.raw);
        if (leg.control) ER::Set(ER::Red::Prop, leg.raw);
        if (!E::SetActorLifeSpan(leg.raw, kLifeS)) {
            Invalid("the clump could not be ended");
            return false;
        }
        Step(leg, 4, "the clump's end of play");
        return false;
    case 4: {
        void* const now = TC::LiveActorOf(leg.eid);
        if (TC::HasPendingSettle(leg.eid) || (now && now != leg.raw)) {
            Remake(leg, "the clump landed under its lifespan");
            return false;
        }
        if (!EndSeen()) return false;
        // With the handlers muted the scan of dead elements may tell this destroy: the guest's copy would be gone by it.
        if (leg.control && !coop::element::PropMirrors().Get(leg.eid)) {
            Remake(leg, "the reaper took the ended clump before its judge");
            return false;
        }
        leg.held = TC::IsCarrying(leg.eid);
        Send(Word::kClumpJudge, leg.eid);
        Step(leg, 5, "the guest's judgement");
        return false;
    }
    case 5:
        if (!NextWord(w, v) || w != Word::kResult) return false;
        JudgeClump(leg, v);
        return !Ended();
    default:
        return false;
    }
}

bool RepileTick(Leg& leg) {
    Word w{};
    uint32_t v = 0;
    switch (leg.step) {
    case 0:
        if (void* const old = g_rain.Get()) E::DestroyActor(old);
        g_rain.Reset();
        if (!Rain()) return false;
        ResetRepile();
        TC::dev::SetEndCloseObserver(&OnEndClose);
        Step(leg, 1, "twenty rain clumps landing as piles");
        return false;
    case 1:
        TrackLandings(leg);
        if (g_closed) {
            Fail("the handler closed the carry of clump eid %u, whose element names a live actor", g_closed);
            return false;
        }
        if (g_landed >= kLandings) Step(leg, 2, "the piles");
        return false;
    case 2:
        for (const Tracked& t : g_tracked) {
            if (!t.landed) continue;
            if (!LivePile(t.eid)) {
                Fail("the landed clump eid %u is not a live pile on the host", t.eid);
                return false;
            }
            Send(Word::kPile, t.eid);
        }
        Send(Word::kPileJudge);
        Step(leg, 3, "the guest's judgement");
        return false;
    case 3:
        if (!NextWord(w, v) || w != Word::kResult) return false;
        if (v >> kCountShift) {
            Fail("%u of the %d landed clumps are not live piles on the guest", v >> kCountShift, kLandings);
            return false;
        }
        TC::dev::SetEndCloseObserver(nullptr);
        UE_LOGI("end-drill: %d rain clumps landed as piles, on both peers", kLandings);
        return true;
    default:
        return false;
    }
}

void ResetRepile() {
    g_tracked.clear();
    g_landed = 0;
    g_closed = 0;
    TC::dev::SetEndCloseObserver(nullptr);
}

}  // namespace coop::dev::end_drill::detail
