// coop/dev/craft_drill_client.cpp -- the client's steps of the craft drill: the director walks it to the host's workbench, it asks
// for the craft when the host says so, and it judges its own save and mirrors once the host says the craft is done. A joiner of
// the second life walks nowhere: it judges its save for the recipe the host crafted while it loaded, once the host says its
// world is whole. See coop/dev/craft_drill.h.

#include "craft_drill_detail.h"

#include "coop/dev/director/director.h"
#include "coop/dev/drill_marker.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/craft_sync.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"

#include <memory>

namespace coop::dev::craft_drill::detail {

namespace DM = coop::dev::drill_marker;
namespace CS = coop::craft_sync;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace OI = ue_wrap::object_index;

namespace {

enum class CSt { WaitReady, WaitBench, Walk, WaitDone, Settle, Finished };
CSt g_c = CSt::WaitReady;
std::shared_ptr<coop::director::BackgroundWalk> g_walk;
uint32_t g_benchEid = 0;
uint64_t g_stepAt = 0;
bool g_asked = false;   // this life made the ask (a join run's life 1)
bool g_carriedRead = false;   // the first read of the joiner's book was made this life

void Go(CSt s) {
    g_c = s;
    g_stepAt = Now();
}

bool Late(const char* why, uint64_t boundMs) {
    if (Now() - g_stepAt <= boundMs) return false;
    Invalid("%s", why);
    return true;
}

bool MayStart() {
    return coop::net_pump::HasAnnouncedWorldReady() &&
           coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle;
}

// The host named its bench in its first word: the walk is to that bench's mirror, whichever other benches the world holds.
void StartWalk() {
    void* const bench = coop::element::LivePropActor(static_cast<coop::element::ElementId>(g_benchEid));
    ue_wrap::FVector at{};
    if (!bench) {
        Late("no mirror of the bench", kBoundMs);
        return;
    }
    if (!E::TryGetActorLocation(bench, at)) return;
    g_walk = coop::director::StartBackgroundWalk(at, kWalkReachCm, kWalkDeadlineS);
    if (!g_walk) return Invalid("the walk to the bench did not start");
    Fact("walking to the bench mirror eid=%u by the director", g_benchEid);
    Go(CSt::Walk);
}

// The host said "ask now": the client's player picks the craft at the bench, as the menu does: craftItem on the mirror, whose
// own pre-run is the lane's gate (it asks the host and cancels the local run).
void Ask(coop::net::Session& s) {
    if (g_walk) coop::director::CancelBackgroundWalk(*g_walk);
    g_asked = true;
    if (SaveHolds(kRecipe) == 1) return Invalid("the client's save already knows the recipe");
    void* const bench = coop::element::LivePropActor(static_cast<coop::element::ElementId>(g_benchEid));
    if (!bench) return Invalid("no mirror of the bench");
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(bench), L"craftItem"));
    const int32_t off = f.valid() ? f.ParamOffset(L"result") : -1;
    if (off < 0 || !ue_wrap::field_io::WriteFStringField(f.data(), off, kPick)) return Invalid("the client's craftItem does not read");
    const CS::Tally before = CS::Counters();
    if (!ue_wrap::Call(bench, f)) return Invalid("the client's craftItem did not run");
    Fact("picked %ls at the bench (asked %u -> %u)", kPick, before.asked, CS::Counters().asked);
    DM::Send(s, DM::Tag::kCraft, kAsked);
    Go(CSt::WaitDone);
}

// The joiner's verdict, once the host says its world is whole: the host crafted while this client loaded, so the save it was
// admitted with cannot hold that recipe, and the world-ready replay of the host's list is the only thing that can teach it.
void JudgeJoiner() {
    const int holds = SaveHolds(kJoinRecipe);
    Fact("the host says the world is whole; the save %s the recipe %ls (recipes taken live: %u)", holds == 1 ? "holds" : "lacks",
         kJoinRecipe, CS::Counters().recipesTaken);
    if (holds == 1 && CS::Counters().recipesTaken >= 1) Pass("the joiner's save holds the host's recipe");
    else if (holds == 1) Invalid("the save holds the recipe with no recipe taken live: it came by another path");
    else Fail("the save lacks the recipe");
    Go(CSt::Finished);
}

