// coop/dev/erie_drill_host.cpp -- the host's half of the Erie drill's arms that judge what a client sees: mirror, join,
// join-drag and saved. The other half is erie_drill_client.cpp. See coop/dev/erie_drill.h.
//
// It lays an Erie hold (join-drag: an Erie's drag) ahead of its player and names what stands to the client once its element
// id stands. The join arms lay before any client is in, so that the Erie stands at the join. saved: the birth catch is
// left without the hold's row, the Erie stands with no element, and the walk of the standing ones is run over it again; the
// client is told its element id, or with none left to judge what it holds.

#include "erie_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/erie_sync.h"   // the walk of the standing Eries, run again by the saved arm
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/host_world_settle.h"

namespace coop::dev::erie_drill::detail {

namespace {

enum class HS { Start, WaitStanding, WaitWalked, WaitNamed, WaitSlot, WaitVerdict };
HS g_h = HS::Start;
uint32_t g_eid = 0;
Wait g_wait;

bool Drag() { return CurrentArm() == Arm::JoinDrag; }
bool Joins() { return CurrentArm() != Arm::Mirror; }
bool Saved() { return CurrentArm() == Arm::Saved; }

void Go(HS s) {
    g_h = s;
    g_wait.Start();
}

}  // namespace

void LookHostTick(coop::net::Session& s) {
    switch (g_h) {
    case HS::Start:
        if (!coop::players::Registry::Get().Local() || !coop::host_world_settle::Settled()) return;
        if (!Joins() && !HostMayStart(s)) return;
        if (Saved() && !coop::config::ResolveFlag(coop::config_registry::rows::erie_birth_unlisted))
            return Invalid("the saved arm needs erie_birth_unlisted on the host");
        if (Drag()) {
            if (!LayDrag()) return Invalid("the Erie drag could not be laid");
        } else if (!LayProp(L"prop_erieHold_C")) {
            return Invalid("the Erie hold did not spawn");
        }
        Fact("laid an Erie %s ahead", Drag() ? "drag" : "hold");
        Go(Saved() ? HS::WaitStanding : HS::WaitNamed);
        return;
    case HS::WaitStanding: {
        const Counted n = CountLiving();
        if (!n.all) {
            g_wait.Late("the laid hold's Erie never stood");
            return;
        }
        if (n.unnamed != n.all) return Invalid("the host's Erie was named at its birth: it does not stand as a save load's does");
        coop::erie_sync::dev::WalkAgain();
        Fact("it stands with no element; the walk of the standing ones is owed again");
        Go(HS::WaitWalked);
        return;
    }
    case HS::WaitWalked: {
        if (!coop::erie_sync::dev::Walked()) {
            g_wait.Late("the host's walk of the standing Eries never ran");
            return;
        }
        const Counted n = CountLiving();
        if (!n.all) return Invalid("the host's Erie is gone before the walk could be judged");
        g_eid = n.eid;   // 0 when the walk named nothing
        Fact("after the walk it stands as eid %u", g_eid);
        Go(HS::WaitSlot);
        return;
    }
    case HS::WaitNamed: {
        const Counted n = Drag() ? CountDrags() : CountLiving();
        if (!n.eid) {
            g_wait.Late("nothing with an element id stood where it was laid");
            return;
        }
        g_eid = n.eid;
        Fact("it stands as eid %u", g_eid);
        Go(HS::WaitSlot);
        return;
    }
    case HS::WaitSlot:
        if (!HostMayStart(s)) {
            // A join arm's client is launched only once the host is up, and boots and joins before this.
            g_wait.Late("the client's world never became whole", Joins() ? kBoundMs * 4 : kBoundMs);
            return;
        }
        Say(s, g_eid ? kData | g_eid : kGo);
        Fact("told the client of the host's one, eid %u", g_eid);
        Go(HS::WaitVerdict);
        return;
    case HS::WaitVerdict:
        g_wait.Late("the client never said its verdict");
        return;
    }
}

}  // namespace coop::dev::erie_drill::detail
