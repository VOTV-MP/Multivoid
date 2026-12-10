// coop/dev/craft_drill_host.cpp -- the host's steps of the craft drill: it stands a workbench with one iron ingot in its box,
// says "ask now" once the client's puppet is beside the bench, judges what the host ran for the client and, when the craft has
// settled on the host, says "done". In the join arm it then crafts a second recipe while the next client loads and tells that
// joiner once its world is whole. See coop/dev/craft_drill.h. The log, the verdict and the reads are craft_drill.cpp.

#include "craft_drill_detail.h"

#include "coop/dev/drill_marker.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/craft_sync.h"
#include "coop/props/prop_snapshot.h"
#include "coop/save/join_window_baseline.h"

#include "coffee_drill_detail.h"  // co-located private header: SpawnProp (a prop of a class, named by a row)
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"

#include <cmath>
#include <string>

namespace coop::dev::craft_drill::detail {

namespace CD = coop::dev::coffee_drill::detail;
namespace DM = coop::dev::drill_marker;
namespace CS = coop::craft_sync;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;

namespace {

enum class HS { Start, WaitBench, WaitIngot, WaitNear, WaitAsked, WaitSettle, Done };
HS g_h = HS::Start;
ue_wrap::CachedObjRef g_bench;
uint32_t g_benchEid = 0;
uint64_t g_stepAt = 0;
CS::Tally g_before{};
bool g_crafted = false;     // the craft ran and settled: the join arm's next client is crafted for and told
enum class JS { WaitLeave, WaitPeer, WaitCement, WaitWhole };
JS g_j = JS::WaitLeave;
uint64_t g_jAt = 0;

void JGo(JS s) {
    g_j = s;
    g_jAt = Now();
}

void Go(HS s) {
    g_h = s;
    g_stepAt = Now();
}

bool Late(const char* why, uint64_t boundMs) {
    if (Now() - g_stepAt <= boundMs) return false;
    Invalid("%s", why);
    return true;
}

bool MayStart(coop::net::Session& s) {
    return s.IsSlotWorldReady(1) && coop::prop_snapshot::IsBracketClosed(1) && !coop::join_window_baseline::IsLateWindowOpen(1);
}

// The bench's class and its parents, as the game links them: the kind arm's proof that its bench is a workbench's kind.
std::wstring ChainOf(void* bench) {
    std::wstring out;
    int hops = 0;
    for (void* c = bench ? R::ClassOf(bench) : nullptr; c && hops < 4; c = R::SuperStructOf(c), ++hops)
        out += (out.empty() ? L"" : L" < ") + R::ToString(R::NameOf(c));
    return out;
}

// A workbench (the kind arm: a portable bench) two metres before the host's player.
void SpawnBench() {
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    if (!me || !E::TryGetActorLocation(me, at)) return;
    const ue_wrap::FVector fwd = E::GetActorForwardVector(me);
    const ue_wrap::FVector to{at.X + fwd.X * 200.f, at.Y + fwd.Y * 200.f, at.Z - 60.f};
    g_bench.Set(CD::SpawnProp(KindMode() ? kKindClass : kBenchClass, to, nullptr));
    Fact("spawned a %ls two metres ahead (spawned %d; class %ls)", KindMode() ? L"portable bench" : L"workbench",
         g_bench.Get() ? 1 : 0, ChainOf(g_bench.Get()).c_str());
    Go(HS::WaitBench);
}

void* Bench() { return g_bench.Get(); }

// The distance from the client's puppet to the bench in centimetres, or -1 while either does not read: the host reads the
// puppet, as the lane's own reach check does.
float PuppetDistance(void* bench) {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(1);
    void* const body = rp && rp->valid() ? rp->GetActor() : nullptr;
    ue_wrap::FVector at{}, me{};
    if (!body || !E::TryGetActorLocation(bench, at) || !E::TryGetActorLocation(body, me)) return -1.f;
    const float dx = at.X - me.X, dy = at.Y - me.Y, dz = at.Z - me.Z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

float g_lastSaid = -1e9f;   // the distance the wait last said, so a stalled wait explains itself without a line per frame
bool g_captured = false;    // the host cut the joiner's world (join_capture::TakeAtCut), after the first life's craft stood
uint64_t g_hereAt = 0;      // when the next client was first seen connected

// The join arm, after the craft stood and the first client left. While the next client is connected and not yet world-ready
// (its save is the capture it took at its join), the host crafts a second recipe on its own bench, so the joiner's save cannot
// hold it: only the world-ready replay of the host's list can teach it. Then the joiner is told once its world is whole.
bool StillLoading(coop::net::Session& s, const char* what) {
    if (!s.HasPeerConn(1)) Invalid("the joiner left before %s", what);
    else if (s.IsSlotWorldReady(1)) Invalid("the joiner was world-ready before %s", what);
    else return true;
    return false;
}

void TellJoiner(coop::net::Session& s) {
    if (!g_crafted || !JoinMode()) return;
    const bool here = s.HasPeerConn(1);
    switch (g_j) {
    case JS::WaitLeave:
        if (!here) {
            g_captured = false;
            g_hereAt = 0;
            JGo(JS::WaitPeer);
        }
        return;
    case JS::WaitPeer: {
        if (!here) return;
        void* const bench = Bench();
        ue_wrap::FVector centre{};
        if (!bench || !BoxCentre(bench, centre)) return Invalid("the workbench left the host's world");
        if (s.IsSlotWorldReady(1)) return Invalid("the joiner was world-ready before the host's second craft could start");
        if (!g_captured) {
            // The joiner's save is cut at an instant of the host's (join_capture::TakeAtCut): crafting before it would put the
            // recipe in the blob, and the arm would prove nothing.
            if (!g_hereAt) g_hereAt = Now();
            else if (Now() - g_hereAt > kBoundMs) Invalid("the host never cut the joiner's world");
            return;
        }
        if (SaveHolds(kJoinRecipe) == 1) return Invalid("the host's save already knows the join recipe");
        if (!CD::SpawnProp(L"prop_C", centre, kCement)) return Invalid("the cement did not spawn");
        Fact("a joiner is connected and loading -- spawned cement in the bench's box");
        JGo(JS::WaitCement);
        return;
    }
    case JS::WaitCement: {
        if (!StillLoading(s, "the host's second craft ran")) return;
        void* const bench = Bench();
        ue_wrap::FVector centre{};
        if (!bench || !BoxCentre(bench, centre)) return Invalid("the workbench left the host's world");
        if (TallyAt(centre).cements < 1) {
            if (Now() - g_jAt > kBoundMs) Invalid("the cement never took an element id in the bench's box");
            return;
        }
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(bench), L"craftItem"));
        const int32_t off = f.valid() ? f.ParamOffset(L"result") : -1;
        if (off < 0 || !ue_wrap::field_io::WriteFStringField(f.data(), off, kJoinPick))
            return Invalid("the host's craftItem does not read");
        if (!ue_wrap::Call(bench, f)) return Invalid("the host's craftItem did not run");
        const int holds = SaveHolds(kJoinRecipe);
        Fact("the host crafted %ls while the joiner loads: its save %s the recipe", kJoinPick, holds == 1 ? "holds" : "lacks");
        if (holds != 1) return Invalid("the host's craft taught its save nothing");
        JGo(JS::WaitWhole);
        return;
    }
    case JS::WaitWhole:
        if (!here) return Invalid("the joiner left before its world was whole");
        if (!MayStart(s)) return;
        DM::SendToSlot(s, 1, DM::Tag::kCraft, g_benchEid);   // the joiner's first word: which bench the craft stands at
        DM::SendToSlot(s, 1, DM::Tag::kCraft, kDone);
        Fact("the joiner is whole in slot 1 -- told it the craft stands");
        g_captured = false;
        JGo(JS::WaitLeave);
        return;
    }
}

}  // namespace