// Both mirrors and the save, once the host says the craft stands: the ingot's mirror gone, the product's present, the recipe in
// this save's book.
void Judge() {
    if (JoinMode() && !g_asked) return JudgeJoiner();   // a client that never asked is the joiner: the host crafted while it loaded
    void* const bench = coop::element::LivePropActor(static_cast<coop::element::ElementId>(g_benchEid));
    ue_wrap::FVector centre{};
    if (!bench || !BoxCentre(bench, centre)) return Invalid("the bench's mirror left the client's world");
    const Tally t = TallyAt(centre);
    if (t.ingots != 0 || t.scraps < 1) {
        Late("the client's mirrors never settled: the ingot's is not gone or no scrap metal's mirror stands", kBoundMs);
        return;
    }
    if (JoinMode() && g_asked) {
        // Life 1 of the join run judges the craft's effect only: the book is the joiner's to prove in life 2.
        UE_LOGI("[CRAFT-DRILL] client join life 1 DONE");
        Go(CSt::Finished);
        return;
    }
    const int holds = SaveHolds(kRecipe);
    Fact("mirrors settled (%d scrap); the save %s the recipe", t.scraps, holds == 1 ? "holds" : "lacks");
    if (holds < 0) return Invalid("the client's save's learned list does not read");
    if (holds == 0) return Fail("the save lacks the recipe");
    Pass("the craft ran on the host and reached this client");
    Go(CSt::Finished);
}

// The joiner's book read for the host's second recipe, logged where it is read. Only the first-tick read judges: a save that knows
// the recipe there was cut after the host's craft and the arm proves nothing; the world-ready read is a log line only, since the
// host's replay may have taught it by then. False when the run ended on it.
bool CarriedRecipe(const char* when, bool judges) {
    const int carried = SaveHolds(kJoinRecipe);
    if (carried < 0 && !judges) return true;
    if (carried < 0) {
        Invalid("the joiner's save's learned list does not read");
        return false;
    }
    Fact("%s: the save %s %ls (world-ready announced %d, recipes taken live %u)", when, carried == 1 ? "holds" : "lacks",
         kJoinRecipe, MayStart() ? 1 : 0, CS::Counters().recipesTaken);
    if (carried == 1 && judges) {
        Invalid("the save carried the recipe");
        return false;
    }
    return true;
}

}  // namespace

void ClientTick(coop::net::Session& s) {
    void* const me = coop::players::Registry::Get().Local();
    if (!me || !R::IsLive(me)) return;
    if (g_c != CSt::WaitReady && PeerEnded()) return EndedByPeer();
    // The first moment this life has a player and a readable book, ahead of the world-ready announce: the book as the joiner's
    // own save made it, before any recipe the host sends at world-ready.
    if (JoinMode() && g_c == CSt::WaitReady && !g_carriedRead && SaveHolds(kJoinRecipe) >= 0) {
        g_carriedRead = true;
        if (!CarriedRecipe("at the first tick with a player", true)) return;
    }
    switch (g_c) {
    case CSt::WaitReady:
        if (!MayStart()) return;
        Fact("in the host's world");
        if (JoinMode() && !CarriedRecipe("at world-ready", false)) return;
        Go(CSt::WaitBench);
        return;
    case CSt::WaitBench:
        // The host's first word of a life names its bench by element id; a joiner of a later life then gets "done" once its
        // world is whole, so it needs no walk and waits for the word.
        if (MarkersSince() == 0) {
            Late("the host never named its bench", kBoundMs);
            return;
        }
        g_benchEid = MarkerToken(0);
        if (g_benchEid <= kAskNow) return Invalid("the host's first word %u names no bench", g_benchEid);
        if (MarkersSince() >= 2 && MarkerToken(1) == kDone) {
            Fact("the host says the craft stands (a join)");
            Go(CSt::Settle);
            return;
        }
        StartWalk();
        return;
    case CSt::Walk:
        if (MarkersSince() >= 2) {
            const uint32_t word = MarkerToken(1);
            if (word == kDone) {
                if (g_walk) coop::director::CancelBackgroundWalk(*g_walk);
                Fact("the host says the craft stands (a join)");
                Go(CSt::Settle);
                return;
            }
            if (word == kAskNow) {
                Ask(s);
                return;
            }
        }
        if (g_walk && g_walk->state.load() == 2) return Invalid("the walk to the bench did not arrive");
        Late("the host never said to ask", kWalkBoundMs);
        return;
    case CSt::WaitDone:
        if (MarkersSince() < 3 || MarkerToken(2) != kDone) {
            Late("the host never said the craft was done", kBoundMs);
            return;
        }
        Fact("the host says the craft is done");
        Go(CSt::Settle);
        return;
    case CSt::Settle:
        Judge();
        return;
    case CSt::Finished:
        return;
    }
}

void ClientOnDisconnect() {
    g_c = CSt::WaitReady;
    if (g_walk) coop::director::CancelBackgroundWalk(*g_walk);
    g_walk.reset();
    g_benchEid = 0;
    g_asked = false;
    g_carriedRead = false;
    NewLife();
}

}  // namespace coop::dev::craft_drill::detail
