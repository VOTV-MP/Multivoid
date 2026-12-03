// harness/autotest/autotest_farm_harvest.cpp -- TEST-ONLY: every farm plant, harvested by each peer.
// For each list_farmPlants row (or those VOTVCOOP_FARM_HARVEST_ROWS names) the host plants two copies ripe beside the
// players; the host takes one through the plant's own action (E; Alt held for a discard) and the client the other. A crop's
// harvest on the client is asked of the host: a FAIL is decided on a cause, at the event that shows it (the client's press
// ran as the game's own body, no ask sent; the host refused the ask; its run left a yield outside the row's range; a white
// mushroom's timer not set on the host or not cleared here). The game's own takes (the host's, a client's bush or discard)
// and every arrival (a plant's end, a yield crossing) are waited for: the event passes, a lapse of the bound says INVALID.
// A tree is reported only. At the end the host turns its white mushrooms: the client's copies go, the puffballs stand.
// Lines `farm-harvest: ROW ...` and the verdict `rig: VERDICT farm-harvest PASS|FAIL|INVALID`: the first FAIL ends the run.
// Gated by VOTVCOOP_RUN_FARM_HARVEST; the peers' folder is VOTVCOOP_CAN_DIR; VOTVCOOP_FARM_HARVEST_ROWS names the rows.
// Another player's harvest is heard: the client's copy of a crop or a bush the host took sounds the plant's own harvestSound
// once, so does the client's copy of the crop it asked for, and the host's copy of a bush the client emptied (the plant lane's
// own count; a discard and a tree sound nothing).
// Red: farm_harvest_ask_off on the client (its first crop row says FAIL at the press, whatever the plant yields), and
// plant_harvest_sound_off on the client (its first crop row says FAIL at the sound count).

#include "harness/autotest.h"
#include "harness/autotest/meet.h"
#include "harness/autotest/peer_signal.h"
#include "plant_state_drill.h"   // co-located private header: OnGameThread, ByKey, Narrow, Widen

#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_food_sync.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/plant_edit_gate.h"
#include "coop/world/plant_sync.h"
#include "ue_wrap/actors/food.h"
#include "ue_wrap/actors/growing_plant.h"
#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/data_table.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <string>
#include <vector>

