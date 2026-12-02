// harness/autotest/autotest_ambient_field.cpp -- TEST-ONLY: one set of hexahive holes and beehive branches across two peers.
//
// A hexahive field stands on the host before the client joins, and the host ends one beehive branch once the joiner's world is
// taken. The joiner's branches from the save must bind to the host's by key with no copy beside them, every nest-holding branch
// must hold its nest, the census-end must end the loaded branch the host lacks, and the field of holes must be the host's. Then
// the host's own beehive body makes a branch whose nest and end reach the client, the nest's end by the prop lane. The client's
// hexahive, beehive and mannequin spawner rows refuse, read from the gate's counters. Three warp arrows (arirShipVanishing_C) stand
// before the join and one ends after the joiner's world is taken: the joiner must hold the other two at their places and every loaded
// arrow must be bound or ended by the census; an arrow made after the join, and its end, must cross. A FAIL ends the run at once.
// The host says the one verdict, `rig: VERDICT ambient-field PASS|FAIL`, over both peers' fails and the rejoined life's (a wait
// that ends on no event says `rig: VERDICT ambient-field INVALID`, the same prefix): the client's second life
// (VOTVCOOP_AMBIENT_FIELD_REJOIN=1, set by the rig for it) is a new load and a new census. Gated by VOTVCOOP_RUN_AMBIENT_FIELD;
// the folder is VOTVCOOP_CAN_DIR. Red arms: VOTVCOOP_AMBIENT_FIELD_RED.

#include "harness/autotest.h"
#include "harness/autotest/peer_signal.h"
#include "harness/session_runtime.h"

#include "coop/config/config.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/save/save_transfer.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/ambient_fixture_sync.h"
#include "coop/world/spawn_authority.h"
#include "ue_wrap/actors/ambient_creature.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <string>
#include <vector>

