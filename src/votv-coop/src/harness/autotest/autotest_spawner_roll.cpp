// harness/autotest/autotest_spawner_roll.cpp -- TEST-ONLY: what a spawner's own roll bears, on two peers.
//
// Every birth comes from a spawner's own ReceiveTick. Arm 3: the host's forest drop reaches the client. Arm 2: its end
// does too. Arm 1: a client's drop is made by the host, with its sus hole after it as the fence; the hole stands 100 to
// 500 m from the client, once, stays when the host's copy ends, and a forged intent from beside its player is refused.
// Arm 4 (autotest_spawner_roll_eyes.cpp): each peer's night eyes are seen by the other. Arm 5 (..._copy.cpp): a copy of
// another player's eye decides nothing under this player's look. Arm 6 (..._judge.cpp): forged intents are refused.
// Arm 7 (..._join.cpp): a drop a client rolls while it joins is made. The run order is 7, 3, 2, 1, 4, 5, 6 and the
// first FAIL or unmeasured step ends it on both peers. The host says `spawner-roll: VERDICT`.
// Gated by VOTVCOOP_RUN_SPAWNER_ROLL; VOTVCOOP_SPAWNER_ROLL_ARMS names the arms to run (default all but 7, which is
// unmeasured when no roll can be had before ready); the folder is VOTVCOOP_CAN_DIR. Red arms:
// VOTVCOOP_SPAWNER_ROLL_RED, and for arm 5 the config row mirror_brain_red=eyer_C.

#include "harness/autotest.h"
#include "harness/autotest/peer_signal.h"
#include "spawner_roll_drill.h"  // co-located private header
#include "harness/session_runtime.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_element_tracker.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/ambient_fixture_sync.h"
#include "coop/world/spawner_roll_intent.h"
#include "ue_wrap/actors/ambient_creature.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <sstream>
#include <string>
#include <unordered_set>
#include <vector>

