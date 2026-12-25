// harness/autotest/autotest_spawner_roll_join.cpp -- TEST-ONLY: the spawner roll drill's mid-join arm.
//
// The client ticks its cone spawner in every frame from the first in which its world holds the spawner and the players
// registry its own player, until the spawner begins a birth or the world is announced ready. A roll taken there waits
// in the lane's outbox and must stand on the host after ready. With no roll before ready there is nothing to judge, and with the body
// gone past the roll's ball the host's refusal would be an honest one: both are INVALID, never FAIL.

#include "harness/autotest.h"
#include "harness/autotest/peer_signal.h"
#include "spawner_roll_drill.h"  // co-located private header
#include "harness/session_runtime.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/session/net_pump.h"
#include "coop/world/spawner_roll_intent.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <cstdint>
#include <sstream>
#include <string>
#include <vector>

namespace harness::autotest::spawner_roll {
namespace {

namespace E = ue_wrap::engine;
namespace PS = harness::autotest::peer_signal;
namespace SI = coop::spawner_roll_intent;

// A drop's ball round the body is 107 m; the client's read of its own body leaves the host's pose lag some room.
constexpr float kBallUU = 10000.f;

Roll g_early;  // the client's roll taken before ready

bool HostJoin() {
    uint64_t far0 = 0;
    OnGameThread([&] { far0 = SI::Read().refused[SI::kTooFar]; });
    PS::Mark("roll-a7-go");
    std::string text;
    if (!AwaitPeer("roll-a7-rolled", text)) return false;
    std::istringstream in(text);
    std::string cls;
    ue_wrap::FVector at{};
    if (!(in >> cls >> at.X >> at.Y >> at.Z)) {
        Invalid("the client's word of its early roll did not read: '%s'", text.c_str());
        return false;
    }
    // The client's fence, a drop too far off, is queued behind its early roll: once it is refused, that roll was served.
    if (!WaitWorld("the host judging the fence after the early roll", 60,
                   [&] { return SI::Read().refused[SI::kTooFar] > far0; }))
        return false;
    OnGameThread([&] {
        std::vector<void*> drops;
        DropsNear(Widen(cls), at, drops);
        bool made = false;
        for (void* d : drops) made = made || LifeSpanLeft(d) > 0.f;
        Check(made, "the drop a client rolled before ready stands on the host, with a lifespan");
    });
    if (Stopped()) return false;
    PS::Mark("roll-a7-done");
    return true;
}

bool ClientJoin() {
    ue_wrap::FVector me{};
    bool inBall = false;
    OnGameThread([&] {
        inBall = LocalPawn() && E::TryGetActorLocation(LocalPawn(), me) && Flat(me, g_early.at) <= kBallUU;
    });
    if (!inBall) {
        Invalid("this client's body is past the ball of its early roll");
        return false;
    }
    if (!AwaitPeer("roll-a7-go")) return false;
    // The red arm `no_intent` sends nothing, by design.
    const bool silent = coop::config::ResolveEnum(coop::config_registry::rows::spawner_roll_red) == "no_intent";
    if (!WaitWorld("the early roll leaving this client", 60, [&] { return silent || SI::Read().sent > 0; })) return false;
    OnGameThread([&] {
        coop::net::SpawnerRollIntentPayload p{
            me.X + 20000.f, me.Y, me.Z, static_cast<uint8_t>(coop::net::RollProduct::Stick), {}};
        harness::session_runtime::Session().SendReliable(coop::net::ReliableKind::SpawnerRollIntent, &p, sizeof(p));
    });
    PS::Mark("roll-a7-rolled", Narrow(g_early.cls) + " " + Text(g_early.at));
    return AwaitPeer("roll-a7-done");
}

}  // namespace

bool EarlyRollLeg() {
    // The drill's begin hook goes on after the lane's, so that it sees the births the lane refuses.
    if (!WaitWorld("the lane's spawn hook armed", 240, [] { return SI::Armed(); })) return false;
    if (!InstallInstrument()) return false;
    const ULONGLONG until = ::GetTickCount64() + 240000;
    bool got = false, ready = false;
    while (!got && !ready) {
        if (Stopped()) return false;
        if (::GetTickCount64() >= until) {
            Invalid("no roll and no ready mark within 240 s");
            return false;
        }
        OnGameThread([&] {  // a task of its own each time, so the game's frames go on between them
            ready = coop::net_pump::HasAnnouncedWorldReady();
            bool present = false;
            if (!ready && LocalPawn()) got = TickForRoll(Spawner::Cone, g_early, present);
        });
    }
    if (!got) Invalid("no roll before ready");
    return got;
}

bool JoinArm() { return IsClientRole() ? ClientJoin() : HostJoin(); }

}  // namespace harness::autotest::spawner_roll