namespace harness::autotest {
namespace {

namespace AC = ue_wrap::ambient_creature;
namespace E = ue_wrap::engine;
namespace R = ue_wrap::reflection;
namespace OI = ue_wrap::object_index;
namespace PS = harness::autotest::peer_signal;
using PS::Await;
using PS::AwaitText;
using PS::Mark;

int g_fails = 0;

template <class Fn>
void OnGameThread(Fn&& fn) {
    ue_wrap::game_thread::RunAndWait([&fn](std::atomic<int>& d) { fn(); d.store(1); });
}

// A readiness wait on a state the game thread reads. A judged wait (`abort` false) ends in the caller's check.
template <class Pred>
bool WaitGT(const char* what, int seconds, Pred pred, bool abort = true) {
    return PS::WaitFor(what, seconds, [&] {
        bool ok = false;
        OnGameThread([&] { ok = pred(); });
        return ok;
    }, abort);
}

void Check(bool ok, const char* what) {
    UE_LOGI("ambient-field: %hs %hs", ok ? "PASS" : "FAIL", what);
    if (!ok) ++g_fails;
}

// A peer's fails count as it left it in its done signal; text that is no count is a fail.
int ParseFails(const std::string& text) {
    char* end = nullptr;
    const long n = std::strtol(text.c_str(), &end, 10);
    return end != text.c_str() && n >= 0 ? static_cast<int>(n) : 1;
}

void* FirstOf(const wchar_t* cls) {
    void* found = nullptr;
    if (void* c = OI::ClassByName(cls))
        OI::ForEachInstance(c, [](void* ctx, void* obj, int32_t) {
            if (R::IsLive(obj) && !R::NameStartsWith(R::NameOf(obj), L"Default__")) *static_cast<void**>(ctx) = obj;
        }, &found);
    return found;
}

size_t CountOf(const wchar_t* cls) {
    size_t n = 0;
    if (void* c = OI::ClassByName(cls))
        OI::ForEachInstance(c, [](void* ctx, void* obj, int32_t) {
            if (R::IsLive(obj) && !R::NameStartsWith(R::NameOf(obj), L"Default__")) ++*static_cast<size_t*>(ctx);
        }, &n);
    return n;
}

// The live actor of `cls` within `cm` of `at`, or null.
void* ActorNear(const wchar_t* cls, const ue_wrap::FVector& at, float cm) {
    struct Ctx {
        ue_wrap::FVector at;
        float cm;
        void* found;
    } ctx{at, cm, nullptr};
    if (void* c = OI::ClassByName(cls))
        OI::ForEachInstance(c, [](void* p, void* obj, int32_t) {
            auto* x = static_cast<Ctx*>(p);
            ue_wrap::FVector l{};
            if (!R::IsLive(obj) || R::NameStartsWith(R::NameOf(obj), L"Default__") || !E::TryGetActorLocation(obj, l)) return;
            const float dx = l.X - x->at.X, dy = l.Y - x->at.Y, dz = l.Z - x->at.Z;
            if (dx * dx + dy * dy + dz * dz <= x->cm * x->cm) x->found = obj;
        }, &ctx);
    return ctx.found;
}

// One run of a spawner's own function.
bool RunSpawner(const wchar_t* cls, const wchar_t* function, bool withDelta) {
    void* ticker = FirstOf(cls);
    void* fn = ticker ? R::FindDispatchFunctionCached(R::ClassOf(ticker), function) : nullptr;
    if (!fn) return false;
    ue_wrap::ParamFrame f(fn);
    if (!f.valid()) return false;
    if (withDelta) f.Set<float>(L"DeltaSeconds", 0.016f);
    return ue_wrap::Call(ticker, f);
}

// ---- what the two peers compare ----

// A sum of every place: two lists hold the same places when the counts and these agree.
struct Field {
    size_t n = 0;
    double x = 0, y = 0, z = 0;
};

Field FieldOf(const std::vector<void*>& v) {
    Field f;
    for (void* a : v) {
        ue_wrap::FVector at{};
        if (!E::TryGetActorLocation(a, at)) continue;
        ++f.n;
        f.x += at.X;
        f.y += at.Y;
        f.z += at.Z;
    }
    return f;
}

Field ReadField(bool branches) {
    std::vector<void*> v;
    if (branches) AC::ListBranches(v);
    else AC::ListHoles(v);
    return FieldOf(v);
}

// The picnic's warp arrows that stand.
Field ReadShips() {
    std::vector<void*> v;
    AC::ListShips(v);
    return FieldOf(v);
}

bool SameField(const Field& a, const Field& b) {
    const double tol = 2.0 * static_cast<double>((std::max<size_t>)(a.n, 1));
    return a.n == b.n && std::fabs(a.x - b.x) < tol && std::fabs(a.y - b.y) < tol && std::fabs(a.z - b.z) < tol;
}

// The branches whose nest is live: a branch the save brought links its nest by key, and a copy is given its nest by the lane.
size_t BranchesWithNest() {
    std::vector<void*> v;
    AC::ListBranches(v);
    size_t n = 0;
    for (void* b : v) {
        std::wstring key;
        void* hive = nullptr;
        if (AC::ReadBranch(b, key, hive) && hive) ++n;
    }
    return n;
}

struct Audit {
    Field branches;
    size_t withNest = 0;
    Field holes;
    Field ships;
};

Audit ReadAudit() {
    Audit a;
    a.branches = ReadField(true);
    a.withNest = BranchesWithNest();
    a.holes = ReadField(false);
    a.ships = ReadShips();
    return a;
}

std::string Pack(const Audit& a) {
    char b[400];
    std::snprintf(b, sizeof(b), "%zu %.1f %.1f %.1f %zu %zu %.1f %.1f %.1f %zu %.1f %.1f %.1f", a.branches.n, a.branches.x, a.branches.y,
                  a.branches.z, a.withNest, a.holes.n, a.holes.x, a.holes.y, a.holes.z, a.ships.n, a.ships.x, a.ships.y, a.ships.z);
    return b;
}

bool Unpack(const std::string& text, Audit& a) {
    std::istringstream in(text);
    return static_cast<bool>(in >> a.branches.n >> a.branches.x >> a.branches.y >> a.branches.z >> a.withNest >> a.holes.n >> a.holes.x >>
                             a.holes.y >> a.holes.z >> a.ships.n >> a.ships.x >> a.ships.y >> a.ships.z);
}

std::string Place(const ue_wrap::FVector& v) {
    char b[96];
    std::snprintf(b, sizeof(b), "%.1f %.1f %.1f", v.X, v.Y, v.Z);
    return b;
}

// ---- the host ----

// The last branch ends: a branch the host no longer has, which a joiner's load may still carry.
bool CutBranch() {
    std::vector<void*> v;
    AC::ListBranches(v);
    return !v.empty() && AC::Destroy(v.back());
}

void* NewBranch(const std::vector<void*>& before) {
    std::vector<void*> v;
    AC::ListBranches(v);
    for (void* a : v)
        if (std::find(before.begin(), before.end(), a) == before.end()) return a;
    return nullptr;
}

// A joiner's world is taken: from there the host's changes reach it only through the lanes' own replay, so a branch ended now is
// one the joiner's load carries and the host lacks. The world is the joiner's own when the slot's capture count passes
// `capturesBefore`, the count an earlier occupant left; the slot's taken flag alone still stands from that occupant.
void CutAfterWorldTaken(int budgetSeconds, const char* what, uint32_t capturesBefore) {
    WaitGT("the host took the joiner's world", budgetSeconds,
           [capturesBefore] { return coop::save_transfer::WorldCapturesFor(1) > capturesBefore; });
    bool cut = false;
    OnGameThread([&] { cut = CutBranch(); });
    Check(cut, what);
}

void HostBody(int& rejoinFails, int& clientFails) {
    const uint32_t life1Gen = harness::session_runtime::Session().peerGenerationForSlot(1);
    WaitGT("the host's player", 240, [] { return coop::players::Registry::Get().Local() != nullptr; });

    // A real hive's own begin play beside the base: its field of holes and its self-destroy, before anyone joins.
    OnGameThread([&] {
        ue_wrap::FVector me{};
        void* pawn = coop::players::Registry::Get().Local();
        void* cls = OI::ClassByName(L"hexahiveSPawner_C");
        if (!cls) cls = R::FindClass(L"hexahiveSPawner_C");
        if (cls && pawn && E::TryGetActorLocation(pawn, me)) E::SpawnActor(cls, {me.X + 1500.f, me.Y, me.Z + 200.f});
    });
    WaitGT("the hive's field stands and its spawner is gone", 30, [] { return ReadField(false).n > 0 && CountOf(L"hexahiveSPawner_C") == 0; },
           false);
    OnGameThread([&] {
        Check(ReadField(false).n > 0, "the hive's own body made a field of holes");
        Check(CountOf(L"hexahiveSPawner_C") == 0, "the hive's spawner destroyed itself");
    });

    // The picnic's three warp arrows, standing before anyone joins: the host's births record sees them, and the join names them.
    // One ends after the joiner's world is taken, so the joiner's load may carry an arrow the host lacks, for the census-end.
    OnGameThread([&] {
        ue_wrap::FVector me{};
        void* pawn = coop::players::Registry::Get().Local();
        if (pawn && E::TryGetActorLocation(pawn, me)) {
            AC::SpawnFixtureOf(L"arirShipVanishing_C", {me.X, me.Y + 1500.f, me.Z + 100.f}, {0.f, 0.f, 0.f});
            AC::SpawnFixtureOf(L"arirShipVanishing_C", {me.X + 300.f, me.Y + 1500.f, me.Z + 100.f}, {0.f, 90.f, 0.f});
            AC::SpawnFixtureOf(L"arirShipVanishing_C", {me.X + 600.f, me.Y + 1500.f, me.Z + 100.f}, {0.f, 180.f, 0.f});
        }
    });
    // The arrows come into the index a tick after their spawns return: the wait is the event, and a lapse says INVALID.
    WaitGT("the picnic's three warp arrows stand on the host", 30, [] { return ReadShips().n >= 3; });
    OnGameThread([&] { Check(ReadShips().n >= 3, "the picnic's three warp arrows stand on the host"); });

    // Two branches the beehive spawner's own body makes, nests and all, before anyone joins: a fresh game has none, and the
    // join checks below judge the save's branches. The joiner's load carries both; the host ends one after its world is taken
    // and keeps the other. A branch that never comes is INVALID, never a FAIL of the lane under test.
    for (int i = 0; i < 2; ++i) {
        std::vector<void*> had;
        OnGameThread([&] { AC::ListBranches(had); });
        WaitGT("the beehive spawner's own body made a branch before the join", 120, [&] {
            RunSpawner(L"ticker_beehiveSpawner_C", L"Spawn", false);
            return NewBranch(had) != nullptr;
        });
    }
    WaitGT("both branches hold their nests", 30, [] { return BranchesWithNest() >= 2; });

    CutAfterWorldTaken(480, "the host ended a branch after the joiner's world was taken", 0);
    bool cutShip = false;
    OnGameThread([&] {
        std::vector<void*> v;
        AC::ListShips(v);
        cutShip = !v.empty() && AC::Destroy(v.back());
    });
    Check(cutShip, "the host ended a warp arrow after the joiner's world was taken");
    uint32_t life1Captures = 0;
    OnGameThread([&] { life1Captures = coop::save_transfer::WorldCapturesFor(1); });
    if (!Await("client_in", 480)) return;
    Audit audit;
    OnGameThread([&] { audit = ReadAudit(); });
    Mark("join_a", Pack(audit));
    std::string joinAck;
    if (!AwaitText("join_a_done", joinAck, 240) || joinAck == "ABORT") return;   // the client's FAIL is known: no later leg runs

    // A hole the host ends, and a branch its own beehive body makes. A hole's end is each viewer's, so the client keeps its hole.
    ue_wrap::FVector holeAt{};
    OnGameThread([&] {
        std::vector<void*> v;
        AC::ListHoles(v);
        if (!v.empty() && E::TryGetActorLocation(v.back(), holeAt)) AC::Destroy(v.back());
    });
    std::vector<void*> had;
    OnGameThread([&] { AC::ListBranches(had); });
    void* branch = nullptr;
    WaitGT("the beehive spawner's own body made a branch", 120, [&] {
        RunSpawner(L"ticker_beehiveSpawner_C", L"Spawn", false);
        return (branch = NewBranch(had)) != nullptr;
    }, false);
    Check(branch != nullptr, "the beehive spawner's own body made a branch");
    if (!branch) return;
    ue_wrap::FVector at{}, nestAt{};
    WaitGT("the branch has its nest", 30, [&] {
        std::wstring key;
        void* hive = nullptr;
        return AC::ReadBranch(branch, key, hive) && hive && E::TryGetActorLocation(hive, nestAt) && E::TryGetActorLocation(branch, at);
    }, false);
    OnGameThread([&] { Check(!(nestAt.X == 0.f && nestAt.Y == 0.f && nestAt.Z == 0.f), "the host's branch has its nest"); });
    Mark("branch", Place(at) + " " + Place(nestAt) + " " + Place(holeAt));
    if (!Await("branch_seen", 240)) return;
    OnGameThread([&] { AC::Destroy(branch); });
    Mark("branch_end");
    if (!Await("branch_end_done", 240)) return;

    // A warp arrow made after the join, and its end: both cross on the fixture lane.
    void* arrow = nullptr;
    ue_wrap::FVector arrowAt{};
    OnGameThread([&] {
        ue_wrap::FVector me{};
        void* pawn = coop::players::Registry::Get().Local();
        if (pawn && E::TryGetActorLocation(pawn, me)) {
            arrowAt = {me.X - 1500.f, me.Y, me.Z + 100.f};
            arrow = AC::SpawnFixtureOf(L"arirShipVanishing_C", arrowAt, {0.f, 0.f, 0.f});
        }
    });
    Check(arrow != nullptr, "a warp arrow made on the host after the join");
    if (!arrow) return;
    Mark("ship", Place(arrowAt));
    std::string shipAck;
    if (!AwaitText("ship_seen", shipAck, 240) || shipAck == "ABORT") return;
    OnGameThread([&] { AC::Destroy(arrow); });
    Mark("ship_end");
    if (!AwaitText("ship_end_done", shipAck, 240) || shipAck == "ABORT") return;

    // The client's first life ends on its done signal; the rig then kills it, and the host sees its slot's occupant change.
    std::string clientText;
    clientFails = AwaitText("client_done", clientText, 120) ? ParseFails(clientText) : 1;
    Mark("host_ack");
    if (!PS::WaitFor("the client's life 1 gone from slot 1", 300, [life1Gen] {
            auto& s = harness::session_runtime::Session();
            return !s.IsSlotConnected(1) || s.peerGenerationForSlot(1) != life1Gen;
        })) {
        rejoinFails = 1;
        return;
    }
    CutAfterWorldTaken(400, "the host ended a branch after the rejoiner's world was taken", life1Captures);
    if (!Await("rejoin_ready", 400)) return;
    Audit second;
    OnGameThread([&] { second = ReadAudit(); });
    Mark("join_b", Pack(second));
    std::string rejoinText;
    rejoinFails = AwaitText("rejoin_done", rejoinText, 400) ? ParseFails(rejoinText) : 1;   // no word is no pass
}

void RunHost() {
    int rejoinFails = 1, clientFails = 1;
    HostBody(rejoinFails, clientFails);
    const bool pass = g_fails == 0 && clientFails == 0 && rejoinFails == 0;
    coop::rig_verdict::Say("ambient-field", pass ? coop::rig_verdict::Outcome::Pass : coop::rig_verdict::Outcome::Fail,
                           "host=%d client=%d rejoin=%d", g_fails, clientFails, rejoinFails);
    UE_LOGI("ambient-field: DONE on host fails=%d", g_fails);
}

// ---- the client ----

bool WorldReady() {
    return WaitGT("this client's world", 240, [] {
        return coop::players::Registry::Get().Local() && coop::net_pump::HasAnnouncedWorldReady();
    });
}

// The hexahive, beehive and mannequin rows refuse on this client: each spawner's body is run here, and its refusal count must rise.
void CheckRefusals() {
    struct Spawner {
        const wchar_t* cls;
        const wchar_t* function;
        bool           withDelta;
        const char*    tag;
    };
    const Spawner spawners[] = {
        {L"ticker_hexahiveSpawner_C", L"ReceiveTick", true, "hexahiveSpawner.ReceiveTick"},
        {L"ticker_beehiveSpawner_C", L"Spawn", false, "beehiveSpawner.spawn"},
        {L"ticker_mannequinSpawner_C", L"ReceiveTick", true, "mannequinSpawner.ReceiveTick"},
    };
    for (const Spawner& s : spawners) {
        uint64_t before = 0, after = 0;
        OnGameThread([&] {
            before = coop::spawn_authority::RefusalCount(s.tag);
            RunSpawner(s.cls, s.function, s.withDelta);
            after = coop::spawn_authority::RefusalCount(s.tag);
        });
        char what[96];
        std::snprintf(what, sizeof(what), "the client's %s body is refused (%llu -> %llu)", s.tag, static_cast<unsigned long long>(before),
                      static_cast<unsigned long long>(after));
        Check(after > before, what);
    }
}

// The join, judged against what the host read once its replay was due: the census-end is the end of that replay.
void JoinAudit(const Audit& host) {
    WaitGT("the join's census-end", 180, [] { return coop::ambient_fixture_sync::Read().censusEnds >= 1; });
    Audit here;
    WaitGT("the join's branches and holes match the host's", 30, [&] {
        here = ReadAudit();
        return SameField(here.branches, host.branches) && SameField(here.holes, host.holes);
    }, false);
    UE_LOGI("ambient-field: branches here=%zu host=%zu, holes here=%zu host=%zu", here.branches.n, host.branches.n, here.holes.n, host.holes.n);
    Check(SameField(here.branches, host.branches), "a joiner has the host's branches, at its places");
    Check(SameField(here.holes, host.holes), "a joiner has the hive's field, every hole at the host's place");
    // The census-end is the join's last word, and the arrows the host holds came before it: judged at that event, no wait.
    OnGameThread([&] {
        const Field here = ReadShips();
        const coop::ambient_fixture_sync::Counters c = coop::ambient_fixture_sync::Read();
        UE_LOGI("ambient-field: warp arrows here=%zu host=%zu, loaded=%llu bound=%llu census-ended=%llu", here.n, host.ships.n,
                static_cast<unsigned long long>(c.shipsLoaded), static_cast<unsigned long long>(c.shipsBound),
                static_cast<unsigned long long>(c.shipsEnded));
        Check(host.ships.n >= 2 && SameField(here, host.ships), "a joiner has the host's warp arrows, each at its place");
        Check(c.shipsLoaded == c.shipsBound + c.shipsEnded, "every loaded warp arrow was bound or ended by the census");
    });
    WaitGT("every nest-holding branch holds its nest", 30, [&] { return BranchesWithNest() == host.withNest; }, false);
    size_t withNest = 0;
    OnGameThread([&] {
        withNest = BranchesWithNest();
        const coop::ambient_fixture_sync::Counters c = coop::ambient_fixture_sync::Read();
        UE_LOGI("ambient-field: loaded=%llu bound=%llu copies=%llu census-ended=%llu nests-bound=%llu", static_cast<unsigned long long>(c.loaded),
                static_cast<unsigned long long>(c.bound), static_cast<unsigned long long>(c.branchCopies),
                static_cast<unsigned long long>(c.censusEnded), static_cast<unsigned long long>(c.nestsBound));
        Check(c.loaded > 0 && c.bound > 0, "the save's branches bound to the host's by key");
        Check(c.branchCopies == 0, "no copy stands beside a branch the load brought");
        Check(c.loaded == c.bound + c.censusEnded, "every loaded branch was bound or ended by the census");
        Check(c.censusEnded >= 1, "the census-end ended the loaded branch the host lacks");
    });
    Check(withNest == host.withNest, "every nest-holding branch of the host holds its nest here");
}

// Leaves as a player's quit does, network first, so the host sees slot 1 empty at once.
void LeaveForRejoin() {
    OnGameThread([] {
        auto& s = harness::session_runtime::Session();
        if (s.running()) coop::net_pump::FleeAfterNativeMenuTravel(s, "ambient field drill: life 1 leaves for the rejoin");
    });
    PS::WaitFor("this life's session stopped", 15, [] { return !harness::session_runtime::Session().running(); }, false);
}

bool ClientBody() {
    if (!WorldReady()) return false;
    CheckRefusals();
    Mark("client_in");

    std::string body;
    Audit host;
    if (!AwaitText("join_a", body, 240) || !Unpack(body, host)) return false;
    const int failsBefore = g_fails;
    JoinAudit(host);
    if (g_fails > failsBefore) {   // a FAIL is known: the host and this peer run no later leg
        Mark("join_a_done", "ABORT");
        return false;
    }
    Mark("join_a_done");

    // A branch the host's own body made: its place, its nest, and the nest's end by the prop lane alone.
    if (!AwaitText("branch", body, 240)) return false;
    std::istringstream in(body);
    ue_wrap::FVector at{}, nestAt{}, holeAt{};
    in >> at.X >> at.Y >> at.Z >> nestAt.X >> nestAt.Y >> nestAt.Z >> holeAt.X >> holeAt.Y >> holeAt.Z;
    WaitGT("the host's branch stands here with its nest", 60, [&] {
        void* b = ActorNear(L"beehiveBranch_C", at, 100.f);
        std::wstring key;
        void* hive = nullptr;
        return b && AC::ReadBranch(b, key, hive) && hive && ActorNear(L"prop_waspnest_bee_C", nestAt, 200.f) == hive;
    }, false);
    uint64_t dropped0 = 0;
    OnGameThread([&] {
        void* b = ActorNear(L"beehiveBranch_C", at, 100.f);
        std::wstring key;
        void* hive = nullptr;
        Check(b && AC::ReadBranch(b, key, hive) && hive && ActorNear(L"prop_waspnest_bee_C", nestAt, 200.f) == hive,
              "the host's branch stands here at its place, holding its nest");
        const coop::ambient_fixture_sync::Counters c = coop::ambient_fixture_sync::Read();
        Check(c.branchCopies >= 1 && c.nestsBound >= 1, "the lane made a copy of the branch and gave it the nest");
        dropped0 = c.hiveDropped + c.hiveGone;
        // The hole the host ended before the branch was made: the reliable lane keeps order, so an end sent for it has come.
        Check(ActorNear(L"susDirtHole_C", holeAt, 100.f) != nullptr, "a hole the host ended stands here: a hole's end is its viewer's");
    });
    Mark("branch_seen");

    if (!Await("branch_end", 240)) return false;
    WaitGT("the host's branch ended here", 30, [&] { return ActorNear(L"beehiveBranch_C", at, 100.f) == nullptr; }, false);
    OnGameThread([&] { Check(ActorNear(L"beehiveBranch_C", at, 100.f) == nullptr, "a branch that ended on the host ended here"); });
    OnGameThread([&] {
        // The host's branch end destroys the host's nest too, and the prop lane may carry that end here first: the copy's end
        // then finds no nest. Either way the copy must not destroy one itself.
        const coop::ambient_fixture_sync::Counters e = coop::ambient_fixture_sync::Read();
        Check(e.hiveDropped + e.hiveGone == dropped0 + 1, "the branch's end left its nest to the prop lane");
    });
    WaitGT("the nest ended by the prop lane", 30, [&] { return ActorNear(L"prop_waspnest_bee_C", nestAt, 200.f) == nullptr; }, false);
    OnGameThread([&] { Check(ActorNear(L"prop_waspnest_bee_C", nestAt, 200.f) == nullptr, "its nest ended here by the prop lane"); });
    // The arrow counters' baseline, read before the host is told to make its arrow: the host makes it only after it reads
    // branch_end_done, so no rise of the host's arrow can already stand in the baseline.
    uint64_t made0 = 0, ends0 = 0;
    OnGameThread([&] {
        const coop::ambient_fixture_sync::Counters c = coop::ambient_fixture_sync::Read();
        made0 = c.shipCopies + c.shipsBound;
        ends0 = c.shipEnds;
    });
    Mark("branch_end_done");

    // A warp arrow the host made after this join: a copy at its place, and its end.
    if (!AwaitText("ship", body, 240)) return false;
    std::istringstream shipIn(body);
    ue_wrap::FVector shipAt{};
    shipIn >> shipAt.X >> shipAt.Y >> shipAt.Z;
    // The lane's counter rising past that baseline is the event that the host's arrow was applied here (a bound is INVALID: no
    // event came); the arrow is judged at once on it.
    WaitGT("the lane applied the host's warp arrow", 60, [&] {
        const coop::ambient_fixture_sync::Counters c = coop::ambient_fixture_sync::Read();
        return c.shipCopies + c.shipsBound > made0;
    });
    OnGameThread([&] { Check(ActorNear(L"arirShipVanishing_C", shipAt, 100.f) != nullptr, "the host's warp arrow stands here at its place"); });
    if (g_fails > 0) { Mark("ship_seen", "ABORT"); return false; }
    Mark("ship_seen");
    if (!Await("ship_end", 240)) return false;
    WaitGT("the lane applied the host's warp arrow end", 60, [&] { return coop::ambient_fixture_sync::Read().shipEnds > ends0; });
    OnGameThread([&] { Check(ActorNear(L"arirShipVanishing_C", shipAt, 100.f) == nullptr, "a warp arrow that ended on the host ended here"); });
    if (g_fails > 0) { Mark("ship_end_done", "ABORT"); return false; }
    Mark("ship_end_done");
    return true;
}

void RunClient() {
    const bool ran = ClientBody();
    Mark("client_done", std::to_string(ran ? g_fails : g_fails + 1));   // a life that stopped short is no pass
    // The DONE line is the rig's cue to kill this life: said once the host watches slot 1.
    Await("host_ack", 60);
    LeaveForRejoin();
    UE_LOGI("ambient-field: DONE on client fails=%d", g_fails);
}

// The second life: a new load, a new census, the host's branches bound by key again.
void RunRejoin() {
    bool ran = false;
    if (WorldReady()) {
        Mark("rejoin_ready");
        std::string body;
        Audit host;
        if (AwaitText("join_b", body, 240) && Unpack(body, host)) {
            JoinAudit(host);
            ran = true;
        }
    }
    Mark("rejoin_done", std::to_string(ran ? g_fails : g_fails + 1));
    UE_LOGI("ambient-field: REJOIN DONE fails=%d", g_fails);
}

}  // namespace

DWORD WINAPI AmbientFieldThread(LPVOID /*arg*/) {
    if (!PS::Begin("ambient-field")) return 0;
    if (!IsClientRole()) RunHost();
    else if (coop::config::ReadEnv("VOTVCOOP_AMBIENT_FIELD_REJOIN") == "1") RunRejoin();
    else RunClient();
    return 0;
}

}  // namespace harness::autotest