void HostTick(coop::net::Session& s) {
    if (g_h == HS::Done) {
        if (PeerEnded()) return EndedByPeer();
        return TellJoiner(s);
    }
    if (g_h != HS::Start && PeerEnded()) return EndedByPeer();
    switch (g_h) {
    case HS::Start: {
        if (!MayStart(s)) return;
        if (SaveHolds(kRecipe) == 1) return Invalid("the host's save already knows the recipe");
        SpawnBench();
        return;
    }
    case HS::WaitBench: {
        void* const bench = Bench();
        if (!bench) return Invalid("the workbench did not spawn");
        const coop::element::ElementId eid = coop::element::Registry::Get().EidForActor(bench);
        if (eid == coop::element::kInvalidId) {
            Late("the workbench never took an element id", kBoundMs);
            return;
        }
        g_benchEid = static_cast<uint32_t>(eid);
        if (g_benchEid <= kAskNow) return Invalid("the bench's element id %u collides with a marker word", g_benchEid);
        ue_wrap::FVector centre{};
        if (!BoxCentre(bench, centre)) return Invalid("the bench's box centre does not read");
        if (!CD::SpawnProp(L"prop_C", centre, kIngot)) return Invalid("the iron ingot did not spawn");
        Fact("bench eid %u, an iron ingot spawned at its box centre (%.0f, %.0f, %.0f)", g_benchEid, centre.X, centre.Y,
             centre.Z);
        DM::SendToSlot(s, 1, DM::Tag::kCraft, g_benchEid);   // the first word of the life: which bench is the drill's
        Go(HS::WaitIngot);
        return;
    }
    case HS::WaitIngot: {
        void* const bench = Bench();
        ue_wrap::FVector centre{};
        if (!bench || !BoxCentre(bench, centre)) return Invalid("the workbench left the host's world");
        if (TallyAt(centre).ingots < 1) {
            Late("the iron ingot never took an element id in the bench's box", kBoundMs);
            return;
        }
        Fact("the ingot stands in the bench's box; waiting for the client's puppet to come beside it");
        Go(HS::WaitNear);
        return;
    }
    case HS::WaitNear: {
        void* const bench = Bench();
        ue_wrap::FVector centre{};
        if (!bench || !BoxCentre(bench, centre)) return Invalid("the workbench left the host's world");
        const float dist = PuppetDistance(bench);
        if (dist < 0.f || dist > kPuppetNearCm) {
            if (std::fabs(dist - g_lastSaid) > 100.f) {
                g_lastSaid = dist;
                if (dist < 0.f) Fact("the client's puppet or the bench does not read yet");
                else Fact("the client's puppet is %.1f m from the bench", dist / 100.f);
            }
            Late("the client's puppet never came beside the bench", kWalkBoundMs);
            return;
        }
        const Tally t = TallyAt(centre);
        if (t.ingots < 1 || t.scraps != 0) return Invalid("the bench's box is not clean (%d ingot(s), %d scrap)", t.ingots, t.scraps);
        g_before = CS::Counters();
        MarkBase();
        DM::SendToSlot(s, 1, DM::Tag::kCraft, kAskNow);
        Fact("the client's puppet is beside the bench -- told it to ask now (taken %u, refused %u)", g_before.taken,
             g_before.refused);
        Go(HS::WaitAsked);
        return;
    }
    case HS::WaitAsked: {
        if (MarkersSince() == 0) {
            Late("the client never said it had asked", kBoundMs);
            return;
        }
        const CS::Tally now = CS::Counters();
        if (now.refused != g_before.refused)
            return Invalid("the host refused the client's ask (out of reach, too fast, a malformed pick or the host's feedback "
                           "seams not up: see its craft_sync line)");
        if (now.taken == g_before.taken) return Fail("the host ran no craft for the client");
        Fact("the host ran the client's craft (taken %u -> %u); waiting for its own world to settle", g_before.taken, now.taken);
        Go(HS::WaitSettle);
        return;
    }
    case HS::WaitSettle: {
        void* const bench = Bench();
        ue_wrap::FVector centre{};
        if (!bench || !BoxCentre(bench, centre)) return Invalid("the workbench left the host's world");
        const Tally t = TallyAt(centre);
        if (t.ingots != 0 || t.scraps < 1) {
            Late("the host's own world never settled: the ingot is not gone or no scrap metal was born", kBoundMs);
            return;
        }
        DM::SendToSlot(s, 1, DM::Tag::kCraft, kDone);
        g_crafted = true;
        Fact("the ingot is gone and %d scrap metal stands on the host -- told the client the craft is done", t.scraps);
        Go(HS::Done);
        return;
    }
    case HS::Done:
        return;
    }
}

// The host cut slot `peerSlot`'s world (join_capture::TakeAtCut): a joiner after the first life's craft may now be crafted for.
void HostNoteCaptured(int peerSlot) {
    if (peerSlot != 1 || !g_crafted || !JoinMode() || g_j != JS::WaitPeer || g_captured) return;
    g_captured = true;
    Fact("the joiner's world was cut -- the host may craft now");
}

// A session end before the craft stood is a run that did not happen: the first step again. A craft that stood is kept for the
// joiner of the next life.
void HostOnDisconnect() {
    if (g_crafted || g_h == HS::Done) return;
    g_h = HS::Start;
    g_lastSaid = -1e9f;
    g_bench.Reset();
    g_benchEid = 0;
}

}  // namespace coop::dev::craft_drill::detail
