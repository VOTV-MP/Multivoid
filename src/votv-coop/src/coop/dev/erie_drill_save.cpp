// coop/dev/erie_drill_save.cpp -- the Erie drill's join-own-save arm: does a joiner keep the Eries of its own loaded save
// out of the host's world. See coop/dev/erie_drill.h.
//
// The host lays two holds before the joiner's save is cut, so that save holds two Eries. After the cut the host ends one,
// and the drag its death leaves, so it stands with one. The client judges once it is in the host's world: its game was
// refused both births of its save load, and only the host's Erie stands.

#include "erie_drill_detail.h"

#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/host_world_settle.h"
#include "coop/world/shared_births.h"

#include "ue_wrap/engine/engine_pawn.h"   // DestroyActor
#include "ue_wrap/world/world_instances.h"

namespace coop::dev::erie_drill::detail {

namespace {

constexpr const wchar_t* kPlain = L"eriePlushLive_C";
constexpr int kSaved = 2;

enum class HS { Start, WaitNamed, WaitCut, WaitWhole, WaitVerdict };
HS g_h = HS::Start;
Wait g_hostWait;

void HostGo(HS s) {
    g_h = s;
    g_hostWait.Start();
}

// HOST: one of its two Eries ended, and every drag an ending left. False when the Erie could not be.
bool EndOne() {
    void* found[64];
    if (ue_wrap::world_instances::Find(kPlain, found, 64) != kSaved || !ue_wrap::engine::DestroyActor(found[0]))
        return false;
    for (const wchar_t* const cls : kDrags) {
        const int got = ue_wrap::world_instances::Find(cls, found, 64);
        for (int i = 0; i < got; ++i) ue_wrap::engine::DestroyActor(found[i]);
    }
    return true;
}

enum class CSt { WaitReady, Wait, Done };
CSt g_c = CSt::WaitReady;
Wait g_clientWait;

void Judge() {
    const uint32_t refused = coop::shared_births::RefusalsOf(kPlain);
    const Counted n = CountLiving();
    g_c = CSt::Done;
    if (refused != kSaved)
        return Fail("its save load was refused %u Erie birth(s), not %d: %d stand here, %d of them its own", refused, kSaved,
                    n.all, n.unnamed);
    if (n.unnamed > 0) return Fail("%d Erie(s) of this joiner's own save stand in the host's world", n.unnamed);
    if (n.all != 1) return Invalid("%d Eries stand here, not the host's one", n.all);
    Pass("the joiner's own two Eries were not born and only the host's stands");
}

}  // namespace

void SaveHostTick(coop::net::Session& s) {
    switch (g_h) {
    case HS::Start:
        if (!coop::players::Registry::Get().Local() || !coop::host_world_settle::Settled()) return;
        if (CountLiving().all > 0) return Invalid("the host's world already holds an Erie");
        for (int i = 0; i < kSaved; ++i)
            if (!LayPropAt(L"prop_erieHold_C", kAheadCm, 200.f * static_cast<float>(i)))
                return Invalid("an Erie hold did not spawn");
        HostGo(HS::WaitNamed);
        return;
    case HS::WaitNamed: {
        if (Captured()) return Invalid("the joiner's save was cut before two Eries stood");
        const Counted n = CountLiving();
        if (n.all != kSaved || n.unnamed > 0) {
            g_hostWait.Late("two Eries with element ids never stood");
            return;
        }
        Fact("two Eries stand before the joiner's save is cut");
        return HostGo(HS::WaitCut);
    }
    case HS::WaitCut:
        if (!Captured()) {
            g_hostWait.Late("the joiner's save was never cut", kBoundMs * 4);
            return;
        }
        if (!EndOne()) return Invalid("one of the two Eries could not be ended after the cut");
        Fact("the joiner's save is cut with two Eries; one of them is ended");
        return HostGo(HS::WaitWhole);
    case HS::WaitWhole: {
        if (!HostMayStart(s)) {
            g_hostWait.Late("the client's world never became whole", kBoundMs * 4);
            return;
        }
        const Counted n = CountLiving();
        if (n.all != 1 || !n.eid || CountDrags().all > 0)
            return Invalid("%d Eries and %d drags stand on the host, not one Erie alone", n.all, CountDrags().all);
        Say(s, kData | n.eid);
        return HostGo(HS::WaitVerdict);
    }
    case HS::WaitVerdict:
        g_hostWait.Late("the client never said its verdict", kBoundMs * 2);
        return;
    }
}

void SaveClientTick(coop::net::Session&) {
    switch (g_c) {
    case CSt::WaitReady:
        if (!ClientMayStart()) return;
        g_c = CSt::Wait;
        g_clientWait.Start();
        return;
    case CSt::Wait: {
        const uint32_t eid = NamedEid();
        if (!eid || !MirrorOf(eid, kErieType)) {
            g_clientWait.Late("the host's Erie never stood here as a mirror", kBoundMs * 2);
            return;
        }
        return Judge();
    }
    case CSt::Done:
        return;
    }
}

}  // namespace coop::dev::erie_drill::detail
