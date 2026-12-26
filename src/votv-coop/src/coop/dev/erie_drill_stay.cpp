// coop/dev/erie_drill_stay.cpp -- the Erie drill's arms that judge the host's Erie with no guest: leave and alone. See
// coop/dev/erie_drill.h.
//
// The host lays an Erie hold. leave: the Erie is named to the client, which leaves once it sees the mirror; then the host
// feeds its Erie a cheese. alone: no client ever; the host feeds its Erie. The feed is the Erie's own playerUsedOn with the
// host's player and hand, which ends the held food inside the call.

#include "erie_drill_detail.h"

#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "harness/session_runtime.h"

#include "ue_wrap/core/game_thread.h"

namespace coop::dev::erie_drill::detail {

namespace {

enum class HS { Start, WaitErie, WaitSlot, WaitGone, Feed };
HS g_h = HS::Start;
uint32_t g_hostEid = 0;
Wait g_hostWait;

enum class CSt { WaitReady, WaitWord, WaitMirror, Left };
CSt g_c = CSt::WaitReady;
Wait g_clientWait;

bool Leaves() { return CurrentArm() == Arm::Leave; }

void HostGo(HS s) {
    g_h = s;
    g_hostWait.Start();
}

void ClientGo(CSt s) {
    g_c = s;
    g_clientWait.Start();
}

// The host's Erie eats the host's cheese. It is found as the one that stands, not by its element: the creature lane lets its
// elements go with the last guest and names the standing creatures again at the next join.
void Feed() {
    const int all = CountLiving().all;
    if (all == 0) return Fail("the host's Erie is gone");
    void* const erie = all == 1 ? TheLiving() : nullptr;
    if (!erie) return Invalid("%d living Eries stand here, not the one the hold became", all);
    bool eaten = false;
    if (const char* const why = HostFeeds(erie, eaten)) return Invalid("%s", why);
    if (!eaten) return Fail("the host's Erie did not eat the host's cheese");
    Pass(Leaves() ? "the last guest left, and the host's Erie stands and eats the host's cheese"
                  : "with no guest ever, the hold became an Erie and it eats the host's cheese");
}

}  // namespace

void StayHostTick(coop::net::Session& s) {
    switch (g_h) {
    case HS::Start:
        if (!coop::players::Registry::Get().Local() || !coop::host_world_settle::Settled()) return;
        if (Leaves() && !HostMayStart(s)) return;
        if (!LayProp(L"prop_erieHold_C")) return Invalid("the Erie hold did not spawn");
        Fact("laid an Erie hold ahead");
        HostGo(HS::WaitErie);
        return;
    case HS::WaitErie: {
        const Counted n = CountLiving();
        if (!n.eid) {
            g_hostWait.Late("no living Erie with an element id stood where the hold was laid");
            return;
        }
        g_hostEid = n.eid;
        Fact("the hold's living Erie is eid %u", g_hostEid);
        HostGo(Leaves() ? HS::WaitSlot : HS::Feed);
        return;
    }
    case HS::WaitSlot:
        Say(s, kData | g_hostEid);
        Fact("named eid %u to the client", g_hostEid);
        HostGo(HS::WaitGone);
        return;
    case HS::WaitGone:
        if (s.connected()) {
            g_hostWait.Late("the guest never left");
            return;
        }
        // The pump's last-guest teardown ran before this tick's drills, or runs before the next one.
        Fact("the last guest is gone");
        HostGo(HS::Feed);
        return;
    case HS::Feed:
        return Feed();
    }
}

void StayClientTick(coop::net::Session&) {
    switch (g_c) {
    case CSt::WaitReady:
        if (!ClientMayStart()) return;
        Fact("in the host's world");
        ClientGo(CSt::WaitWord);
        return;
    case CSt::WaitWord:
        if (!NamedEid()) {
            g_clientWait.Late("the host never named its Erie", kBoundMs * 2);
            return;
        }
        ClientGo(CSt::WaitMirror);
        return;
    case CSt::WaitMirror:
        if (!MirrorOf(NamedEid(), kErieType)) {
            g_clientWait.Late("the host's Erie never stood here as a mirror");
            return;
        }
        Fact("the host's Erie stands here; leaving");
        g_c = CSt::Left;
        // Posted: the session's end tears the pump down, so it runs after this tick.
        ue_wrap::game_thread::Post([] {
            auto& session = harness::session_runtime::Session();
            if (session.running()) coop::net_pump::FleeAfterGameTravel(session, "erie drill: the last guest leaves");
        });
        return;
    case CSt::Left:
        return;
    }
}

}  // namespace coop::dev::erie_drill::detail
