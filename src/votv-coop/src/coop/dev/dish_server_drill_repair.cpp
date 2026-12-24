// coop/dev/dish_server_drill_repair.cpp -- the host's side of the repair arm: the rows and their judging. See
// dish_server_drill_repair.h and coop/dev/dish_server_drill.h. A row's absence is judged after a marker: a level box
// the host broke once every lane had passed since the act, or, from the guest, its own repair of a level box. A
// bound only says INVALID.

#include "dish_server_drill_repair.h"

#include "dish_server_drill_detail.h"  // the farm's rows (src-local)
#include "drill_turns.h"               // the two-peer turns (src-local)

#include "harness/session_runtime.h"

#include "coop/net/session.h"
#include "coop/session/host_world_settle.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/desk/dish.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <string>
#include <vector>

namespace coop::dev::dish_server_drill::repair {
namespace {

namespace D  = detail;
namespace E  = ue_wrap::engine;
namespace PS = harness::autotest::peer_signal;
namespace TU = coop::dev::drill_turns;
using TU::Fail;
using TU::Invalid;
using TU::OnGT;
using TU::Poll;

// The boxes by their part in the rows.
struct Plan {
    std::string A, B, C, Ebox, X, F, G, H, I, J;  // dish boxes (Ebox is the one row 2 installs into)
    std::string Dbox, L, L2;                    // the dish box and the level boxes the guest reaches on foot
    std::string M[6];                           // the host's marker boxes, one a row's act
    std::string L3;                             // the level box the guest puts its marker disc into
};
Plan g;

// The FAIL said in full on a line of its own, then the verdict, which keeps only the head of a long one.
void RowFail(const std::string& why) {
    UE_LOGW("%hs: %hs", TU::Tag(), why.c_str());
    Fail("%s", why.c_str());
}

// The guest's ok to `command`, its answer said. False with the verdict said.
bool Guest(const std::string& command, int seconds, std::string& text) {
    if (TU::Ask(command, seconds, text) == TU::Answer::Ok) {
        UE_LOGI("%hs: the guest answered '%hs': %hs", TU::Tag(), command.c_str(), text.c_str());
        return true;
    }
    Invalid("'%hs' got no ok", command.c_str());
    return false;
}

std::string HostSays(const std::string& key) {
    std::string text;
    OnGT([&] { text = Say(ReadValues(key)); });
    return text;
}

// The marker `k` (1-based) once every lane has passed since now: the box broken with the repair type 100+k.
bool MarkAfterPasses(int k) {
    Passes since;
    OnGT([&] { since = ReadPasses(); });
    if (!AwaitPasses(since)) {
        Invalid("the host's lanes did not pass before marker %d", k);
        return false;
    }
    bool marked = false;
    OnGT([&] { marked = Marker(g.M[k - 1], k); });
    if (!marked) Invalid("the host's marker box %d did not break", k);
    return marked;
}

std::string MarkWords(int k) { return g.M[k - 1] + ";" + std::to_string(k); }

// The box takes a disc spawned by this player; the disc's key, or empty.
std::string StageDisc(const std::string& boxKey) {
    std::string key;
    OnGT([&] {
        ue_wrap::FVector at{};
        if (Spot(300.f, at)) key = SpawnDisc(at);
    });
    if (key.empty() || !Poll("the box to take the disc", 30, [&] { return Insert(boxKey, key); })) return {};
    return key;
}

bool Choose(const std::string& reach) {
    const std::string answer = " " + reach;
    g.Dbox = Field(answer, "D");
    g.L = Field(answer, "L");
    g.L2 = Field(answer, "L2");
    std::vector<std::string> dishes, levels;
    OnGT([&] {
        dishes = CleanBoxes(true, {g.Dbox});
        levels = CleanBoxes(false, {g.L, g.L2});
    });
    std::string* const parts[] = {&g.A, &g.B, &g.C, &g.Ebox, &g.X, &g.F, &g.G, &g.H, &g.I, &g.J};
    constexpr size_t kDishes = sizeof(parts) / sizeof(parts[0]);
    if (g.Dbox.empty() || g.L.empty() || g.L2.empty() || dishes.size() < kDishes || levels.size() < 7) {
        Invalid("too few clean boxes: %zu dish boxes past D and %zu level boxes past L and L2", dishes.size(),
                levels.size());
        return false;
    }
    for (size_t i = 0; i < kDishes; ++i) *parts[i] = dishes[i];
    for (size_t i = 0; i < 6; ++i) g.M[i] = levels[i];
    g.L3 = levels[6];
    UE_LOGI("%hs: boxes A=%hs B=%hs C=%hs D=%hs E=%hs X=%hs F=%hs G=%hs H=%hs I=%hs J=%hs", TU::Tag(), g.A.c_str(),
            g.B.c_str(), g.C.c_str(), g.Dbox.c_str(), g.Ebox.c_str(), g.X.c_str(), g.F.c_str(), g.G.c_str(),
            g.H.c_str(), g.I.c_str(), g.J.c_str());
    return true;
}

bool HostTable(const char* name) {
    bool read = false;
    OnGT([&] {
        D::Farm farm;
        read = D::ReadFarm(farm);
        if (read) D::PrintTable(name, farm);
    });
    if (!read) Invalid("the host's farm did not read for the table %hs", name);
    return read;
}

// ---- row 1: a respawn converges ----

bool Row1() {
    bool staged = false;
    OnGT([&] { staged = Break(g.A) && Damage(g.A); });
    if (!staged) return Invalid("box A did not take breakServer and the damaged mark"), false;
    for (int i = 0; i < 2; ++i)
        if (!Install(g.B)) return Invalid("upgrade %d could not be installed into box B through the verb", i + 1), false;
    const std::string disc = StageDisc(g.C);
    if (disc.empty()) return Invalid("box C did not take a disc"), false;
    if (!MarkAfterPasses(1)) return false;
    std::string before;
    if (!Guest("staged " + g.A + ";" + g.B + ";" + g.C + ";" + disc + ";" + MarkWords(1), 300, before)) return false;
    bool stands = false;
    std::vector<Ident> was;
    int dishes = 0;
    OnGT([&] {
        const Values a = ReadValues(g.A), b = ReadValues(g.B), c = ReadValues(g.C);
        stands = a.broken && a.damaged && b.upg == 2 && c.discKey == disc;
        was = DishBoxes();
        dishes = ue_wrap::dish::Count();
    });
    if (!stands) return Invalid("the host's own boxes do not hold the staged state"), false;
    if (was.empty() || static_cast<int>(was.size()) != dishes)
        return Invalid("%zu of %d dishes hold a live box before the press", was.size(), dishes), false;
    if (!HostTable("row1-before")) return false;

    std::string why;
    if (!OpenSettings(why)) return Invalid("the host's settings screen: %hs", why.c_str()), false;
    bool ran = false;
    int changed = 0, unclean = 0;
    OnGT([&] {
        ran = Press("respawnServers");
        changed = Changed(was);
        for (const Ident& d : was) {
            const Values v = ReadValues(d.key);
            if (!v.found || v.broken || v.damaged || v.upg != 0 || v.disc >= 0) ++unclean;
        }
    });
    CloseSettings();
    if (!ran) return Invalid("the host's respawn button did not run"), false;
    if (!HostTable("row1-after")) return false;
    if (changed != dishes || unclean != 0) {
        RowFail("row 1: the host's press did not do the game's work: " + std::to_string(changed) + " of " +
                std::to_string(dishes) + " dish boxes are new actors, " + std::to_string(unclean) +
                " are not whole, level 0 and empty");
        return false;
    }

    if (!MarkAfterPasses(2)) return false;
    std::string after;
    if (!Guest("after1 " + g.A + ";" + g.B + ";" + g.C + ";" + MarkWords(2), 300, after)) return false;
    const std::string a = HostSays(g.A), b = HostSays(g.B), c = HostSays(g.C);
    const std::string answer = " " + after, staging = " " + before;
    if (Field(answer, "bad") != "none") {
        RowFail("row 1: after the host's respawn the guest still differs in " + Field(answer, "bad") + ": " + after +
                "; the host holds A[" + a + "] B[" + b + "] C[" + c + "]");
        return false;
    }
    if (Field(staging, "wrote") != "none" || Field(staging, "cstaged") != "1")
        return Invalid("the staged state did not reach the guest by itself:%hs", before.c_str()), false;
    UE_LOGI("%hs: row 1 holds -- host A[%hs] B[%hs] C[%hs]; guest%hs", TU::Tag(), a.c_str(), b.c_str(), c.c_str(),
            after.c_str());
    return true;
}

// ---- row 2: later changes land ----

bool Row2() {
    bool broke = false;
    OnGT([&] { broke = Break(g.Dbox) && Break(g.L); });
    if (!broke) return Invalid("box D or the marker box L did not break"), false;
    if (!Install(g.Ebox)) return Invalid("an upgrade could not be installed into box E through the verb"), false;
    std::string disc;
    OnGT([&] {
        ue_wrap::FVector at{};
        if (Spot(300.f, at)) disc = SpawnDisc(at);
    });
    if (disc.empty()) return Invalid("the disc for the guest did not spawn"), false;
    if (!MarkAfterPasses(3)) return false;
    std::string seen;
    if (!Guest("seen2 " + g.Dbox + ";" + g.Ebox + ";" + MarkWords(3), 300, seen)) return false;
    if (Field(" " + seen, "bad") != "none") {
        RowFail("row 2: the host broke D and installed into E; the guest shows " + seen);
        return false;
    }
    std::string repaired;
    if (!Guest("repair2 " + g.Dbox + ";" + g.C + ";" + disc + ";" + g.L, 900, repaired)) return false;
    if (!Poll("the guest's repair of the marker box L here", 90, [] {
            const Values l = ReadValues(g.L);
            return l.found && !l.broken;
        }))
        return Invalid("the guest's repair of the marker box L never arrived"), false;
    Values d, c;
    OnGT([&] {
        d = ReadValues(g.Dbox);
        c = ReadValues(g.C);
    });
    if (!d.found || d.broken || c.discKey != disc) {
        RowFail("row 2: after the guest's repair and insert the host shows D[" + Say(d) + "] C[" + Say(c) +
                "], wanted D whole and C holding disc " + disc);
        return false;
    }
    UE_LOGI("%hs: row 2 holds -- host D[%hs] C[%hs]; guest%hs", TU::Tag(), Say(d).c_str(), Say(c).c_str(),
            seen.c_str());
    return true;
}

// ---- row 4: a guest's press changes nothing; row 6: the host's deletes reach the guest ----

struct Pieces {
    std::string error, mark, disc3, discX;
    ue_wrap::FVector spot{};
};

bool Row4(Pieces& p) {
    p.discX = StageDisc(g.X);
    if (p.discX.empty()) return Invalid("dish box X did not take a disc"), false;
    bool staged = false;
    OnGT([&] {
        ue_wrap::FVector err{}, mark{}, disc{};
        if (!Spot(0.f, p.spot) || !Spot(150.f, err) || !Spot(-150.f, mark) || !Spot(-300.f, disc)) return;
        p.error = SpawnErrorProp(err);
        p.mark = SpawnDisc(mark);
        p.disc3 = SpawnDisc(disc);
        staged = !p.error.empty() && !p.mark.empty() && !p.disc3.empty() && SpawnWall(p.spot) && Break(g.L2);
    });
    if (!staged) return Invalid("the ERROR prop, the wall, the two discs or the marker box L2 did not stage"), false;
    if (!MarkAfterPasses(4)) return false;
    std::string answer;
    if (!Guest("stage4 " + g.X + ";" + p.discX + ";" + p.error + ";" + At(p.spot) + ";" + p.mark + ";" + p.disc3 +
                   ";" + g.L2 + ";" + MarkWords(4), 900, answer))
        return false;
    bool stands = false;
    OnGT([&] { stands = ReadValues(g.X).discKey == p.discX && PropLive(p.error) && WallsNear(p.spot) >= 1; });
    if (!stands) return Invalid("the host's own disc in X, ERROR prop or wall is not there before the press"), false;
    std::string press;
    if (!Guest("press4 " + p.error + ";" + At(p.spot) + ";" + g.L2 + ";" + g.L3 + ";" + p.disc3, 900, press))
        return false;
    UE_LOGI("%hs: row 4, the guest's presses:%hs", TU::Tag(), press.c_str());
    const std::string said = " " + press;
    const bool decided = Field(said, "decided") == "1";
    if (!decided && !Poll("the guest's marker disc in L3 and its repair of L2 here", 90, [&] {
            const Values l = ReadValues(g.L2);
            return l.found && !l.broken && ReadValues(g.L3).discKey == p.disc3;
        }))
        return Invalid("the guest's markers never arrived"), false;
    Values x;
    bool error = false;
    int walls = 0, dishes = 0;
    OnGT([&] {
        x = ReadValues(g.X);
        error = PropLive(p.error);
        walls = WallsNear(p.spot);
        dishes = ue_wrap::dish::Count();
    });
    const std::string refused = TU::Text("%d/1/1", dishes);
    if (Field(said, "boxes") != std::to_string(dishes))
        return Invalid("the guest held %hs dish boxes before its presses, not %d", Field(said, "boxes").c_str(), dishes),
               false;
    std::string failures;
    if (x.discKey != p.discX)
        failures += " the host's disc " + p.discX + " is gone from dish box X (" + Say(x) +
                    "): the guest's remade box claimed the slot empty;";
    if (Field(said, "changed") != "0")
        failures += " the guest's presses remade " + Field(said, "changed") + " of its dish boxes;";
    if (Field(said, "err") != "1") failures += " the guest's ERROR prop is gone;";
    if (Field(said, "wall") == "0") failures += " the guest's wall is gone;";
    if (Field(said, "lines") != "3") failures += " the guest told " + Field(said, "lines") + " presses, not 3;";
    if (!decided && Field(said, "rows") != "1")
        failures += " the guest was shown " + Field(said, "rows") + " rows of the refusal, not 1;";
    if (Field(said, "refused") != refused)
        failures += " the guest refused " + Field(said, "refused") + " calls, not " + refused + ";";
    if (!error) failures += " the host's ERROR prop is gone;";
    if (walls < 1) failures += " the host's wall is gone;";
    if (!failures.empty()) {
        RowFail("row 4:" + failures);
        return false;
    }
    UE_LOGI("%hs: row 4 holds -- host X[%hs] error prop %d walls %d; guest%hs", TU::Tag(), Say(x).c_str(),
            error ? 1 : 0, walls, press.c_str());
    return true;
}

bool Row6(const Pieces& p) {
    std::string why;
    if (!OpenSettings(why)) return Invalid("the host's settings screen: %hs", why.c_str()), false;
    bool ran = false, error = true;
    int walls = -1;
    OnGT([&] {
        ran = Press("deleteErrors");
        ran = Press("deleteWalls") && ran;
        error = PropLive(p.error);
        walls = WallsNear(p.spot);
    });
    CloseSettings();
    if (!ran) return Invalid("the host's delete buttons did not run"), false;
    if (error || walls != 0) {
        RowFail("row 6: the host's presses left on the host: ERROR prop " + std::to_string(error ? 1 : 0) +
                ", walls " + std::to_string(walls));
        return false;
    }
    Passes since;
    OnGT([&] { since = ReadPasses(); });
    if (!AwaitPasses(since)) return Invalid("the host's lanes did not pass before the marker prop's destroy"), false;
    bool gone = false;
    OnGT([&] { gone = DestroyProp(p.mark); });
    if (!gone) return Invalid("the host's marker prop was not destroyed"), false;
    std::string after;
    if (!Guest("after6 " + p.error + ";" + At(p.spot) + ";" + p.mark, 300, after)) return false;
    const std::string said = " " + after;
    if (Field(said, "err") != "0" || Field(said, "wall") != "0") {
        RowFail("row 6: the host deleted its ERROR prop and wall; the guest still shows " + after);
        return false;
    }
    UE_LOGI("%hs: row 6 holds -- host error prop 0 walls 0; guest%hs", TU::Tag(), after.c_str());
    return true;
}

// ---- row 3: a missing box harms nobody; row 5: a joiner after a press ----

bool Row3() {
    std::string answer;
    if (!Guest("destroy3 " + g.I, 120, answer)) return false;
    bool acted = false;
    OnGT([&] {
        D::Farm farm;
        if (!D::ReadFarm(farm)) return;
        void* const h = D::BoxByKey(farm, g.H);
        acted = h && E::DestroyActor(h) && Break(g.F) && Break(g.G);
    });
    if (!acted) return Invalid("the host could not destroy box H and break F and G"), false;
    if (!MarkAfterPasses(5)) return false;
    if (!Guest("after3 " + g.F + ";" + g.G + ";" + g.I + ";" + MarkWords(5), 300, answer)) return false;
    const std::string said = " " + answer;
    if (Field(said, "F") != "1" || Field(said, "G") != "1" || Field(said, "changed") != "0") {
        RowFail("row 3: with a box gone on each peer the host broke F and G; the guest shows " + answer);
        return false;
    }
    UE_LOGI("%hs: row 3 holds -- host F[%hs] G[%hs]; guest%hs", TU::Tag(), HostSays(g.F).c_str(),
            HostSays(g.G).c_str(), answer.c_str());
    return true;
}

// The join arm's own press, for row 5 with no row before it.
bool PressForJoin() {
    std::string why;
    if (!OpenSettings(why)) return Invalid("the host's settings screen: %hs", why.c_str()), false;
    bool ran = false;
    int changed = 0, dishes = 0;
    OnGT([&] {
        const std::vector<Ident> was = DishBoxes();
        dishes = ue_wrap::dish::Count();
        ran = Press("respawnServers");
        changed = Changed(was);
    });
    CloseSettings();
    if (!ran || dishes == 0 || changed != dishes)
        return Invalid("the host's press remade %d of %d dish boxes", changed, dishes), false;
    return true;
}

bool Row5() {
    std::string answer;
    if (!Guest("leave", 60, answer)) return false;
    const auto ready = [] { return harness::session_runtime::Session().IsSlotWorldReady(1); };
    if (!Poll("the guest's slot to depart", 600, [&] { return !ready(); }))
        return Invalid("the guest never left: does the run rejoin it?"), false;
    if (!Poll("the relaunched guest's world ready", 900, ready))
        return Invalid("the relaunched guest never came back"), false;
    if (!Guest("joined", 600, answer)) return false;
    bool broke = false;
    OnGT([&] { broke = Break(g.J); });
    if (!broke) return Invalid("dish box J did not break"), false;
    if (!MarkAfterPasses(6)) return false;
    if (!Guest("after5 " + g.J + ";" + MarkWords(6), 300, answer)) return false;
    if (Field(" " + answer, "J") != "1") {
        RowFail("row 5: the host broke dish box J after the guest rejoined; the guest shows " + answer +
                ", the host J[" + HostSays(g.J) + "]");
        return false;
    }
    UE_LOGI("%hs: row 5 holds -- host J[%hs]; guest%hs", TU::Tag(), HostSays(g.J).c_str(), answer.c_str());
    return true;
}

}  // namespace

void RunHost(bool joinOnly) {
    TU::StepIs("T0");
    if (!PS::Begin(TU::Tag()) || !PS::Await(TU::HelloName().c_str(), 900)) return;
    if (!Poll("the guest's world ready, this world settled and the drill's readers", 900, [] {
            return harness::session_runtime::Session().IsSlotWorldReady(1) && coop::host_world_settle::Settled() &&
                   D::ReadersReady();
        })) {
        Invalid("the guest's world, the host's settled world or its readers never came");
        return;
    }
    std::string reach;
    if (!HostTable("start") || !Guest("reach", 300, reach) || !Choose(reach)) return;
    TU::StepPassed();

    Pieces pieces;
    struct Row {
        const char* name;
        bool (*run)(Pieces&);
    };
    // Row 4 before row 3, so the guest still holds every dish box; row 3 destroys boxes, and the rejoin comes last.
    const std::vector<Row> all = {
        {"row1", [](Pieces&) { return Row1(); }},
        {"row2", [](Pieces&) { return Row2(); }},
        {"row4", [](Pieces& p) { return Row4(p); }},
        {"row6", [](Pieces& p) { return Row6(p); }},
        {"row3", [](Pieces&) { return Row3(); }},
        {"row5", [](Pieces&) { return Row5(); }},
    };
    const std::vector<Row> join = {
        {"press", [](Pieces&) { return PressForJoin(); }},
        {"row5", [](Pieces&) { return Row5(); }},
    };
    for (const Row& row : joinOnly ? join : all) {
        TU::StepIs(row.name);
        if (!row.run(pieces)) return;
        TU::StepPassed();
    }
    TU::PassAll();
}

}  // namespace coop::dev::dish_server_drill::repair
