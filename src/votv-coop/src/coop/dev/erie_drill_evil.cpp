// coop/dev/erie_drill_evil.cpp -- the Erie drill's evil arm: does a guest hear the laugh as the host's Erie turns evil. See
// coop/dev/erie_drill.h.
//
// An Erie turns evil inside reduceRep once its `rep` is at most -100, a second later: it blows up, an evil Erie is born in
// its place, it destroys itself and then plays a laugh with no place. The host writes `rep` to -100 and runs reduceRep,
// which is no chance at all, so nothing else is forced. The client judges once the evil one stands on it as a mirror: the
// laugh played on it once. The blow is the game's own, so the Erie is laid well away from both players.

#include "erie_drill_detail.h"

#include "coop/creatures/creature_show_copy.h"  // FlatPlayed
#include "coop/net/session.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/reflection.h"

#include <string>

namespace coop::dev::erie_drill::detail {

namespace R = ue_wrap::reflection;

namespace {

constexpr float kAwayCm = 900.f;   // the hold is laid this far from the host's player
constexpr float kRepEvil = -100.f;

enum class HS { Start, WaitNamed, WaitReady, WaitTurn, WaitVerdict };
HS g_h = HS::Start;
Wait g_hostWait;
uint32_t g_hostEid = 0;

void HostGo(HS s) {
    g_h = s;
    g_hostWait.Start();
}

enum class CSt { WaitReady, WaitWord, WaitLaugh, Done };
CSt g_c = CSt::WaitReady;
Wait g_clientWait;
uint32_t g_eid = 0, g_before = 0;

void ClientGo(CSt s) {
    g_c = s;
    g_clientWait.Start();
}

void Judge() {
    void* sound = nullptr;
    const uint32_t played = coop::creature_show_copy::FlatPlayed(sound) - g_before;
    const std::wstring name = sound && R::IsLive(sound) ? R::ToString(R::NameOf(sound)) : std::wstring();
    g_c = CSt::Done;
    if (played != 1) return Fail("the laugh played %u time(s) on the guest as the evil one was bound, not once", played);
    if (name.find(L"EvilLaugh") == std::wstring::npos)
        return Fail("the sound played on the guest is %ls, not the laugh", name.c_str());
    Pass("the laugh played once on the guest as the evil one stood");
}

}  // namespace

void EvilHostTick(coop::net::Session& s) {
    switch (g_h) {
    case HS::Start:
        if (!HostMayStart(s)) return;
        if (CountLiving().all > 0) return Invalid("the host's world already holds an Erie");
        if (!LayPropAt(L"prop_erieHold_C", kAwayCm, 0.f)) return Invalid("the Erie hold did not spawn");
        HostGo(HS::WaitNamed);
        return;
    case HS::WaitNamed: {
        const Counted n = CountLiving();
        if (!n.eid) {
            g_hostWait.Late("nothing with an element id stood where it was laid");
            return;
        }
        g_hostEid = n.eid;
        Say(s, kData | g_hostEid);
        Fact("named eid %u to the client", g_hostEid);
        return HostGo(HS::WaitReady);
    }
    case HS::WaitReady: {
        if (!Heard(kReady)) {
            g_hostWait.Late("the client never bound its copy", kBoundMs * 2);
            return;
        }
        void* const erie = MirrorOf(g_hostEid, kErieType);
        if (!erie || !ue_wrap::field_io::WriteFloatProperty(erie, L"rep", kRepEvil))
            return Invalid("the host's Erie could not be made ready to turn");
        ue_wrap::ParamFrame pf(R::FindDispatchFunctionCached(R::ClassOf(erie), L"reduceRep"));
        if (!pf.valid() || !ue_wrap::Call(erie, pf)) return Invalid("the Erie's reduceRep did not run");
        Fact("the host's Erie has rep -100 and reduceRep ran");
        return HostGo(HS::WaitTurn);
    }
    case HS::WaitTurn: {
        const wchar_t* const evil[] = {kLiving[1]};
        const Counted n = CountOf(evil, 1);
        if (!n.eid) {
            g_hostWait.Late("the host's Erie never turned into an evil one with an element id");
            return;
        }
        Say(s, kData | n.eid);
        Say(s, kActed);
        Fact("it turned: the evil one is eid %u", n.eid);
        return HostGo(HS::WaitVerdict);
    }
    case HS::WaitVerdict:
        g_hostWait.Late("the client never said its verdict", kBoundMs * 2);
        return;
    }
}

void EvilClientTick(coop::net::Session& s) {
    switch (g_c) {
    case CSt::WaitReady:
        if (!ClientMayStart()) return;
        Fact("in the host's world");
        return ClientGo(CSt::WaitWord);
    case CSt::WaitWord: {
        g_eid = NamedEid();
        if (!g_eid || !MirrorOf(g_eid, kErieType)) {
            g_clientWait.Late("the host's Erie never stood here as a mirror", kBoundMs * 2);
            return;
        }
        void* sound = nullptr;
        g_before = coop::creature_show_copy::FlatPlayed(sound);
        Say(s, kReady);
        return ClientGo(CSt::WaitLaugh);
    }
    case CSt::WaitLaugh: {
        uint32_t evilEid = 0;
        if (!Heard(kActed) || !DataWord(1, evilEid) || !MirrorOf(evilEid, kErieType)) {
            g_clientWait.Late("the evil Erie never stood here as a mirror", kBoundMs * 2);
            return;
        }
        return Judge();
    }
    case CSt::Done:
        return;
    }
}

}  // namespace coop::dev::erie_drill::detail
