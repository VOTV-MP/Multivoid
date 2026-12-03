// harness/autotest/autotest_ground_hose.cpp -- TEST-ONLY: a garden hose laid by each peer, run, cut and taken up; a joiner
// told what changed in its join window; a forged client refused.
//
// Each peer has its faucets under the host's keys (a spawned one does not cross; a rejoin's save holds the host's); the host
// drops two sprinklers, which cross as props. Gated by VOTVCOOP_RUN_GROUND_HOSE on both peers; the peers' folder is
// VOTVCOOP_CAN_DIR. Every leg is decided by an event, never a clock (ground_hose_drill.h), and the peer that finds a leg
// missing says `rig: VERDICT ground-hose FAIL`, the host `PASS`. A hose is laid by its record, as the game's own load lays
// one, not walked out. Arms, each its own run, the verdict line naming the arm:
//   green      the chain: the host lays a hose from its first faucet to the first sprinkler, which the client must have
//              laid and tied (h1); the host runs both faucets and the sprinkler sprays on the client (on); the client lays a
//              hose from the second faucet to the second sprinkler, which the host must lay, tied, running it (h2); the
//              client cuts it from its sprinkler, which the host's must be (cut); the client takes up the host's first
//              hose, which the host must do and tell the others (took), and which stays gone on the client (final).
//   red_state  ground_hose_red=no_state on the HOST: h1 FAILs on the client.
//   red_intent ground_hose_red=no_intent on the CLIENT: h2 FAILs on the host.

#include "harness/autotest.h"
#include "disc_drills.h"   // co-located private header (src tree, not include/)
#include "ground_hose_drill.h"
#include "harness/autotest/meet.h"
#include "harness/autotest/peer_signal.h"

#include "coop/config/config.h"
#include "coop/interactables/interactable_sync.h"
#include "coop/player/players_registry.h"
#include "coop/save/save_transfer.h"
#include "coop/session/net_pump.h"
#include "coop/world/ground_hose_sync.h"
#include "harness/session_runtime.h"
#include "ue_wrap/actors/ground_hose.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/devices/appliance.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <cstdint>
#include <string>

// The other arms.
//   forge      VOTVCOOP_GROUND_HOSE_FORGE=1 on both peers: the host lays a hose on a far faucet (hose); the client sends four
//              forged routes (a first point away from its faucet, a step too long, a sprinkler end that is no sprinkler, a
//              route one point past the cap), which the host must refuse each by its reason, lay none and answer each
//              (forge); the client re-lays its copy of the host's hose, which the host must refuse and answer, leaving its
//              hose as it was (relay); the client's copy must be the host's hose again (answer).
//   red_judge  forge with ground_hose_red=no_judge on the HOST: the forged routes are laid, and the host says FAIL (forge).
//   join       VOTVCOOP_GROUND_HOSE_REJOIN=1 on both peers, mp.py smoke --rejoin: the chain ends with h1, the client's first
//              life leaves, and the host, once it has cut the returning client's save and before that client is ready, takes
//              up its first hose and lays a new one from the second faucet to the second sprinkler. The rejoined life
//              (VOTVCOOP_GROUND_HOSE_REJOINED=1, --rejoin-env) loads that save, with the faucets and the first hose in it,
//              and the host's set at its ready edge must lay the new hose, tied, and take up the first (join).
//   red_join   join with ground_hose_red=no_join on the HOST: the set is withheld, a broadcast in the window having no ready
//              client to go to, so the new hose is missing and the first still stands on the joiner, and it says FAIL (join).