namespace harness::autotest {
namespace {

namespace AC = ue_wrap::ambient_creature;
namespace E = ue_wrap::engine;
namespace EL = coop::element;
namespace PS = harness::autotest::peer_signal;
namespace PT = coop::prop_element_tracker;
namespace R = ue_wrap::reflection;
namespace SI = coop::spawner_roll_intent;
namespace SR = harness::autotest::spawner_roll;
using SR::AwaitPeer;
using SR::Check;
using SR::Invalid;
using SR::OnGameThread;
using SR::WaitWorld;

struct Arms {
    bool on[8] = {};  // indexed by the arm's number
};
Arms g_arms;

// The host's drop of arm 3, ended by arm 2.
SR::Roll g_drop;
EL::ElementId g_dropEid = EL::kInvalidId;
// The client's copy of it.
ue_wrap::CachedObjRef g_dropCopy;

// The named arms; unset names all of them. False, said INVALID, for a name that is no arm or arm 2 without arm 3.
bool ReadArms() {
    const std::string text = coop::config::ReadEnv("VOTVCOOP_SPAWNER_ROLL_ARMS");
    std::istringstream in(text);
    for (std::string token; std::getline(in, token, ',');) {
        if (token.size() != 1 || std::string("1234567").find(token[0]) == std::string::npos) {
            Invalid("VOTVCOOP_SPAWNER_ROLL_ARMS names no arm: '%s'", token.c_str());
            return false;
        }
        g_arms.on[token[0] - '0'] = true;
    }
    if (text.empty())
        for (const int i : {1, 2, 3, 4, 5, 6}) g_arms.on[i] = true;
    if (g_arms.on[2] && !g_arms.on[3]) {
        Invalid("arm 2 ends the drop arm 3 made: name both");
        return false;
    }
    return true;
}

bool ReadPlace(std::istringstream& in, ue_wrap::FVector& out) {
    return static_cast<bool>(in >> out.X >> out.Y >> out.Z);
}

// ---- arm 3: the host's drop ----

bool HostDropArm() {
    if (!SR::TakeRoll(SR::Spawner::Cone, g_drop)) return false;
    if (!g_drop.actor.Raw()) {
        Invalid("the cone spawner's finished actor was not seen");
        return false;
    }
    if (!WaitWorld("an element id for the host's drop", 60, [] {
            void* const a = g_drop.actor.Get();
            g_dropEid = a ? PT::GetPropElementIdForActor(a) : EL::kInvalidId;
            return g_dropEid != EL::kInvalidId;
        }))
        return false;
    // The hole is begun after the drop's row went out, and crosses on the same ordered lane.
    SR::Roll fence;
    if (!SR::TakeRoll(SR::Spawner::Hole, fence)) return false;
    PS::Mark("roll-a3-fence", SR::Narrow(g_drop.cls) + " " + std::to_string(static_cast<uint32_t>(g_dropEid)) + " " +
                                  SR::Text(g_drop.at) + " " + SR::Text(fence.at));
    return AwaitPeer("roll-a3-seen");
}

bool ClientDropArm() {
    std::string text;
    if (!AwaitPeer("roll-a3-fence", text)) return false;
    std::istringstream in(text);
    std::string cls;
    uint32_t eid = 0;
    ue_wrap::FVector at{}, fence{};
    if (!(in >> cls >> eid) || !ReadPlace(in, at) || !ReadPlace(in, fence)) {
        Invalid("the host's word of its drop did not read: '%s'", text.c_str());
        return false;
    }
    g_dropEid = static_cast<EL::ElementId>(eid);
    if (!WaitWorld("the host's fence hole", 60, [&] { return SR::HolesNear(fence) >= 1; })) return false;
    OnGameThread([&] {
        std::vector<void*> drops;
        SR::DropsNear(SR::Widen(cls), at, drops);
        for (void* d : drops)
            if (EL::Registry::Get().EidForActor(d) == g_dropEid) g_dropCopy.Set(d);
        Check(g_dropCopy.Raw() != nullptr, "the host's drop stands here under the host's element id");
    });
    if (SR::Stopped()) return false;
    PS::Mark("roll-a3-seen");
    return true;
}

// ---- arm 2: the drop's end ----

bool HostDropEndArm() {
    bool set = false;
    OnGameThread([&] {
        void* const a = g_drop.actor.Get();
        set = a && E::SetActorLifeSpan(a, 1.f);
    });
    if (!set) {
        Invalid("the host's drop could not be given 1 s to live");
        return false;
    }
    // The reaper drops the element and broadcasts its end in one game-thread call.
    if (!WaitWorld("the host's death-watch ending the drop's element", 60,
                   [] { return !g_drop.actor.Alive() && !EL::Registry::Get().Get(g_dropEid); }))
        return false;
    SR::Roll fence;
    if (!SR::TakeRoll(SR::Spawner::Hole, fence)) return false;
    PS::Mark("roll-a2-fence", SR::Text(fence.at));
    return AwaitPeer("roll-a2-seen");
}

bool ClientDropEndArm() {
    std::string text;
    if (!AwaitPeer("roll-a2-fence", text)) return false;
    std::istringstream in(text);
    ue_wrap::FVector fence{};
    if (!ReadPlace(in, fence)) {
        Invalid("the host's word of its fence did not read: '%s'", text.c_str());
        return false;
    }
    if (!WaitWorld("the host's fence hole", 60, [&] { return SR::HolesNear(fence) >= 1; })) return false;
    OnGameThread([&] {
        Check(!g_dropCopy.Alive() && !EL::LivePropActor(g_dropEid), "the drop's copy is gone with the host's drop");
    });
    if (SR::Stopped()) return false;
    PS::Mark("roll-a2-seen");
    return true;
}

// ---- arm 1: a client's drop, then its sus hole ----

bool HostClientRollArm() {
    std::unordered_set<void*> before;
    uint64_t judged0 = 0, made0 = 0, near0 = 0;
    OnGameThread([&] {
        std::vector<void*> holes;
        AC::ListHoles(holes);
        before.insert(holes.begin(), holes.end());
        const SI::Counters c = SI::Read();
        judged0 = c.judged[SI::kHole];
        made0 = c.made[SI::kHole];
        near0 = c.refused[SI::kTooNear];
    });
    PS::Mark("roll-a1-go");

    std::string text;
    if (!AwaitPeer("roll-a1-rolled", text)) return false;
    std::istringstream in(text);
    std::string cls;
    ue_wrap::FVector dropAt{}, holeAt{};
    if (!(in >> cls) || !ReadPlace(in, dropAt) || !ReadPlace(in, holeAt)) {
        Invalid("the client's word of its rolls did not read: '%s'", text.c_str());
        return false;
    }
    // The client's forged intent goes out after its own roll's, so its judgement is the fence for both.
    if (!WaitWorld("the host judging the client's intents", 60, [&] {
            const SI::Counters c = SI::Read();
            return c.refused[SI::kTooNear] > near0 || c.judged[SI::kHole] >= judged0 + 2;
        }))
        return false;

    void* hole = nullptr;
    ue_wrap::CachedObjRef stands;  // the client's drop as the host made it
    ue_wrap::FVector at{};
    OnGameThread([&] {
        const SI::Counters c = SI::Read();
        UE_LOGI("spawner-roll: holes judged=%llu made=%llu refused near=%llu far=%llu grass=%llu",
                static_cast<unsigned long long>(c.judged[SI::kHole]),
                static_cast<unsigned long long>(c.made[SI::kHole]),
                static_cast<unsigned long long>(c.refused[SI::kTooNear]),
                static_cast<unsigned long long>(c.refused[SI::kTooFar]),
                static_cast<unsigned long long>(c.refused[SI::kNoGrass]));
        if (!Check(c.made[SI::kHole] > made0, "the host made a hole from the client's intent")) return;
        if (!Check(c.refused[SI::kTooNear] == near0 + 1 && c.made[SI::kHole] == made0 + 1,
                   "an intent from beside its own player is refused, and no hole is made for it"))
            return;

        std::vector<void*> holes;
        AC::ListHoles(holes);
        for (void* h : holes) {
            ue_wrap::FVector p{};
            if (before.count(h) || !E::TryGetActorLocation(h, p)) continue;
            if (!hole || SR::Flat(p, holeAt) < SR::Flat(at, holeAt)) {
                hole = h;
                at = p;
            }
        }
        if (!Check(hole && SR::Flat(at, holeAt) < 10.f && std::fabs(at.Z - holeAt.Z) <= 200.f,
                   "the hole stands at the place the client's own roll stood"))
            return;

        ue_wrap::FVector client{};
        coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(1);
        if (!rp || !rp->valid() || !E::TryGetActorLocation(rp->GetActor(), client)) {
            Invalid("the host cannot read the client's body");
            return;
        }
        const float off = SR::Flat(at, client);
        UE_LOGI("spawner-roll: the hole stands %.0f m from the client", off / 100.f);
        // The spawner's ring is 100 to 500 m; the host's own bound adds the pose pad on the outer edge.
        if (!Check(off >= 9000.f && off <= 51000.f, "it stands 100 to 500 m from the client")) return;

        std::vector<void*> drops;
        SR::DropsNear(SR::Widen(cls), dropAt, drops);
        bool made = false;
        for (void* d : drops)
            if (SR::LifeSpanLeft(d) > 0.f) {
                made = true;
                stands.Set(d);
            }
        Check(made, "the client's drop stands on the host, with a lifespan");
    });
    if (SR::Stopped()) return false;

    EL::ElementId eid = EL::kInvalidId;
    if (!WaitWorld("an element id for the client's drop on the host", 60, [&] {
            void* const a = stands.Get();
            eid = a ? PT::GetPropElementIdForActor(a) : EL::kInvalidId;
            return eid != EL::kInvalidId;
        }))
        return false;
    PS::Mark("roll-a1-hole", std::to_string(static_cast<uint32_t>(eid)));
    if (!AwaitPeer("roll-a1-seen")) return false;

    // The host's copy ends by the host's view; a hole's end does not cross. A second hole the host makes after it is
    // the fence: the reliable lane keeps order, so by the time it reaches the client an end sent before it would have.
    OnGameThread([&] {
        if (R::IsLive(hole)) AC::Destroy(hole);
        ue_wrap::FVector me{};
        if (void* const pawn = SR::LocalPawn(); pawn && E::TryGetActorLocation(pawn, me))
            AC::SpawnFixture(false, {me.X + 1000.f, me.Y, me.Z}, {});
    });
    PS::Mark("roll-a1-ended");
    return AwaitPeer("roll-a1-done");
}

bool ClientOwnRollArm() {
    if (!AwaitPeer("roll-a1-go")) return false;
    uint64_t copies0 = 0, sent0 = 0, rolled0 = 0;  // copies0: the hole copies before the host's answer can have come
    OnGameThread([&] {
        copies0 = coop::ambient_fixture_sync::Read().holeCopies;
        sent0 = SI::Read().sent;
        rolled0 = SI::Read().rolled;
    });
    SR::Roll drop, hole;
    if (!SR::TakeRoll(SR::Spawner::Cone, drop) || !SR::TakeRoll(SR::Spawner::Hole, hole)) return false;
    PS::Mark("roll-a1-rolled", SR::Narrow(drop.cls) + " " + SR::Text(drop.at) + " " + SR::Text(hole.at));

    // The red arm `no_intent` sends nothing, by design; its word is that both births were refused.
    const bool silent = coop::config::ResolveEnum(coop::config_registry::rows::spawner_roll_red) == "no_intent";
    if (!WaitWorld("this player's two rolls going to the host as intents", 60,
                   [&] { return SI::Read().sent >= sent0 + 2 || (silent && SI::Read().rolled >= rolled0 + 2); }))
        return false;
    // An intent from beside this player, which the host must refuse.
    OnGameThread([&] {
        ue_wrap::FVector me{};
        if (!SR::LocalPawn() || !E::TryGetActorLocation(SR::LocalPawn(), me)) return;
        coop::net::SpawnerRollIntentPayload p{
            me.X + 2000.f, me.Y, me.Z, static_cast<uint8_t>(coop::net::RollProduct::Hole), {}};
        harness::session_runtime::Session().SendReliable(coop::net::ReliableKind::SpawnerRollIntent, &p, sizeof(p));
    });

    std::string text;
    if (!AwaitPeer("roll-a1-hole", text)) return false;
    std::istringstream in(text);
    uint32_t eid = 0;
    if (!(in >> eid)) {
        Invalid("the host's word of the drop's id did not read: '%s'", text.c_str());
        return false;
    }
    if (!WaitWorld("the host's hole reaching this player", 60,
                   [&] { return coop::ambient_fixture_sync::Read().holeCopies > copies0; }))
        return false;
    OnGameThread([&] {
        Check(SR::HolesNear(hole.at) == 1,
              "one hole stands at the place, the host's: this player's own was never born");
    });
    if (SR::Stopped()) return false;
    PS::Mark("roll-a1-seen");

    // The host's next hole follows its drop on the ordered lane, so both are here when it is.
    if (!AwaitPeer("roll-a1-ended")) return false;
    if (!WaitWorld("the host's next hole reaching this player", 60,
                   [&] { return coop::ambient_fixture_sync::Read().holeCopies > copies0 + 1; }))
        return false;
    OnGameThread([&] {
        if (!Check(SR::HolesNear(hole.at) >= 1, "the host's copy ending leaves this player's hole")) return;
        std::vector<void*> drops;
        SR::DropsNear(drop.cls, drop.at, drops);
        const bool one = drops.size() == 1 &&
                         EL::Registry::Get().EidForActor(drops[0]) == static_cast<EL::ElementId>(eid);
        UE_LOGI("spawner-roll: %zu drop(s) of the class stand at this player's place", drops.size());
        Check(one, "one drop stands at the place, under the host's element id");
    });
    if (SR::Stopped()) return false;
    PS::Mark("roll-a1-done");
    return true;
}

// ---- the two peers ----

void HostBody() {
    if (!ReadArms()) return;
    if (!AwaitPeer("roll-client-ready", 480) || !SR::InstallInstrument()) return;
    PS::Mark("roll-host-ready");
    if (g_arms.on[7] && !SR::JoinArm()) return;
    if (g_arms.on[3] && !HostDropArm()) return;
    if (g_arms.on[2] && !HostDropEndArm()) return;
    if (g_arms.on[1] && !HostClientRollArm()) return;
    if (g_arms.on[4] && !SR::EyesArm()) return;
    if (g_arms.on[5] && !SR::CopyArm()) return;
    if (g_arms.on[6] && !SR::JudgeArm()) return;
}

void ClientBody() {
    if (!ReadArms()) return;
    if (g_arms.on[7] && !SR::EarlyRollLeg()) return;
    if (!WaitWorld("this client's world", 240,
                   [] { return SR::LocalPawn() && coop::net_pump::HasAnnouncedWorldReady(); }))
        return;
    if (!SR::InstallInstrument()) return;
    PS::Mark("roll-client-ready");
    if (!AwaitPeer("roll-host-ready")) return;
    if (g_arms.on[7] && !SR::JoinArm()) return;
    if (g_arms.on[3] && !ClientDropArm()) return;
    if (g_arms.on[2] && !ClientDropEndArm()) return;
    if (g_arms.on[1] && !ClientOwnRollArm()) return;
    if (g_arms.on[4] && !SR::EyesArm()) return;
    if (g_arms.on[5] && !SR::CopyArm()) return;
    if (g_arms.on[6] && !SR::JudgeArm()) return;
}

// The host judges: the client's tally comes by its last signal, and a client that left none was not measured.
void RunHost() {
    HostBody();
    std::string text;
    for (int i = 0; i < 600 && !PS::Peek("roll-client-done", text); ++i) ::Sleep(100);
    if (text.empty()) PS::Peek("roll-client-halt", text);  // a client that stopped and never ended its run
    int clientFails = 0, clientInvalid = 1;
    std::istringstream in(text);
    if (!(in >> clientFails >> clientInvalid)) {
        UE_LOGW("spawner-roll: the client left no tally");
        clientFails = 0;
        clientInvalid = 1;
    }
    const bool failed = SR::Fails() > 0 || clientFails > 0;
    const bool invalid = !failed && (SR::WasInvalid() || clientInvalid != 0);
    const char* const word = failed ? "FAIL" : invalid ? "INVALID" : "PASS";
    if (failed || invalid)
        UE_LOGW("spawner-roll: VERDICT %hs host=%d client=%d", word, SR::Fails(), clientFails);
    else
        UE_LOGI("spawner-roll: VERDICT %hs host=%d client=%d", word, SR::Fails(), clientFails);
    using coop::rig_verdict::Outcome;
    coop::rig_verdict::Say("spawner-roll", failed ? Outcome::Fail : invalid ? Outcome::Invalid : Outcome::Pass,
                           "host=%d client=%d", SR::Fails(), clientFails);
}

void RunClient() {
    ClientBody();
    PS::Mark("roll-client-done", SR::Tally());
    UE_LOGI("spawner-roll: DONE on client fails=%d", SR::Fails());
}

}  // namespace

DWORD WINAPI SpawnerRollThread(LPVOID /*arg*/) {
    if (!PS::Begin("spawner-roll")) return 0;
    if (IsClientRole()) RunClient();
    else RunHost();
    return 0;
}

}  // namespace harness::autotest