namespace harness::autotest {
namespace {

namespace GP = ue_wrap::growing_plant;
namespace R  = ue_wrap::reflection;
namespace OI = ue_wrap::object_index;
namespace E  = ue_wrap::engine;
namespace PS = harness::autotest::peer_signal;
namespace RV = coop::rig_verdict;
using plant_drill::ByKey;
using plant_drill::Narrow;
using plant_drill::OnGameThread;
using plant_drill::Widen;

constexpr const char* kTag = "farm-harvest";
constexpr int kStep = 120;

struct Row {
    std::string name, drop;
    int type = 0, amin = 0, amax = 0;
};

// The table's rows, as the game holds them. Game thread.
std::vector<Row> ReadRows() {
    std::vector<Row> out;
    namespace DT = ue_wrap::data_table;
    void* table = R::FindObject(L"list_farmPlants", L"DataTable");
    void* rs = table ? DT::RowStruct(table) : nullptr;
    std::vector<DT::RowRef> refs;
    if (!rs || !DT::Rows(table, refs, "farm_harvest")) return out;
    const int32_t oType = R::FindPropertyOffsetByPrefix(rs, L"plantType_");
    const int32_t oRange = R::FindPropertyOffsetByPrefix(rs, L"amount_range_");
    const int32_t oDrop = R::FindPropertyOffsetByPrefix(rs, L"drop_");
    if (oType < 0 || oRange < 0 || oDrop < 0) return out;
    for (const auto& r : refs) {
        Row row;
        row.name = Narrow(R::ToString(r.key));
        row.type = r.row[oType];
        int32_t range[2] = {};
        std::memcpy(range, r.row + oRange, sizeof(range));
        row.amin = range[0];
        row.amax = range[1];
        R::FName drop{};
        std::memcpy(&drop, r.row + oDrop, sizeof(drop));
        row.drop = Narrow(R::ToString(drop));
        out.push_back(row);
    }
    return out;
}

// The rows to run: VOTVCOOP_FARM_HARVEST_ROWS when set, else every row.
std::vector<Row> Chosen(const std::vector<Row>& all) {
    char buf[2048] = {};
    if (::GetEnvironmentVariableA("VOTVCOOP_FARM_HARVEST_ROWS", buf, sizeof(buf)) == 0) return all;
    std::vector<Row> out;
    std::stringstream ss(buf);
    std::string want;
    while (std::getline(ss, want, ','))
        for (const Row& r : all)
            if (_stricmp(r.name.c_str(), want.c_str()) == 0) out.push_back(r);
    return out;
}

// The props in the world named `drop`, and the records of that name in this player's inventory. Game thread.
struct Count { int world = 0, inv = 0; };
Count CountDrop(const std::string& drop) {
    Count c;
    if (drop.empty() || drop == "None") return c;
    struct Ctx { std::wstring want; int n; } ctx{Widen(drop), 0};
    OI::ForEachClass([](void* p, void* cls, void* any) {
        if (!any || !ue_wrap::prop::IsDescendantOfProp(any)) return;
        OI::ForEachInstance(cls, [](void* q, void* obj, int32_t) {
            auto* x = static_cast<Ctx*>(q);
            if (R::IsLive(obj) && !R::NameStartsWith(R::NameOf(obj), L"Default__") &&
                _wcsicmp(ue_wrap::prop::GetPropNameString(obj).c_str(), x->want.c_str()) == 0)
                ++x->n;
        }, p);
    }, &ctx);
    c.world = ctx.n;
    ue_wrap::inventory::LivePersonalStore store;
    if (ue_wrap::inventory::ReadLivePersonalStore(store))
        for (const auto& rec : store.records) {
            std::wstring name;
            if (ue_wrap::save_record::RecordName(rec, name) && _wcsicmp(name.c_str(), ctx.want.c_str()) == 0) ++c.inv;
        }
    return c;
}

// The white mushrooms here, and how many of them roll to become a puffball (their Transform timer set): the host's do,
// a client's never (it clears its own). Game thread.
struct White { int n = 0, armed = 0; };
White WhiteMushrooms() {
    White w;
    void* cls = OI::ClassByName(L"prop_food_mushroom7_C");
    if (!cls) return w;
    OI::ForEachInstance(cls, [](void* ctx, void* obj, int32_t) {
        auto* x = static_cast<White*>(ctx);
        if (!R::IsLive(obj) || R::NameStartsWith(R::NameOf(obj), L"Default__")) return;
        ++x->n;
        if (ue_wrap::food::PuffballTransformArmed(obj)) ++x->armed;
    }, &w);
    return w;
}

size_t CountOfClass(const wchar_t* cls) {
    size_t n = 0;
    if (void* c = OI::ClassByName(cls))
        OI::ForEachInstance(c, [](void* ctx, void* obj, int32_t) {
            if (R::IsLive(obj) && !R::NameStartsWith(R::NameOf(obj), L"Default__")) ++*static_cast<size_t*>(ctx);
        }, &n);
    return n;
}

// HOST: each white mushroom here turned now, through its own Transform (one call in twenty turns it), as its timer would
// in time. How many turned. Game thread.
int TurnWhiteMushrooms() {
    std::vector<void*> whites;
    if (void* c = OI::ClassByName(L"prop_food_mushroom7_C"))
        OI::ForEachInstance(c, [](void* ctx, void* obj, int32_t) {
            if (R::IsLive(obj) && !R::NameStartsWith(R::NameOf(obj), L"Default__"))
                static_cast<std::vector<void*>*>(ctx)->push_back(obj);
        }, &whites);
    int turned = 0;
    for (void* w : whites) {
        void* fn = R::FindDispatchFunctionCached(R::ClassOf(w), L"Transform");
        for (int i = 0; fn && i < 400 && R::IsLive(w); ++i) {
            ue_wrap::ParamFrame f(fn);
            if (!f.valid() || !ue_wrap::Call(w, f)) break;
        }
        if (!R::IsLive(w)) ++turned;
    }
    return turned;
}

// A plant's state here: "gone", or its berry count. Game thread.
std::string StateOf(const std::string& key) {
    void* p = ByKey(key);
    GP::Values v;
    if (!p) return "gone";
    if (!GP::Read(p, v)) return "unread";
    char b[48];
    std::snprintf(b, sizeof(b), "stands(grow=%.2f,amount=%d)", v.grow, v.amount);
    return b;
}

// The plant's own action, as the player's E runs it, with Alt held for a discard. Game thread.
bool Take(const std::string& key, bool alt) {
    void* p = ByKey(key);
    void* me = coop::players::Registry::Get().Local();
    void* fn = p ? R::FindDispatchFunctionCached(R::ClassOf(p), L"actionOptionIndex") : nullptr;
    if (!fn || !me) return false;
    int32_t off = -1;
    uint8_t mask = 0;
    const bool altRead = R::FindBoolProperty(R::ClassOf(me), L"input_alt", off, mask);
    uint8_t* altByte = altRead ? static_cast<uint8_t*>(me) + off : nullptr;
    const uint8_t was = altByte ? *altByte : 0;
    if (altByte && alt) *altByte = static_cast<uint8_t>(*altByte | mask);
    ue_wrap::ParamFrame f(fn);
    const bool ok = f.valid() && f.Set<void*>(L"player", me) && f.Set<uint8_t>(L"action", 4) && ue_wrap::Call(p, f);
    if (altByte) *altByte = was;
    return ok;
}

// A ripe plant of `row`, beside this player. "" when it could not be made. Game thread.
std::string PlantRipe(const Row& row, float side) {
    void* me = coop::players::Registry::Get().Local();
    void* cls = GP::FarmRowPlantClass(Widen(row.name));
    ue_wrap::FVector at{};
    if (!me || !cls || !E::TryGetActorLocation(me, at)) return "";
    void* p = GP::Spawn(cls, L"", Widen(row.name), L"", true, {at.X + 250.f, at.Y + side, at.Z - 80.f}, {});
    return p ? Narrow(GP::Key(p)) : "";
}

bool WriteRipe(const std::string& key, const Row& row) {
    return PS::WaitFor("the plant to be listed", 15, [&] {
        bool wrote = false;
        OnGameThread([&] {
            void* p = ByKey(key);
            GP::Values v;
            if (!p || !GP::Read(p, v)) return;
            // The stolas herb's ripening strikes it with lightning and ends it unless its noLightning is set (its grown
            // override): set here, so the ripe herb stands to be harvested.
            int32_t off = -1;
            uint8_t mask = 0;
            if (R::FindBoolProperty(R::ClassOf(p), L"noLightning", off, mask))
                *(static_cast<uint8_t*>(p) + off) = static_cast<uint8_t>(*(static_cast<uint8_t*>(p) + off) | mask);
            v.grow = 1.f;
            v.water = 1000.f;
            v.fruitGrow = 1.f;
            v.dryness = 0.f;
            if (row.type == 1) v.amount = row.amax > 0 ? row.amax : 1;
            GP::Apply(p, GP::Row(p), v);
            wrote = true;
        });
        return wrote;
    }, false);
}

std::string Fmt(const char* f, ...) {
    char b[512];
    va_list a;
    va_start(a, f);
    std::vsnprintf(b, sizeof(b), f, a);
    va_end(a);
    return b;
}

// What a row's plant is decides who runs its take. A crop's harvest drops its yield into the world and ends the plant: on a
// client it is asked of the host. A bush's berries and a discard run on the client's own copy; a tree is reported only.
enum class Kind { Crop, Bush, Discard, Tree };

Kind KindOf(const Row& r) {
    if (r.type == 2) return Kind::Tree;
    if (r.amax <= 0) return Kind::Discard;
    return r.type == 1 ? Kind::Bush : Kind::Crop;
}

// Whether a plant's state is the end a take leaves: its berries taken for a bush, gone for the rest.
bool Ended(Kind k, const std::string& state) {
    return k == Kind::Bush ? state.find("amount=0") != std::string::npos : state == "gone";
}

void SayRow(RV::Outcome o, const Row& row, const std::string& what) {
    RV::Say(kTag, o, "row %s: %s", row.name.c_str(), what.c_str());
}

// A take that runs the game's own body on this peer (the host's, or a client's bush or discard): the body is synchronous, so
// the wait is for the engine to retire the actor, and a lapse is INVALID (the game's own harvest was not measured). `d` is the
// drops it left in this peer's world and inventory. False when the verdict is said.
bool NativeTake(const Row& row, const std::string& key, const char* who, std::string& state, Count& d) {
    const Kind k = KindOf(row);
    Count before{}, after{};
    bool ran = false;
    OnGameThread([&] { before = CountDrop(row.drop); ran = Take(key, row.amax <= 0); });
    if (!ran) {
        SayRow(RV::Outcome::Invalid, row, Fmt("%s take did not run (no player, or no action on its plant)", who));
        return false;
    }
    const auto read = [&] {
        OnGameThread([&] {
            state = StateOf(key);
            after = CountDrop(row.drop);
        });
    };
    if (k == Kind::Tree) {
        read();
    } else {
        // The plant's end and its yield: a prop's name lands a tick after its birth, so the count is waited for, not sampled once.
        const int need = k == Kind::Crop ? row.amin : (k == Kind::Bush ? 1 : 0);
        if (!PS::WaitFor("the plant's end and yield", 10, [&] {
                read();
                return Ended(k, state) && (after.world - before.world) + (after.inv - before.inv) >= need;
            }, false)) {
            SayRow(RV::Outcome::Invalid, row, Fmt("%s own harvest left the plant %s and %d of yield: the game's body did not finish it", who,
                                                  state.c_str(), (after.world - before.world) + (after.inv - before.inv)));
            return false;
        }
    }
    d.world = after.world - before.world;
    d.inv = after.inv - before.inv;
    const int got = d.world + d.inv;
    if ((k == Kind::Crop && (got < row.amin || got > row.amax)) || (k == Kind::Bush && got < 1)) {
        SayRow(RV::Outcome::Invalid, row, Fmt("%s own harvest gave %d, outside the row's %d..%d: not the game's yield", who, got,
                                            row.amin, row.amax));
        return false;
    }
    return true;
}

constexpr int kJudgeBound = 30;   // seconds the host has to judge a client's harvest ask once the client has sent it
constexpr int kArrivalBound = 20; // seconds a peer's births and states have to cross

// HOST: one row. False when the run ends (a verdict is said, or a peer's mark never came).
bool HostRow(size_t i, const Row& row, int& judged) {
    const std::string n = std::to_string(i);
    const Kind kind = KindOf(row);
    std::string a, b;
    OnGameThread([&] { a = PlantRipe(row, -120.f); b = PlantRipe(row, 120.f); });
    if (a.empty() || b.empty() || !WriteRipe(a, row) || !WriteRipe(b, row)) {
        SayRow(RV::Outcome::Invalid, row, "the host could not plant two ripe copies");
        return false;
    }
    PS::Mark(("row_" + n).c_str(), a + " " + b);
    if (!PS::Await(("seen_" + n).c_str(), kStep)) return false;
    std::string aState;
    Count aDrops{};
    if (!NativeTake(row, a, "the host's", aState, aDrops)) return false;
    Count beforeB{};
    uint64_t hostSounds0 = 0;
    coop::plant_edit_gate::Counts was;
    OnGameThread([&] {
        beforeB = CountDrop(row.drop);
        hostSounds0 = coop::plant_sync::GetHarvestCounts().sounds;
        was = coop::plant_edit_gate::GetCounts();
    });
    PS::Mark(("hosttook_" + n).c_str(), std::to_string(aDrops.world));
    std::string clientWord;
    if (!PS::AwaitText(("clienttook_" + n).c_str(), clientWord, kStep)) return false;
    int hostBorn = 0;
    if (kind == Kind::Crop) {
        // The client's ask is judged by the host's own counters: the harvest it ran, or the refusal that stopped it.
        int outcome = 0;
        Count afterB{};
        std::string bState;
        coop::plant_edit_gate::Counts now;
        const bool decided = PS::WaitFor("the host's judgment of the client's harvest", kJudgeBound, [&] {
            OnGameThread([&] {
                now = coop::plant_edit_gate::GetCounts();
                if (now.refusedHarvest > was.refusedHarvest) outcome = 2;
                else if (now.harvestRan > was.harvestRan) outcome = 1;
                if (outcome == 1) bState = StateOf(b);
            });
            return outcome != 0;
        }, false);
        if (outcome == 2) {
            SayRow(RV::Outcome::Fail, row, Fmt("the host refused the client's harvest (refused +%llu, received +%llu)",
                                            static_cast<unsigned long long>(now.refusedHarvest - was.refusedHarvest),
                                            static_cast<unsigned long long>(now.harvestReceived - was.harvestReceived)));
            return false;
        }
        if (!decided) {
            SayRow(RV::Outcome::Invalid, row, Fmt("the host judged no harvest of the client's within %d s (received +%llu)", kJudgeBound,
                                               static_cast<unsigned long long>(now.harvestReceived - was.harvestReceived)));
            return false;
        }
        // The run is synchronous, so the plant is gone the moment its counter rose: a plant that stands is a definite wrong result.
        if (bState != "gone") {
            SayRow(RV::Outcome::Fail, row, Fmt("the host ran the client's harvest and left the plant %s", bState.c_str()));
            return false;
        }
        // The yield is the drops' own births, counted by the name the game gives each prop, and a name lands a tick after its
        // prop: a count under amin is not yet a wrong yield. It passes once it is in amin..amax; one past amax is a second drop,
        // a definite wrong result; only the bound says INVALID.
        int got = 0, yield = 0;
        const bool yielded = PS::WaitFor("the host's yield of the client's harvest", kArrivalBound, [&] {
            OnGameThread([&] { afterB = CountDrop(row.drop); });
            got = (afterB.world - beforeB.world) + (afterB.inv - beforeB.inv);
            if (got > row.amax) yield = 2;
            else if (got >= row.amin) yield = 1;
            return yield != 0;
        }, false);
        if (yield == 2) {
            SayRow(RV::Outcome::Fail, row, Fmt("the host's run of the client's harvest gave %d of yield, past the row's %d", got, row.amax));
            return false;
        }
        if (!yielded) {
            SayRow(RV::Outcome::Invalid, row, Fmt("the host's run of the client's harvest showed %d of yield within %d s, short of %d..%d",
                                                  got, kArrivalBound, row.amin, row.amax));
            return false;
        }
        hostBorn = afterB.world - beforeB.world;
        if (row.drop == "shroom_7") {   // the puffball roll is the host's: every host copy armed
            White hw;
            OnGameThread([&] { hw = WhiteMushrooms(); });
            UE_LOGI("farm-harvest: WHITE host %d (%d armed)", hw.n, hw.armed);
            if (hw.n == 0 || hw.armed != hw.n) {
                SayRow(RV::Outcome::Fail, row, Fmt("%d of the host's %d white mushrooms have their puffball timer set", hw.armed, hw.n));
                return false;
            }
        }
    } else if (kind != Kind::Tree) {
        // A bush's berries and a discard ran on the client; its edit reaches the host's copy.
        std::string bState;
        if (!PS::WaitFor("the client's edit on the host's copy", kArrivalBound, [&] {
                OnGameThread([&] { bState = StateOf(b); });
                return Ended(kind, bState);
            }, false)) {
            SayRow(RV::Outcome::Invalid, row, Fmt("the client's take left the host's copy %s: its edit did not arrive", bState.c_str()));
            return false;
        }
        // A client's emptied bush is the host's to hear: the plant_edit_gate plays its own harvestSound as the edit lands.
        uint64_t heard = 0;
        OnGameThread([&] { heard = coop::plant_sync::GetHarvestCounts().sounds - hostSounds0; });
        const uint64_t want = kind == Kind::Bush ? 1 : 0;
        if (heard != want) {
            SayRow(RV::Outcome::Fail, row, Fmt("the client's take emptied the host's copy and the host played %llu harvest sound(s), wanted %llu",
                                            static_cast<unsigned long long>(heard), static_cast<unsigned long long>(want)));
            return false;
        }
    }
    PS::Mark(("hostran_" + n).c_str(), std::to_string(hostBorn));
    std::string seen;
    if (!PS::AwaitText(("clientseen_" + n).c_str(), seen, kStep)) return false;
    if (kind != Kind::Tree) ++judged;
    UE_LOGI("farm-harvest: ROW %s type=%d amount=%d..%d drop=%s -- %s: host's own take +%d world +%d inv; client's: %s; host's yield "
            "of the client's +%d", row.name.c_str(), row.type, row.amin, row.amax, row.drop.c_str(),
            kind == Kind::Tree ? "REPORTED (a tree)" : "PASS", aDrops.world, aDrops.inv, clientWord.c_str(), hostBorn);
    OnGameThread([&] {
        for (const std::string& k : {a, b})
            if (void* p = ByKey(k)) GP::Destroy(p);
    });
    return true;
}

void RunHost() {
    if (!PS::WaitFor("the host's player", 240, [] {
            void* p = nullptr;
            OnGameThread([&] { p = coop::players::Registry::Get().Local(); });
            return p != nullptr;
        }))
        return;
    if (!PS::WaitFor("the host's world settled", 120, [] {
            bool s = false;
            OnGameThread([&] { s = coop::host_world_settle::Settled() && OI::IsSeeded() && OI::Backlog() == 0; });
            return s;
        }))
        return;
    std::vector<Row> rows;
    if (!PS::WaitFor("list_farmPlants", 60, [&] { OnGameThread([&] { rows = Chosen(ReadRows()); }); return !rows.empty(); }))
        return;
    if (!PS::Await("client_ready", 480)) return;
    PS::Mark("rows", std::to_string(rows.size()));
    int judged = 0;
    for (size_t i = 0; i < rows.size(); ++i)
        if (!HostRow(i, rows[i], judged)) return;
    // The host's white mushrooms turn into puffballs, as their timers do in time: a client's copies go and the puffballs
    // stand there, and none of its own turned. The Transform is synchronous but the object index applies its births at the
    // next task's prologue, so they are read in a later task, once the index holds every birth the engine announced.
    std::string clientEnd;
    if (!PS::AwaitText("client_end", clientEnd, kStep)) return;
    size_t hostWhite = 0, puffBefore = 0, puffAfter = 0;
    int turned = 0;
    OnGameThread([&] { hostWhite = CountOfClass(L"prop_food_mushroom7_C"); puffBefore = CountOfClass(L"prop_puffballMature_C"); });
    if (hostWhite > 0) {
        OnGameThread([&] { turned = TurnWhiteMushrooms(); });
        const bool indexed = PS::WaitFor("the host's puffball births in its object index", kArrivalBound, [&] {
            bool in = false;
            OnGameThread([&] {
                in = OI::Backlog() == 0;
                if (in) puffAfter = CountOfClass(L"prop_puffballMature_C");
            });
            return in;
        });
        const int hostPuff = static_cast<int>(puffAfter) - static_cast<int>(puffBefore);
        if (!indexed || turned != static_cast<int>(hostWhite) || hostPuff <= 0) {
            PS::Mark("turned", "-1");   // the client says its own verdict on it
            if (indexed)
                RV::Say(kTag, RV::Outcome::Invalid, "the host's Transform ended %d of its %zu white mushrooms and birthed %d puffballs",
                        turned, hostWhite, hostPuff);
            return;
        }
        PS::Mark("turned", std::to_string(hostPuff));
        std::string seen;
        if (!PS::AwaitText("turned_seen", seen, kStep)) return;
        ++judged;
        UE_LOGI("farm-harvest: TURN the host turned %d white mushrooms into %d puffballs; the client holds %s", turned, hostPuff,
                seen.c_str());
    } else {
        PS::Mark("turned", "0");
    }
    if (judged == 0) {
        RV::Say(kTag, RV::Outcome::Invalid, "none of the %zu rows run was one to judge (a tree is reported only)", rows.size());
        return;
    }
    RV::Say(kTag, RV::Outcome::Pass, "%d judged rows held on both peers (%zu rows run)", judged, rows.size());
    PS::Mark("done");
}

// CLIENT: one row. False when the run ends (a verdict is said, or a peer's mark never came).
bool ClientRow(size_t i, const Row& row) {
    const std::string n = std::to_string(i);
    const Kind kind = KindOf(row);
    std::string keys;
    if (!PS::AwaitText(("row_" + n).c_str(), keys, kStep)) return false;
    std::istringstream in(keys);
    std::string a, b;
    in >> a >> b;
    if (!PS::WaitFor("the ripe copies", 15, [&] {
            bool ok = false;
            OnGameThread([&] {
                void* pa = ByKey(a);
                void* pb = ByKey(b);
                GP::Values va, vb;
                ok = pa && pb && GP::Read(pa, va) && GP::Read(pb, vb) && va.grow >= 1.f && vb.grow >= 1.f;
            });
            return ok;
        }, false)) {
        SayRow(RV::Outcome::Invalid, row, "the host's two ripe copies did not reach this client");
        return false;
    }
    Count before{};
    uint64_t sounds0 = 0;
    OnGameThread([&] {
        before = CountDrop(row.drop);
        sounds0 = coop::plant_sync::GetHarvestCounts().sounds;
    });
    PS::Mark(("seen_" + n).c_str());
    // The host's take of A, as its births and its state cross: A ended here and the host's yield stands here.
    std::string hostWord;
    if (!PS::AwaitText(("hosttook_" + n).c_str(), hostWord, kStep)) return false;
    const int hostWorld = std::atoi(hostWord.c_str());
    uint64_t heardA = 0;
    if (kind != Kind::Tree) {
        std::string aState;
        int got = 0;
        if (!PS::WaitFor("the host's take here", kArrivalBound, [&] {
                OnGameThread([&] {
                    aState = StateOf(a);
                    got = CountDrop(row.drop).world - before.world;
                });
                return Ended(kind, aState) && got == hostWorld;
            }, false)) {
            SayRow(RV::Outcome::Invalid, row, Fmt("the host's take reached this client as plant %s and +%d of the host's +%d yield",
                                               aState.c_str(), got, hostWorld));
            return false;
        }
        // The host's harvest is another player's: the plant's own harvestSound plays once here for a crop's end or a bush's
        // emptying, and not for a discard, which has no yield.
        OnGameThread([&] { heardA = coop::plant_sync::GetHarvestCounts().sounds - sounds0; });
        const uint64_t wantA = kind == Kind::Crop || kind == Kind::Bush ? 1 : 0;
        if (heardA != wantA) {
            SayRow(RV::Outcome::Fail, row, Fmt("the host's harvest ended its plant here and this client played %llu harvest sound(s), wanted %llu",
                                            static_cast<unsigned long long>(heardA), static_cast<unsigned long long>(wantA)));
            return false;
        }
    }
    std::string word;
    int hostBorn = 0;
    if (kind == Kind::Crop) {
        // The press runs the watch's PRE: the ask must go to the host as the press returns, whatever the plant yields.
        Count b0{};
        coop::plant_sync::HarvestCounts c0, c1;
        bool ran = false;
        OnGameThread([&] {
            b0 = CountDrop(row.drop);
            c0 = coop::plant_sync::GetHarvestCounts();
            ran = Take(b, false);
            c1 = coop::plant_sync::GetHarvestCounts();
        });
        if (!ran) {
            SayRow(RV::Outcome::Invalid, row, "the client's take did not run (no player, or no action on its plant)");
            return false;
        }
        if (c1.asked - c0.asked != 1 || c1.sent - c0.sent != 1) {
            SayRow(RV::Outcome::Fail, row, Fmt("the client's crop harvest ran as the game's own body: the watch took +%llu and sent +%llu "
                                            "asks, none reached the host",
                                            static_cast<unsigned long long>(c1.asked - c0.asked),
                                            static_cast<unsigned long long>(c1.sent - c0.sent)));
            return false;
        }
        word = Fmt("asked %llu sent %llu", static_cast<unsigned long long>(c1.asked - c0.asked),
                   static_cast<unsigned long long>(c1.sent - c0.sent));
        PS::Mark(("clienttook_" + n).c_str(), word);
        std::string ran2;
        if (!PS::AwaitText(("hostran_" + n).c_str(), ran2, kStep)) return false;
        hostBorn = std::atoi(ran2.c_str());
        std::string bState;
        int got = 0;
        if (!PS::WaitFor("the host's run of the client's harvest here", kArrivalBound, [&] {
                OnGameThread([&] {
                    bState = StateOf(b);
                    got = CountDrop(row.drop).world - b0.world;
                });
                return bState == "gone" && got == hostBorn;
            }, false)) {
            SayRow(RV::Outcome::Invalid, row, Fmt("the host's run reached this client as plant %s and +%d of the host's +%d yield",
                                               bState.c_str(), got, hostBorn));
            return false;
        }
        // This client's press ran nothing here, so the harvest it asked for sounds as the host's end of the plant reaches it.
        uint64_t heardB = 0;
        OnGameThread([&] { heardB = coop::plant_sync::GetHarvestCounts().sounds - sounds0 - heardA; });
        if (heardB != 1) {
            SayRow(RV::Outcome::Fail, row, Fmt("the host's run of this client's harvest ended the plant here and this client played %llu "
                                            "harvest sound(s), wanted 1", static_cast<unsigned long long>(heardB)));
            return false;
        }
        if (row.drop == "shroom_7") {   // the puffball roll is the host's: this client's copies have no timer
            const uint64_t failedWas = coop::props::prop_food_sync::GetPuffballClears().failed;
            int outcome = 0;
            White w;
            if (!PS::WaitFor("the white mushroom timers cleared here", kArrivalBound, [&] {
                    OnGameThread([&] {
                        w = WhiteMushrooms();
                        if (coop::props::prop_food_sync::GetPuffballClears().failed > failedWas) outcome = 2;
                        else if (w.n > 0 && w.armed == 0) outcome = 1;
                    });
                    return outcome != 0;
                }, false) && outcome == 0) {
                SayRow(RV::Outcome::Invalid, row, Fmt("%d white mushrooms stand here, %d with their puffball timer set", w.n, w.armed));
                return false;
            }
            if (outcome == 2) {
                SayRow(RV::Outcome::Fail, row, "a white mushroom's puffball timer did not clear here");
                return false;
            }
            UE_LOGI("farm-harvest: WHITE client %d (%d armed)", w.n, w.armed);
        }
    } else {
        std::string state;
        Count d{};
        if (!NativeTake(row, b, "the client's", state, d)) return false;
        PS::Mark(("clienttook_" + n).c_str(), Fmt("native +%d world +%d inv", d.world, d.inv));
        std::string ran2;
        if (!PS::AwaitText(("hostran_" + n).c_str(), ran2, kStep)) return false;
    }
    PS::Mark(("clientseen_" + n).c_str());
    return true;
}

void RunClient() {
    if (!PS::WaitFor("the host's puppet", 120, [] {
            bool have = false;
            OnGameThread([&] {
                coop::RemotePlayer* p = coop::players::Registry::Get().Puppet(0);
                have = p && p->valid();
            });
            return have;
        }))
        return;
    if (!meet::WalkToHost("farm-harvest")) return;
    std::vector<Row> rows;
    if (!PS::WaitFor("list_farmPlants", 60, [&] { OnGameThread([&] { rows = Chosen(ReadRows()); }); return !rows.empty(); }))
        return;
    PS::Mark("client_ready");
    std::string n;
    if (!PS::AwaitText("rows", n, 480)) return;
    for (size_t i = 0; i < rows.size(); ++i)
        if (!ClientRow(i, rows[i])) return;
    size_t puffBefore = 0;
    OnGameThread([&] { puffBefore = CountOfClass(L"prop_puffballMature_C"); });
    PS::Mark("client_end");
    std::string turned;
    if (!PS::AwaitText("turned", turned, kStep)) return;
    const int hostPuff = std::atoi(turned.c_str());
    if (hostPuff < 0) {
        RV::Say(kTag, RV::Outcome::Invalid, "the host's turn gave nothing to read here (its own verdict says why)");
        return;
    }
    if (hostPuff > 0) {
        // The host's births and destroys cross: no white mushroom left here, and the host's puffballs stand.
        size_t white = 1, puff = 0;
        if (!PS::WaitFor("the host's turn here", kArrivalBound, [&] {
                OnGameThread([&] {
                    white = CountOfClass(L"prop_food_mushroom7_C");
                    puff = CountOfClass(L"prop_puffballMature_C");
                });
                return white == 0 && static_cast<int>(puff) - static_cast<int>(puffBefore) == hostPuff;
            }, false)) {
            RV::Say(kTag, RV::Outcome::Invalid, "the host's turn reached this client as %zu white mushrooms and +%d of the host's +%d "
                    "puffballs", white, static_cast<int>(puff) - static_cast<int>(puffBefore), hostPuff);
            return;
        }
        PS::Mark("turned_seen", std::to_string(white) + " white mushrooms, +" +
                                    std::to_string(static_cast<int>(puff) - static_cast<int>(puffBefore)) + " puffballs");
    }
    if (!PS::Await("done", 600)) return;
    RV::Say(kTag, RV::Outcome::Pass, "the host's %zu rows and its turn of %d puffballs held here", rows.size(), hostPuff);
    UE_LOGI("farm-harvest: DONE on client");
}

}  // namespace

DWORD WINAPI FarmHarvestThread(LPVOID /*arg*/) {
    if (!PS::Begin("farm-harvest")) return 0;
    if (IsClientRole()) RunClient();
    else RunHost();
    return 0;
}

}  // namespace harness::autotest