namespace harness::autotest {
namespace {

namespace A = ue_wrap::appliance;
namespace D = harness::autotest::ground_hose_drill;
namespace E = ue_wrap::engine;
namespace H = ue_wrap::ground_hose;
namespace PS = harness::autotest::peer_signal;
using D::Counters;
using D::Fix;
using D::Mode;
using disc_drill::OnGameThread;

// A hose from a faucet to a sprinkler that must be there: D::LayHose lays a free end for a null sprinkler, which a chain
// leg's missing sprinkler is not.
void* LayChainHose(const std::wstring& key, void* faucet, void* sprinkler) {
    return sprinkler ? D::LayHose(key, faucet, sprinkler) : nullptr;
}

// The host's faucets and sprinklers: two of each, so a hose of each peer has a faucet and a sprinkler of its own.
bool ChainFixture(Fix& fx) {
    fx.fkAt = D::Near(100.f, 0.f);
    fx.fk2At = D::Near(100.f, 200.f);
    fx.fk = D::SpawnFaucet(L"", fx.fkAt);
    fx.fk2 = D::SpawnFaucet(L"", fx.fk2At);
    fx.s1 = D::SpawnProp(D::kSprinklerPath, D::Near(250.f, -80.f));
    fx.s2 = D::SpawnProp(D::kSprinklerPath, D::Near(250.f, 80.f));
    return !fx.fk.empty() && fx.fk != L"None" && !fx.fk2.empty() && fx.fk2 != L"None" && fx.fk != fx.fk2 && !fx.s1.empty() &&
           !fx.s2.empty();
}

// The steps both peers walk, in the one order. `host` is whether this peer is the host.
bool Chain(const Fix& fx, bool host, Mode mode) {
    ue_wrap::CachedObjRef clientHose;   // the hose this player laid
    Counters afterCut;                  // the host's counters once the client's cut was handled
    const auto hostSeen = [&] { return D::Tied(D::kHostHose, fx.fk, fx.s1); };
    const auto hostText = [&] { return D::Reading(D::kHostHose, fx.fk, fx.s1); };
    const auto clientSeen = [&] { return D::Tied(D::kClientHose, fx.fk2, fx.s2); };
    const auto clientText = [&] { return D::Reading(D::kClientHose, fx.fk2, fx.s2); };

    // h1: the host's hose, laid by its record: the client's copy is laid, tied to its own faucet and sprinkler.
    if (host) {
        if (!D::Act("h1", true, true, [&] {
                void* h = LayChainHose(D::kHostHose, D::Faucet(fx.fk), D::Prop(fx.s1));
                if (!h) return D::Invalid("the host's hose could not be laid");
                return D::TiedHose(h, fx.fk, fx.s1) || D::Fail("h1", "the host's hose is not tied right after the host laid it");
            }))
            return false;
    } else if (!D::Judge("h1", "the host's hose is laid on the client, tied", D::StatesHandled, hostSeen, hostText)) {
        return false;
    }
    if (mode == Mode::Join) return true;

    // on: the host runs both faucets, and the sprinkler of the first sprays on both peers. The client's faucets turn on by
    // the appliance lane; the sprinkler follows its hose's faucet by the game's own refresh, in the same call.
    if (host) {
        if (!D::Act("on", true, false, [&] {
                void* player = coop::players::Registry::Get().Local();
                A::CallAction(D::Faucet(fx.fk), player, A::kTapToggleAction);
                A::CallAction(D::Faucet(fx.fk2), player, A::kTapToggleAction);
                return D::Sprays(D::Prop(fx.s1)) || D::Fail("on", "the host's faucet does not run its sprinkler on the host");
            }))
            return false;
    } else if (!D::Judge("on", "the host's faucet runs the sprinkler on the client",
                         [&](const Counters&, uint32_t) { return D::FaucetOn(D::Faucet(fx.fk)) && D::FaucetOn(D::Faucet(fx.fk2)); },
                         [&] { return D::Sprays(D::Prop(fx.s1)); }, hostText)) {
        return false;
    }

    // h2: the client lays a hose from the second faucet to the second sprinkler: the host lays it, tied, running it.
    if (!host) {
        if (!D::Act("h2", false, true, [&] {
                void* h = LayChainHose(D::kClientHose, D::Faucet(fx.fk2), D::Prop(fx.s2));
                if (!h) return D::Invalid("this player's hose could not be laid");
                clientHose.Set(h);
                return D::TiedHose(h, fx.fk2, fx.s2) || D::Fail("h2", "this player's hose is not tied right after it laid it");
            }))
            return false;
    } else if (!D::Judge("h2", "the client's hose is laid on the host, tied, and runs its sprinkler", D::IntentsHandled,
                         [&] { return clientSeen() && D::Sprays(D::Prop(fx.s2)); }, clientText)) {
        return false;
    }

    // cut: the client cuts its hose from the sprinkler.
    if (!host) {
        if (!D::Act("cut", false, true, [&] {
                void* h = clientHose.Get();
                if (!h) return D::Invalid("this player's hose is gone");
                H::CallDetachSprinkler(h);
                return !H::SprinklerOf(h) || D::Fail("cut", "this player's hose is still tied to its sprinkler after its own cut");
            }))
            return false;
    } else if (!D::Judge("cut", "the client's cut is made on the host", D::IntentsHandled,
                         [&] {
                             void* h = D::HoseByKey(D::kClientHose);
                             return h && !H::SprinklerOf(h) && !D::Sprays(D::Prop(fx.s2));
                         },
                         clientText, &afterCut)) {
        return false;
    }

    // took: the client takes up the host's hose. The host must take it up, and tell the others.
    if (!host) {
        if (!D::Act("took", false, true, [&] {
                void* h = D::HoseByKey(D::kHostHose);
                if (!h) return D::Invalid("the host's hose is not here to take up");
                E::DestroyActor(h);
                return true;
            }))
            return false;
    } else if (!D::Judge("took", "the client's take-up of the host's hose is done by the host and told", D::IntentsHandled,
                         [&] {
                             const Counters c = coop::ground_hose_sync::ReadCounters();
                             return c.takesDone > afterCut.takesDone && !D::HoseByKey(D::kHostHose) &&
                                    c.statesAttempted > afterCut.statesAttempted;
                         },
                         [&] {
                             const Counters c = coop::ground_hose_sync::ReadCounters();
                             return "takes " + std::to_string(afterCut.takesDone) + "->" + std::to_string(c.takesDone) +
                                    ", states told " + std::to_string(afterCut.statesAttempted) + "->" +
                                    std::to_string(c.statesAttempted) + "; " + hostText();
                         })) {
        return false;
    }

    // final: what the host sent since, handled, the hose is still taken up on the client.
    if (host) return D::Act("final", true, false, nullptr);
    return D::Judge("final", "the host's hose stays taken up on the client", D::StatesHandled,
                    [&] { return D::HoseByKey(D::kHostHose) == nullptr; }, hostText);
}

// The join arm, host side. The rejoined life loads the host's live save, which already holds the host's hose, its faucets and
// its sprinklers, so the lane's own state of them is no news to it. What the join set is for is what changes inside the join
// window, after the host cut the joiner's save and before the joiner's world is ready: a broadcast then has no world-ready
// client and sends none, so the set at the ready edge is the one way the joiner hears of it. Inside the window the host takes
// up the hose the save carries (a gone, which the set names from the keys it kept at the cut) and lays a new hose, kJoinHose,
// from its second faucet to its second sprinkler (a state). The red arm no_join withholds the set: neither reaches the joiner
// (the broadcast was skipped), the hose taken up stays on its copy and the new one is missing, and it says FAIL. False after
// the verdict was said (or a word never came). The red would not fail if a broadcast reached a joiner that is not world-ready
// or were retried to it after its ready edge: SendState sends none to it and the dirty entry settles, so only the set can.
bool HostRejoin(const Fix& fx) {
    auto& session = harness::session_runtime::Session();
    const uint32_t life1Gen = session.peerGenerationForSlot(1);
    uint32_t capturesBefore = 0;
    OnGameThread([&] { capturesBefore = coop::save_transfer::WorldCapturesFor(1); });
    PS::Mark("host_ack", "1");
    if (!D::Until("the client's life 1 gone from slot 1", 300, [&session, life1Gen] {
            return !session.IsSlotConnected(1) || session.peerGenerationForSlot(1) != life1Gen;
        }))
        return false;
    // The only client gone, the lane closes its session (OnDisconnect on the last-peer-left edge) and zeroes its counts; a
    // snapshot taken before that reset would be subtracted from the next session's counts. Wait for the reset, then every
    // count below is this rejoined session's own.
    if (!D::UntilGame("this host's lane to close the left session", D::kBoundSec,
                      [] { return coop::ground_hose_sync::ReadCounters().statesSent == 0; }))
        return false;
    // The cut of the returning client's world: the count of captures of slot 1 rising names this life's own, which the flag
    // alone cannot while life 1's still stands.
    if (!D::UntilGame("this host to cut the returning client's world", 400, [&] {
            return coop::save_transfer::WorldTakenFor(1) && coop::save_transfer::WorldCapturesFor(1) > capturesBefore;
        }))
        return false;
    // Inside the window, in one game-thread task: the world-ready edge is set on this thread, so what is read here holds
    // while the two changes are made.
    bool open = false, lost = false, laid = false;
    OnGameThread([&] {
        open = !session.IsSlotWorldReady(1);
        if (!open) return;
        void* carried = D::HoseByKey(D::kHostHose);
        lost = carried != nullptr;
        if (!carried) return;
        E::DestroyActor(carried);
        laid = LayChainHose(D::kJoinHose, D::Faucet(fx.fk2), D::Prop(fx.s2)) != nullptr;
    });
    if (!open) return D::Invalid("the join window closed before the host could act inside it");
    if (!lost) return D::Invalid("the host's hose was not standing when the joiner's world was cut");
    if (!laid) return D::Invalid("the host's hose of the join window could not be laid");
    std::string word;
    if (!D::AwaitMark("rejoin_ready", word, 400)) return false;
    // The keys again: a mark written before the rejoined life began would not count for it.
    PS::Mark("e_ends", D::EndsLine(fx));
    // The lane owes the joiner its set at the joiner's ready edge, and the words it owes are sent or dropped one by one: the
    // count of words it sent in this session is what the joiner must have handled.
    if (!D::UntilGame("this host's lane to owe the rejoined life its set", 120,
                      [] { return coop::ground_hose_sync::ReadCounters().joinsAttempted > 0; }))
        return false;
    if (!D::UntilGame("this host's lane to send or drop what it owes", D::kBoundSec,
                      [] { return coop::ground_hose_sync::ReadCounters().owedPending == 0; }))
        return false;
    const Counters now = D::Snap();
    // The set is the new hose's state and the gone of the one taken up: fewer words owed means the cut held no hose of the
    // host's, and the window changed nothing for the joiner to be told.
    if (now.joinsAttempted < 2) return D::Invalid("this host's lane kept no hose of the cut, so owed no gone");
    PS::Mark("sent_join", std::to_string(now.joinsSent));
    return D::AwaitMark("ok_join", word, D::kBoundSec);
}

// The client's first life, after h1: it leaves as a player's quit does (network first) once the host watches its slot, so
// the host sees slot 1 empty at once.
void LeaveForRejoin() {
    std::string word;
    if (!D::AwaitMark("host_ack", word, D::kBoundSec)) return;
    OnGameThread([] {
        auto& s = harness::session_runtime::Session();
        if (s.running()) coop::net_pump::FleeAfterNativeMenuTravel(s, "ground-hose: life 1 leaves for the rejoin");
    });
    PS::WaitFor("this life's session stopped", 15, [] { return !harness::session_runtime::Session().running(); }, false);
    UE_LOGI("ground-hose: LIFE 1 DONE");
}

// The rejoined life loads the host's live save, which holds the host's faucets, its sprinklers and the hose it laid first, so
// this life spawns none of them: a faucet made here would be a second one under the host's key. It reads them as the lane
// resolves them. The host's set is sent at this life's ready edge, and what the join window changed since the save was cut
// reaches this copy only by it: the hose the host laid inside the window must be here, tied to the second faucet and
// sprinkler, and the hose the host took up there must be gone. The settle is the host's count of the words it sent, which
// this lane has received (a gone counts as a word) with none waiting for an end.
void RunRejoined() {
    if (!D::UntilGame("this life's player and announced world", D::kWorldSec, [] {
            return coop::players::Registry::Get().Local() && coop::net_pump::HasAnnouncedWorldReady();
        }))
        return;
    PS::Mark("rejoin_ready", "1");
    std::string line;
    Fix fx;
    if (!D::AwaitMark("e_ends", line, D::kBoundSec)) return;
    if (!D::ParseEnds(line, fx)) {
        D::Invalid("the host's keys line is malformed");
        return;
    }
    if (!D::SetArm(Mode::Join, fx.hostRed, D::OwnRed())) return;
    // The save's own: the second faucet and sprinkler a hose of the window is tied to (the hose taken up is read by the
    // host's own count of what its cut held, since the host's gone may have been applied by now).
    if (!D::UntilGame("the save's two faucets and second sprinkler here", D::kBoundSec, [&] {
            return D::Faucet(fx.fk) && D::Faucet(fx.fk2) && D::Prop(fx.s2);
        }))
        return;
    if (D::Judge("join", "the rejoined client is laid the hose of the join window, tied, and the hose taken up there is gone",
                 D::StatesHandled,
                 [&] { return D::Tied(D::kJoinHose, fx.fk2, fx.s2) && !D::HoseByKey(D::kHostHose); },
                 [&] {
                     return D::Reading(D::kJoinHose, fx.fk2, fx.s2) + "; the host's hose taken up in the window is " +
                            (D::HoseByKey(D::kHostHose) ? "still here" : "gone");
                 }))
        UE_LOGI("ground-hose: REJOIN DONE");
}

void RunHost(Mode mode) {
    if (!disc_drill::HostWorldUp()) return;
    std::string clientRed;
    if (!D::AwaitMark("client_ready", clientRed, D::kWorldSec)) return;
    if (!D::SetArm(mode, D::OwnRed(), clientRed)) return;
    Fix fx;
    fx.hostRed = D::OwnRed();
    bool made = false;
    if (mode == Mode::Forge) made = D::ForgeFixture(fx);
    else OnGameThread([&] { made = ChainFixture(fx); });
    if (!made) {
        if (mode != Mode::Forge) D::Invalid("the fixture could not be made");
        return;
    }
    // The host judges a client's route by the client's body here: its puppet must stand before the client may act.
    if (!D::UntilGame("the client's puppet on the host", D::kBoundSec, [] {
            coop::RemotePlayer* p = coop::players::Registry::Get().Puppet(1);
            return p && p->valid();
        }))
        return;
    // Before the keys are marked: the client acts only on them.
    const Counters before = D::Snap();
    PS::Mark("ends", D::EndsLine(fx));
    std::string word;
    if (!D::AwaitMark("ends_seen", word, D::kBoundSec)) return;
    if (mode == Mode::Forge) {
        if (D::ForgeHost(fx, before))
            D::Pass("a forged client's four routes were each refused by its reason and answered, none was laid, and its refused "
                    "re-lay of the host's hose was undone by the host's answer");
        return;
    }
    if (!Chain(fx, true, mode)) return;
    if (mode == Mode::Join && !HostRejoin(fx)) return;
    D::Pass(mode == Mode::Join ? "the rejoined client lost the hose taken up in its join window and was laid the one laid there, tied"
                               : "a hose of each peer crossed, ran its sprinkler, was cut and was taken up");
}

void RunClient(Mode mode) {
    if (!disc_drill::HostPuppetUp()) return;
    if (!meet::WalkToHost(D::kTag)) {
        D::Invalid("this client could not walk to the host");
        return;
    }
    PS::Mark("client_ready", D::OwnRed());
    std::string line;
    Fix fx;
    if (!D::AwaitMark("ends", line, D::kBoundSec)) return;
    if (!D::ParseEnds(line, fx)) {
        D::Invalid("the host's keys line is malformed");
        return;
    }
    if (!D::SetArm(mode, fx.hostRed, D::OwnRed())) return;
    if (mode == Mode::Forge) {
        if (!D::ForgeCopyFaucet(fx)) return;
        PS::Mark("ends_seen", "1");
        D::ForgeClient(fx);
        return;
    }
    // This peer's faucets, at the host's places under its keys. The class of the host's hose is not loaded here: the lane
    // loads it when the host's hose is laid.
    const bool green = mode == Mode::Green;
    std::wstring a, b;
    OnGameThread([&] {
        a = D::SpawnFaucet(fx.fk, fx.fkAt);
        if (green) b = D::SpawnFaucet(fx.fk2, fx.fk2At);
    });
    if (a != fx.fk || (green && b != fx.fk2)) {
        D::Invalid("this peer's faucet did not take the host's key");
        return;
    }
    // The sprinklers cross as props; each faucet must be in the appliance lane's index before the host runs its own, or the
    // state has no copy to land on.
    if (!D::UntilGame("the host's sprinklers crossed and the faucets in the appliance lane's index", D::kBoundSec, [&] {
            void* f = D::Faucet(fx.fk);
            void* g = green ? D::Faucet(fx.fk2) : nullptr;
            // The index names a faucet by its lane key (mv_...), never the game key: indexed is a non-empty key.
            return D::Prop(fx.s1) && (!green || D::Prop(fx.s2)) && f && !coop::interactable_sync::ApplianceKey(f).empty() &&
                   (!green || (g && !coop::interactable_sync::ApplianceKey(g).empty()));
        }))
        return;
    PS::Mark("ends_seen", "1");
    if (!Chain(fx, false, mode)) return;
    if (mode == Mode::Join) LeaveForRejoin();
}

}  // namespace

DWORD WINAPI GroundHoseThread(LPVOID /*arg*/) {
    if (!PS::Begin(D::kTag)) return 0;
    const Mode mode = D::ModeOfRun();
    const bool client = IsClientRole();
    if (client && coop::config::ReadEnv("VOTVCOOP_GROUND_HOSE_REJOINED") == "1") RunRejoined();
    else if (client) RunClient(mode);
    else RunHost(mode);
    return 0;
}

}  // namespace harness::autotest
