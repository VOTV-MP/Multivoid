// harness/autotest/autotest_orb_leave.cpp -- TEST-ONLY: the orb drill's arm `leave`. The last guest leaves while the
// host's killer wisp has just taken him and a black orb he touched runs its timeline: with the host alone the wisp is
// still despawned at its deadline, and the orb's verdict spares slot 1, never catching and never judging the host.
// Armed by orb_drill=leave on both peers (VOTVCOOP_CAN_DIR). The host says rig: VERDICT orb-leave at the orb's verdict.
// Every step waits on an event; a bound passing is INVALID. Red: host_alone_wipe (host), whose last-client edge runs the
// session end's teardown, so both records go.

#include "disc_drills.h"  // co-located private headers (src tree, not include/)
#include "gt_wait.h"
#include "orb_drill.h"
#include "harness/autotest/peer_signal.h"
#include "harness/session_runtime.h"

#include "coop/creatures/wisp_attack_sync.h"
#include "coop/dev/spawn_npc.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"

#include <cmath>
#include <string>

namespace harness::autotest::orb_drill {
namespace {

namespace E  = ue_wrap::engine;
namespace P  = ue_wrap::profile;
namespace PS = harness::autotest::peer_signal;
namespace RV = coop::rig_verdict;
namespace OA = coop::orb_authority;
namespace WA = coop::wisp_attack_sync;
using disc_drill::OnGameThread;

// The client's walk ends past the killer wisp's 50 m acquire radius: a wisp spawned on its puppet can pick no one else.
constexpr float kLeaveAwayCm = 7000.f;
constexpr float kClearOfHostCm = 5200.f;  // the least host-to-puppet distance the arm goes on with
// INVALID bounds. The client's own wait (kStepSec) is longer than the first two together.
constexpr int kGrabSec = 60;
constexpr int kBeginSec = 30;
constexpr int kLeaveSec = 60;
constexpr const char* kBegunSignal = "orb_begun";  // HOST: it has counted the orb's begin, so the client may leave

// What the host holds across its polls. Game thread.
struct Watch {
    ue_wrap::CachedObjRef wisp, orb;
    ue_wrap::FVector aim{};  // where the host looks: the client's puppet, then the orb
    bool wispSpawned = false;
    bool orbMinted = false;
    bool wispEndedWithClient = false;
};

void* ClientPuppet() {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(1);
    return rp && rp->valid() ? rp->GetActor() : nullptr;
}

bool ClientHere() { return harness::session_runtime::Session().IsSlotConnected(1); }

// One poll, game thread. The host keeps looking at the orb (at the puppet until there is one), so a verdict that judged
// the host would be `caught` and not spared by luck; and it notes a wisp that ends while the client is still here.
void Step(Watch& w) {
    if (w.orbMinted && !w.orb.Get())
        if (void* const orb = FindOrb()) w.orb.Set(orb);
    void* const look = w.orbMinted ? w.orb.Get() : ClientPuppet();
    ue_wrap::FVector at{};
    if (look && E::TryGetActorLocation(look, at)) w.aim = at;
    AimLocalAt(w.aim, true);
    if (w.wispSpawned && !w.wisp.Get() && ClientHere()) w.wispEndedWithClient = true;
}

template <class Done>
bool WaitWatching(const char* what, int seconds, Watch& w, Done done, bool abort = true) {
    return WaitGT(what, seconds, [&] {
        Step(w);
        return done();
    }, abort);
}

// The orb's verdict has come, or came with the client still here: every finding is decided at once. Game thread.
void Judge(const Watch& w, const WA::Counters& wispBefore) {
    const OA::Counters orb = OA::Read();
    const bool wispLives = w.wisp.Get() != nullptr;
    const unsigned despawns = WA::Read().despawns - wispBefore.despawns;
    const unsigned slot = orb.lastToucher;
    UE_LOGI("orb-leave: HOST the orb's verdict: slot %u, caught %u, spared %u; the wisp %hs, %u despawn(s)", slot,
            orb.caught, orb.spared, wispLives ? "lives" : "is gone", despawns);
    if (ClientHere() || w.wispEndedWithClient) {
        RV::Say(kLeaveTag, RV::Outcome::Invalid, "the client was still there when %s",
                w.wispEndedWithClient ? "the killer wisp ended, or it left in the same moment" : "the orb gave its verdict");
        return;
    }
    std::string wrong;
    if (slot != 1 || orb.caught != 0)
        wrong = std::string("the orb's verdict was ") + (orb.caught != 0 ? "caught" : "spared") + " for slot " +
                std::to_string(slot) + " (spared for slot 1 expected)";
    if (wispLives) {
        if (!wrong.empty()) wrong += "; ";
        wrong += "the killer wisp that took the last guest still lives";
    }
    if (!wrong.empty()) {
        RV::Say(kLeaveTag, RV::Outcome::Fail, "%s", wrong.c_str());
        return;
    }
    if (despawns == 0) {
        RV::Say(kLeaveTag, RV::Outcome::Invalid, "the killer wisp is gone, but not by the host's despawn");
        return;
    }
    RV::Say(kLeaveTag, RV::Outcome::Pass, "the host alone: the orb spared slot 1, and the killer wisp was despawned");
}

}  // namespace

void RunHostLeave() {
    if (!HostSendsClientAway()) return;
    Watch w;
    WA::Counters wispBefore;
    float awayCm = -1.f;
    OnGameThread([&] {
        wispBefore = WA::Read();
        void* const me = coop::players::Registry::Get().Local();
        void* const puppet = ClientPuppet();
        ue_wrap::FVector host{}, client{};
        if (!me || !puppet || !E::TryGetActorLocation(me, host) || !E::TryGetActorLocation(puppet, client)) return;
        const float dx = client.X - host.X, dy = client.Y - host.Y, dz = client.Z - host.Z;
        awayCm = std::sqrt(dx * dx + dy * dy + dz * dz);
        w.aim = client;
    });
    if (awayCm < kClearOfHostCm) {
        RV::Say(kLeaveTag, RV::Outcome::Invalid,
                "the client's puppet stands %.0f cm from the host, under %.0f: the wisp could pick the host (-1: unread)",
                awayCm, kClearOfHostCm);
        return;
    }
    OnGameThread([&] {
        Step(w);
        void* const wisp = coop::dev::spawn_npc::SpawnAt(P::name::NpcClass_KillerWisp, {w.aim.X, w.aim.Y, w.aim.Z + 50.f});
        if (!wisp) return;
        w.wisp.Set(wisp);
        w.wispSpawned = true;
    });
    if (!w.wispSpawned) {
        RV::Say(kLeaveTag, RV::Outcome::Invalid, "the killer wisp did not spawn on the client's puppet");
        return;
    }
    if (!WaitWatching("a killer wisp's grab relayed to the client", kGrabSec, w,
                      [&] { return WA::Read().grabsRelayed > wispBefore.grabsRelayed; }))
        return;

    // The wisp's deadline is a few seconds off and the orb's timeline is longer, so the orb's verdict is the later event.
    const OA::Counters before = Counts();
    if (!MintOnClient()) {
        RV::Say(kLeaveTag, RV::Outcome::Invalid, "no orb could be minted on the client's puppet");
        return;
    }
    OnGameThread([&] {
        w.orbMinted = true;
        Step(w);
    });
    if (!WaitWatching("the orb's begin", kBeginSec, w, [&] { return OA::Read().beginsSent > before.beginsSent; }, false)) {
        RV::Say(kLeaveTag, RV::Outcome::Invalid, "the orb's encounter did not begin within %d s of the mint", kBeginSec);
        return;
    }
    PS::Mark(kBegunSignal);

    // No verdict has been given in this process, so lastToucher reads 255 until the orb's, through either teardown.
    if (!WaitWatching("the client's leave or the orb's verdict", kLeaveSec, w, [] {
            return !harness::session_runtime::Session().connected() || OA::Read().lastToucher != 255;
        }))
        return;
    OnGameThread([&] {
        if (!w.wisp.Get()) w.wispEndedWithClient = true;  // gone by the first look after the leave: not the host alone's work
        UE_LOGI("orb-leave: HOST at the edge (client here %d): the wisp %hs, %u despawn(s), the orb's verdict %hs",
                ClientHere() ? 1 : 0, w.wisp.Get() ? "lives" : "is gone", WA::Read().despawns - wispBefore.despawns,
                OA::Read().lastToucher != 255 ? "given" : "pending");
    });
    if (!WaitWatching("the orb's verdict", kEncounterSec, w, [] { return OA::Read().lastToucher != 255; })) return;
    OnGameThread([&] {
        Step(w);
        Judge(w, wispBefore);
    });
}

void RunClientLeave() {
    if (!ClientWalksAway(kLeaveTag, kLeaveAwayCm)) return;
    // The leave must not overtake the host's count of the begin, so the client waits for the host's word as well. Its
    // bound says nothing: the host judges what it saw.
    if (!PS::WaitFor("this copy's begin and the host's word that it counted it", kStepSec, [] {
            bool ran = false;
            OnGameThread([&] { ran = OA::Read().beginsRan >= 1; });
            std::string word;
            return ran && PS::Peek(kBegunSignal, word);
        }, false)) {
        UE_LOGW("orb-leave: CLIENT the orb's begin and the host's word did not both come -- staying");
        return;
    }
    OnGameThread([] {
        auto& s = harness::session_runtime::Session();
        if (s.running()) coop::net_pump::FleeAfterNativeMenuTravel(s, "orb drill: the last guest leaves mid-encounter");
    });
    UE_LOGI("orb-leave: DONE on client -- its copy ran the begin, and it has left the session");
}

}  // namespace harness::autotest::orb_drill
