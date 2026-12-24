// coop/dev/dish_server_drill.cpp -- the drill's thread and its measure arm, the host's turns and the guest's commands:
// see coop/dev/dish_server_drill.h. The readings are dish_server_drill_table.cpp's; the turns' signals and the verdict
// are drill_turns.h's, under the stem `dishsrv`. Every act of this arm is a direct call; nobody walks.

#include "coop/dev/dish_server_drill.h"

#include "dish_server_drill_detail.h"  // the farm's rows (src-local)
#include "dish_server_drill_repair.h"  // the repair arms (src-local)
#include "drill_turns.h"               // the two-peer turns (src-local)

#include "harness/autotest.h"  // IsClientRole
#include "harness/session_runtime.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/desk/dish.h"
#include "ue_wrap/devices/serverbox.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

namespace coop::dev::dish_server_drill {
namespace {

using namespace detail;
namespace D = ue_wrap::dish;
namespace PS = harness::autotest::peer_signal;
namespace RV = coop::rig_verdict;
namespace SB = ue_wrap::serverbox;
namespace TU = coop::dev::drill_turns;
using TU::Invalid;
using TU::OnGT;
using TU::Poll;

constexpr int kUpgrades = 2;                       // what both peers' copies of the first box start with
constexpr const char* kRejoinCommand = "leave";  // answered ok, the guest then says the rig's marker

// The guest's boxes and their broken flags as it destroyed its one box.
std::vector<std::pair<void*, bool>> g_before;

// The farm read and, with a name, printed. Game thread.
bool ReadAndPrint(const char* table, Farm& farm) {
    if (!ReadFarm(farm)) return false;
    if (table) PrintTable(table, farm);
    return true;
}

// The dish's rows once they have stood unchanged for 5 s, or after 60 s: a reading, not a verdict.
void Settle(size_t dish) {
    std::wstring last;
    const ULONGLONG from = ::GetTickCount64();
    ULONGLONG since = from;
    for (;;) {
        std::wstring rows;
        OnGT([&] {
            Farm farm;
            if (ReadFarm(farm)) rows = RowsOfDish(farm, dish);
        });
        const ULONGLONG now = ::GetTickCount64();
        if (rows != last) {
            last = rows;
            since = now;
        }
        if (now - since >= 5000) {
            UE_LOGI("%hs: the rows of dish %zu stood 5 s, last changed %llu ms into the wait", kTag, dish, since - from);
            return;
        }
        if (now - from >= 60000) {
            UE_LOGI("%hs: the rows of dish %zu still changed after 60 s", kTag, dish);
            return;
        }
        ::Sleep(100);
    }
}

// respawnServer() on every dish, as the settings' server button calls it. Game thread.
bool RespawnAll() {
    const int count = D::Count();
    int called = 0;
    for (int i = 0; i < count; ++i)
        if (void* const dish = D::DishByIndex(i); dish && D::CallRespawnServer(dish)) ++called;
    UE_LOGI("%hs: respawnServer called on %d of %d dishes", kTag, called, count);
    return count > 0 && called == count;
}

// ---- the guest ----

// `ok <sum>`, the named table printed first.
std::string Answer(const char* table) {
    Farm farm;
    bool read = false;
    OnGT([&] { read = ReadAndPrint(table, farm); });
    return read ? "ok " + SumWords(farm) : std::string("INVALID this guest's farm did not read");
}

std::string WaitBroken(const std::string& key) {
    if (!Poll("the first dish's box broken here", 60, [&] {
            Farm farm;
            if (!ReadFarm(farm)) return false;
            void* const box = BoxByKey(farm, key);
            return box && SB::ReadIsBroken(box);
        }))
        return "INVALID the box of the key '" + key + "' did not break here in 60 s";
    return Answer(nullptr);
}

std::string Upgrade(const std::string& key) {
    bool wrote = false;
    OnGT([&] {
        Farm farm;
        if (!ReadFarm(farm)) return;
        void* const box = BoxByKey(farm, key);
        wrote = box && SB::WriteUpgrades(box, kUpgrades);
    });
    return wrote ? Answer(nullptr) : "INVALID this guest has no box of the key '" + key + "' to upgrade";
}

std::string Destroy(size_t dish) {
    bool gone = false;
    OnGT([&] {
        Farm farm;
        if (!ReadFarm(farm)) return;
        const char* route = nullptr;
        void* const box = BoxOfDish(farm, dish, route);
        if (!box) return;
        g_before.clear();
        std::wstring key;
        for (const BoxRow& b : farm.boxes) {
            if (b.live) g_before.emplace_back(b.box, b.broken);
            if (b.box == box) key = b.key;
        }
        gone = ue_wrap::engine::DestroyActor(box);
        UE_LOGI("%hs: the guest destroyed the box of dish %zu, key=%ls, found by %hs (done %d)", kTag, dish, key.c_str(),
                route, gone ? 1 : 0);
    });
    return gone ? Answer(nullptr) : std::string("INVALID this guest had no live box of the second dish to destroy");
}

// Whether the box's broken flag differs from the one noted as the guest destroyed its box. A box born since counts
// as whole then.
bool Changed(const BoxRow& b, bool& was) {
    was = false;
    for (const auto& [box, broken] : g_before)
        if (box == b.box) was = broken;
    return b.live && b.broken != was;
}

std::string OneGone() {
    const bool turned = Poll("a box of this guest turned broken", 60, [] {
        Farm farm;
        if (!ReadFarm(farm)) return false;
        bool was = false;
        for (const BoxRow& b : farm.boxes)
            if (Changed(b, was) && b.broken) return true;
        return false;
    });
    OnGT([] {
        Farm farm;
        if (!ReadFarm(farm)) return;
        bool was = false;
        for (const BoxRow& b : farm.boxes)
            if (Changed(b, was))
                UE_LOGI("%hs: broken flag changed key=%ls %d->%d", kTag, b.key.c_str(), was ? 1 : 0, b.broken ? 1 : 0);
    });
    if (!turned) UE_LOGI("%hs: no box of this guest turned broken in 60 s", kTag);
    return Answer("one-gone");
}

std::string Run(int, const std::string& command) {
    if (!Poll("the drill's readers", 60, [] { return ReadersReady(); })) return "INVALID the guest's readers did not resolve";
    const size_t space = command.find(' ');
    const std::string verb = command.substr(0, space);
    const std::string args = space == std::string::npos ? std::string() : command.substr(space + 1);
    const size_t dish = std::strtoul(args.c_str(), nullptr, 10);
    if (verb == "table") return Answer(args.c_str());
    if (verb == "waitbroken") return WaitBroken(args);
    if (verb == "upg") return Upgrade(args);
    if (verb == "after") {
        const std::string now = Answer("after-0s");
        if (now.compare(0, 2, "ok") != 0) return now;
        Settle(dish);
        return Answer("after-settled");
    }
    if (verb == "press") {
        bool ran = false;
        OnGT([&] { ran = RespawnAll(); });
        if (!ran) return "INVALID respawnServer did not run on every dish of this guest";
        Settle(dish);
        return Answer("guest-press");
    }
    if (verb == "destroy") return Destroy(dish);
    if (verb == "onegone") return OneGone();
    if (verb == kRejoinCommand) return Answer(nullptr);
    if (verb == "rejoined") {
        Settle(dish);
        return Answer("rejoined");
    }
    return "INVALID unknown command " + verb;
}

void RunGuest() {
    TU::RunGuest(
        [] {
            return harness::session_runtime::Session().connected() && coop::net_pump::HasAnnouncedWorldReady() &&
                   coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle;
        },
        // The rig kills this guest and relaunches it at this line (--rejoin-marker).
        kRejoinCommand, [] { UE_LOGI("dish_server_drill: the guest is ready to be relaunched"); }, &Run);
}

// ---- the host ----

bool HostTable(const char* name) {
    Farm farm;
    bool read = false;
    OnGT([&] { read = ReadAndPrint(name, farm); });
    if (!read) Invalid("the host's farm did not read for the table %hs", name);
    return read;
}

// The guest's ok to `command`, its sum said here. False with the verdict said.
bool Guest(const std::string& command, int seconds) {
    std::string text;
    const TU::Answer answer = TU::Ask(command, seconds, text);
    if (answer == TU::Answer::Ok) {
        UE_LOGI("%hs: the guest answered '%hs': %hs", kTag, command.c_str(), text.c_str());
        return true;
    }
    Invalid("'%hs' got no ok", command.c_str());
    return false;
}

// T1: the first dish's box broken and upgraded on both. `dishes` gets the first three dishes that hold a live box.
bool BreakAndUpgrade(size_t (&dishes)[3]) {
    std::string key;
    bool broke = false;
    OnGT([&] {
        Farm farm;
        if (!ReadFarm(farm)) return;
        size_t found = 0;
        for (size_t i = 0; i < farm.dishes.size() && found < 3; ++i)
            if (farm.dishes[i].box) dishes[found++] = i;
        if (found < 3) return;
        void* const box = farm.dishes[dishes[0]].box;
        for (const BoxRow& b : farm.boxes)
            if (b.box == box) {
                key = Narrow(b.key);
                UE_LOGI("%hs: the host breaks the box of dish %zu, key=%ls, broken before %d", kTag, dishes[0],
                        b.key.c_str(), b.broken ? 1 : 0);
            }
        broke = !key.empty() && key != "None" && SB::CallBreakServer(box);
    });
    if (!broke) {
        Invalid("fewer than three dishes hold a live box, or the first box has no key or did not take breakServer");
        return false;
    }
    if (!Guest("waitbroken " + key, 120)) return false;
    bool wrote = false;
    OnGT([&] {
        Farm farm;
        if (!ReadFarm(farm)) return;
        void* const box = BoxByKey(farm, key);
        wrote = box && SB::WriteUpgrades(box, kUpgrades);
    });
    if (!wrote) {
        Invalid("the host's box did not take the upgrades");
        return false;
    }
    return Guest("upg " + key, 60) && HostTable("before") && Guest("table before", 60);
}

// T4: the guest destroys its box of the second dish, then the host breaks the third dish's box.
bool DestroyThenBreak(const size_t (&dishes)[3]) {
    if (!Guest("destroy " + std::to_string(dishes[1]), 60)) return false;
    bool broke = false;
    OnGT([&] {
        Farm farm;
        if (!ReadFarm(farm)) return;
        const char* route = nullptr;
        void* const box = BoxOfDish(farm, dishes[2], route);
        if (!box) return;
        for (const BoxRow& b : farm.boxes)
            if (b.box == box)
                UE_LOGI("%hs: the host breaks the box of dish %zu, key=%ls, found by %hs, broken before %d", kTag,
                        dishes[2], b.key.c_str(), route, b.broken ? 1 : 0);
        broke = SB::CallBreakServer(box);
    });
    if (!broke) {
        Invalid("the host had no live box of the third dish to break");
        return false;
    }
    return Guest("onegone", 180) && HostTable("one-gone");
}

// T5: the guest is relaunched by the rig. Its first life still takes commands until it dies, so the next one is sent
// only once its slot has gone and the slot is ready again.
bool Rejoin(size_t dish) {
    if (!Guest(kRejoinCommand, 60)) return false;
    const auto ready = [] { return harness::session_runtime::Session().IsSlotWorldReady(1); };
    if (!Poll("the guest's slot to depart", 600, [&] { return !ready(); })) {
        Invalid("the guest never left: does the run rejoin it?");
        return false;
    }
    if (!Poll("the relaunched guest's world ready", 900, ready)) {
        Invalid("the relaunched guest never came back");
        return false;
    }
    if (!Guest("rejoined " + std::to_string(dish), 600)) return false;
    Settle(dish);
    return HostTable("rejoined");
}

void RunHost() {
    TU::StepIs("T0");
    if (!PS::Begin(kTag) || !PS::Await(TU::HelloName().c_str(), 900)) return;
    if (!Poll("the guest's world ready and the drill's readers", 900, [] {
            return harness::session_runtime::Session().IsSlotWorldReady(1) && ReadersReady();
        })) {
        Invalid("the guest's world or the host's readers never came");
        return;
    }
    if (!HostTable("start") || !Guest("table start", 120)) return;
    TU::StepPassed();

    TU::StepIs("T1");
    size_t dishes[3] = {};
    if (!BreakAndUpgrade(dishes)) return;
    TU::StepPassed();

    TU::StepIs("T2");
    bool ran = false;
    Farm farm;
    OnGT([&] {
        ran = RespawnAll();
        ran = ReadAndPrint("host-in-call", farm) && ran;
    });
    if (!ran) {
        Invalid("respawnServer did not run on every dish, or the farm did not read after it");
        return;
    }
    const std::string first = std::to_string(dishes[0]);
    if (!Guest("after " + first, 180)) return;
    Settle(dishes[0]);
    if (!HostTable("after-settled")) return;
    TU::StepPassed();

    TU::StepIs("T3");
    if (!Guest("press " + first, 180)) return;
    Settle(dishes[0]);
    if (!HostTable("guest-press")) return;
    TU::StepPassed();

    TU::StepIs("T4");
    if (!DestroyThenBreak(dishes)) return;
    TU::StepPassed();

    TU::StepIs("T5");
    if (!Rejoin(dishes[0])) return;
    TU::StepPassed();
    RV::Say(kTag, RV::Outcome::Pass, "measured");
}

}  // namespace

DWORD WINAPI Thread(LPVOID) {
    const std::string arm = coop::config::ResolveString(coop::config_registry::rows::dish_server_drill);
    TU::Open(kTag, "dishsrv");
    const bool guest = harness::autotest::IsClientRole();
    if (arm == "measure") {
        if (guest)
            RunGuest();
        else
            RunHost();
    } else if (arm == "repair" || arm == "repair_join") {
        if (guest)
            repair::RunGuest();
        else
            repair::RunHost(arm == "repair_join");
    } else if (arm == "repair_alone" && !guest) {
        repair::RunAlone();
    } else {
        RV::Say(kTag, RV::Outcome::Invalid,
                "dish_server_drill '%hs' is not measure, repair, repair_join, or repair_alone on a host",
                arm.c_str());
    }
    return 0;
}

}  // namespace coop::dev::dish_server_drill
