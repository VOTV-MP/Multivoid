// coop/dev/dish_server_drill_repair_guest.cpp -- the guest's side of the repair arm: see dish_server_drill_repair.h.
// Each command answers what this peer holds; the host judges. A walk is the director's.

#include "dish_server_drill_repair.h"

#include "dish_server_drill_detail.h"  // the farm's rows (src-local)
#include "drill_turns.h"               // the two-peer turns (src-local)

#include "harness/session_runtime.h"

#include "coop/dev/director/director.h"
#include "coop/dev/director/routes.h"
#include "coop/interactables/floppy_slot_sync.h"
#include "coop/interactables/serverbox_sync.h"
#include "coop/interactables/world_repair.h"
#include "coop/net/session.h"
#include "coop/notice/hint_feed.h"
#include "coop/player/players_registry.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/desk/dish.h"
#include "ue_wrap/devices/serverbox.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <algorithm>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace coop::dev::dish_server_drill::repair {
namespace {

namespace D  = detail;
namespace DR = coop::director;
namespace E  = ue_wrap::engine;
namespace GT = ue_wrap::game_thread;
namespace HF = coop::hint_feed;
namespace SB = ue_wrap::serverbox;
namespace SS = coop::serverbox_sync;
namespace TU = coop::dev::drill_turns;
namespace WR = coop::world_repair;

constexpr float kReachCm = 150.f;     // the director's stop at a box's bay
constexpr float kBayReachCm = 180.f;  // a route must end this near the bay, flat
constexpr int   kWalkDeadlineS = 300;

// The boxes' broken flags as this peer held them when it destroyed its one box.
std::map<std::string, bool> g_before;

// Where a box's bay stands, false when the box or its component is not there. Game thread.
bool Bay(const std::string& key, ue_wrap::FVector& at) {
    D::Farm farm;
    void* const box = D::ReadFarm(farm) ? D::BoxByKey(farm, key) : nullptr;
    void* const comp = box ? SB::TakeOutComponent(box) : nullptr;
    if (!comp) return false;
    at = E::GetComponentLocation(comp);
    return true;
}

bool WalkTo(const std::string& key) {
    std::shared_ptr<DR::BackgroundWalk> walk;
    TU::OnGT([&] {
        TU::Heal();
        ue_wrap::FVector bay{};
        if (Bay(key, bay)) walk = DR::StartBackgroundWalk(bay, kReachCm, kWalkDeadlineS);
    });
    if (!walk) return false;
    const bool ended = TU::Poll("the walk to the box's bay", kWalkDeadlineS + 30, [&] { return walk->state.load() != 0; });
    return ended && walk->state.load() == 1;
}

// The repair widget's end(true) on a box broken here; true once this peer's repair was sent to the host. Game thread.
bool SendRepair(const std::string& key) {
    D::Farm farm;
    void* const box = D::ReadFarm(farm) ? D::BoxByKey(farm, key) : nullptr;
    if (!box || !SB::ReadIsBroken(box)) return false;
    const uint64_t sent = SS::LaneCounts().repairsSent;
    return SB::CallRepairEnd(box, true) && SS::LaneCounts().repairsSent == sent + 1;
}

bool WaitMarker(const std::string& key, const std::string& k) {
    const int n = std::atoi(k.c_str());
    return TU::Poll("the host's marker box broken with its repair type", 120, [&] { return MarkerSeen(key, n); });
}

std::string MissingMarker(const std::string& k) { return "INVALID the host's marker " + k + " never showed here"; }

// ---- the commands ----

// The dish box and the two level boxes this player's feet reach, the shortest routes first.
std::string Reach() {
    std::vector<std::string> dishes, levels;
    TU::OnGT([&] {
        dishes = CleanBoxes(true, {});
        levels = CleanBoxes(false, {});
    });
    auto reached = [](const std::vector<std::string>& keys) {
        std::vector<std::pair<float, std::string>> out;
        for (const std::string& key : keys) {
            TU::OnGT([&] {
                void* const player = coop::players::Registry::Get().Local();
                ue_wrap::FVector from{}, bay{};
                float length = 0.f;
                if (player && E::TryGetActorLocation(player, from) && Bay(key, bay) &&
                    DR::RouteInLegs(player, from, bay, kBayReachCm, &length))
                    out.emplace_back(length, key);
            });
        }
        std::sort(out.begin(), out.end());
        return out;
    };
    const auto d = reached(dishes);
    const auto l = reached(levels);
    if (d.empty()) return "INVALID no NavMesh route reaches the bay of any dish box";
    if (l.size() < 2) return "INVALID no NavMesh route reaches the bays of two level boxes";
    UE_LOGI("%hs: the guest reaches dish box %hs (%.0f cm) and level boxes %hs, %hs", TU::Tag(), d[0].second.c_str(),
            d[0].first, l[0].second.c_str(), l[1].second.c_str());
    return "ok D=" + d[0].second + " L=" + l[0].second + " L2=" + l[1].second;
}

// A;B;C;disc;M;k -- after the marker, what the lanes did not bring of the staged state is written here, so that the
// press's effect can be seen on this peer.
std::string Staged(const std::vector<std::string>& a) {
    if (a.size() < 6) return "INVALID staged needs six words";
    if (!WaitMarker(a[4], a[5])) return MissingMarker(a[5]);
    std::string wrote, text;
    bool disc = false;
    TU::OnGT([&] {
        D::Farm farm;
        if (!D::ReadFarm(farm)) return;
        const Values va = ReadValues(a[0]), vb = ReadValues(a[1]), vc = ReadValues(a[2]);
        void* const boxA = D::BoxByKey(farm, a[0]);
        void* const boxB = D::BoxByKey(farm, a[1]);
        if (boxA && (!va.broken || !va.damaged)) {
            SB::ApplyBreak(boxA, true);
            Damage(a[0]);
            wrote += "A";
        }
        if (boxB && vb.upg != 2) {
            SB::WriteUpgrades(boxB, 2);
            wrote += "B";
        }
        disc = vc.disc >= 0 && vc.discKey == a[3];
        text = " A[" + Say(ReadValues(a[0])) + "] B[" + Say(ReadValues(a[1])) + "] C[" + Say(vc) + "]";
    });
    if (text.empty()) return "INVALID this guest's farm did not read";
    return TU::Text("ok wrote=%s cstaged=%d", wrote.empty() ? "none" : wrote.c_str(), disc ? 1 : 0) + text;
}

// A;B;C;M;k -- the three boxes after the host's respawn.
std::string After1(const std::vector<std::string>& a) {
    if (a.size() < 5) return "INVALID after1 needs five words";
    if (!WaitMarker(a[3], a[4])) return MissingMarker(a[4]);
    std::string bad, text;
    TU::OnGT([&] {
        const Values va = ReadValues(a[0]), vb = ReadValues(a[1]), vc = ReadValues(a[2]);
        if (!va.found || va.broken || va.damaged) bad += "A";
        if (!vb.found || vb.upg != 0) bad += "B";
        if (!vc.found || vc.disc >= 0) bad += "C";
        text = " A[" + Say(va) + "] B[" + Say(vb) + "] C[" + Say(vc) + "]";
    });
    if (text.empty()) return "INVALID this guest's boxes did not read";
    return "ok bad=" + (bad.empty() ? std::string("none") : bad) + text;
}

// D;E;M;k
std::string Seen2(const std::vector<std::string>& a) {
    if (a.size() < 4) return "INVALID seen2 needs four words";
    if (!WaitMarker(a[2], a[3])) return MissingMarker(a[3]);
    std::string bad, text;
    TU::OnGT([&] {
        const Values d = ReadValues(a[0]), e = ReadValues(a[1]);
        if (!d.broken) bad += "D";
        if (e.upg != 1) bad += "E";
        text = " D[" + Say(d) + "] E[" + Say(e) + "]";
    });
    if (text.empty()) return "INVALID this guest's boxes did not read";
    return "ok bad=" + (bad.empty() ? std::string("none") : bad) + text;
}

// D;C;disc;L -- this player repairs D at its bay, puts the disc into C, and repairs the level box L as its marker.
std::string Repair2(const std::vector<std::string>& a) {
    if (a.size() < 4) return "INVALID repair2 needs four words";
    if (!WalkTo(a[0])) return "INVALID the guest's walk to box D did not arrive";
    bool sent = false;
    TU::OnGT([&] { sent = SendRepair(a[0]); });
    if (!sent) return "FAIL row 2: the guest's repair of D was not sent to the host";
    if (!TU::Poll("the disc here and box C empty", 60, [&] { return PropLive(a[2]) && ReadValues(a[1]).disc < 0; }))
        return "INVALID this guest never had the disc and an empty box C";
    bool inserted = false;
    uint64_t sweeps = 0;
    TU::OnGT([&] {
        inserted = Insert(a[1], a[2]);
        sweeps = coop::floppy_slot_sync::dev::Sweeps();
    });
    if (!inserted) return "INVALID the guest's box C did not take the disc";
    if (!TU::Poll("a sweep of the disc lane since the insert", 60,
                  [&] { return coop::floppy_slot_sync::dev::Sweeps() > sweeps; }))
        return "INVALID this guest's disc lane never swept";
    if (!WalkTo(a[3])) return "INVALID the guest's walk to the marker box L did not arrive";
    TU::OnGT([&] { sent = SendRepair(a[3]); });
    if (!sent) return "INVALID the guest's repair of the marker box L was not sent";
    return "ok";
}

// X;disc;err;x;y;z;mark;disc3;L2;M;k -- the pieces of row 4 stand here, and this player walks to L2.
std::string Stage4(const std::vector<std::string>& a) {
    if (a.size() < 11) return "INVALID stage4 needs eleven words";
    if (!WaitMarker(a[9], a[10])) return MissingMarker(a[10]);
    const ue_wrap::FVector spot = AtOf(a, 3);
    std::string missing;
    const bool all = TU::Poll("the disc in X, the ERROR prop, the wall and the two discs' props", 120, [&] {
        missing.clear();
        const Values x = ReadValues(a[0]);
        if (x.disc < 0 || x.discKey != a[1]) missing += " disc-in-X";
        if (!PropLive(a[2])) missing += " error-prop";
        if (WallsNear(spot) < 1) missing += " wall";
        if (!PropLive(a[6])) missing += " marker-prop";
        if (!PropLive(a[7])) missing += " marker-disc";
        return missing.empty();
    });
    if (!all) return "INVALID this guest never had:" + missing;
    if (!WalkTo(a[8])) return "INVALID the guest's walk to the marker box L2 did not arrive";
    return "ok";
}

// How many rows of the refusal's line the player has been shown since the row `seq`. Game thread.
int RefusalRows(uint64_t seq) { return HF::CountEmitted("Only the host can use this button.", seq); }

// err;x;y;z;L2;L3;disc3 -- the three presses of this player, then the two markers. A press that did something, or was not
// refused and told, is answered at once with decided=1: the markers prove only that nothing happened. `rows` is what the
// player saw: the feed raises a repeated refusal once.
std::string Press4(const std::vector<std::string>& a) {
    if (a.size() < 7) return "INVALID press4 needs seven words";
    const ue_wrap::FVector spot = AtOf(a, 1);
    std::string why;
    if (!OpenSettings(why)) return "INVALID this guest's settings screen: " + why;
    std::vector<Ident> was;
    WR::Counts base{};
    uint64_t rowsFrom = 0;
    int dishes = 0;
    TU::OnGT([&] {
        was = DishBoxes();
        base = WR::LaneCounts();
        rowsFrom = HF::NewestSeq();
        dishes = ue_wrap::dish::Count();
    });
    static constexpr const char* kCases[] = {"respawnServers", "deleteErrors", "deleteWalls"};
    int changed = 0, walls = 0;
    bool error = false, ran = true;
    uint64_t sweepsAtPress = 0;
    unsigned long long frame = 0;
    for (const char* const button : kCases) {
        // Each press in a frame of its own.
        const bool pressed = TU::Poll("a new frame for the next press", 30, [&] {
            if (GT::FrameSerial() == frame) return false;
            frame = GT::FrameSerial();
            if (button == kCases[0]) sweepsAtPress = coop::floppy_slot_sync::dev::Sweeps();
            ran = Press(button) && ran;
            changed = Changed(was);
            error = PropLive(a[0]);
            walls = WallsNear(spot);
            UE_LOGI("%hs: after %hs: %d of %zu dish boxes changed, error prop %d, walls %d", TU::Tag(), button, changed,
                    was.size(), error ? 1 : 0, walls);
            return true;
        });
        ran = pressed && ran;
    }
    CloseSettings();
    if (!ran || was.empty()) return "INVALID a press did not run on this guest";
    WR::Counts now{};
    TU::OnGT([&] { now = WR::LaneCounts(); });
    uint64_t refused[3] = {}, lines = 0;
    for (int i = 0; i < 3; ++i) {
        refused[i] = now.refused[i] - base.refused[i];
        lines += now.lines[i] - base.lines[i];
    }
    const uint64_t dish = refused[static_cast<int>(WR::Verb::RespawnServer)];
    const uint64_t errors = refused[static_cast<int>(WR::Verb::DeleteErrors)];
    const uint64_t deletes = refused[static_cast<int>(WR::Verb::DeleteWalls)];
    const auto answer = [&](bool decided) {
        int rows = 0;
        TU::OnGT([&] { rows = RefusalRows(rowsFrom); });
        return TU::Text("ok decided=%d changed=%d boxes=%zu dishes=%d err=%d wall=%d lines=%llu rows=%d "
                        "refused=%llu/%llu/%llu", decided ? 1 : 0, changed, was.size(), dishes, error ? 1 : 0, walls,
                        static_cast<unsigned long long>(lines), rows,
                        static_cast<unsigned long long>(dish), static_cast<unsigned long long>(errors),
                        static_cast<unsigned long long>(deletes));
    };
    if (changed != 0 || !error || walls < 1 || lines != 3 || dish != static_cast<uint64_t>(dishes) || errors != 1 ||
        deletes != 1)
        return answer(true);
    if (!TU::Poll("the refusal's line shown", 60, [&] { return RefusalRows(rowsFrom) > 0; }))
        return "INVALID the refusal's line was never raised for this player";

    // The disc lane's marker: after a whole sweep since the press, a disc into a level box; after the next one, the
    // repair of L2.
    if (!TU::Poll("a sweep of the disc lane since the press", 60,
                  [&] { return coop::floppy_slot_sync::dev::Sweeps() > sweepsAtPress; }))
        return "INVALID this guest's disc lane never swept after the press";
    bool inserted = false;
    uint64_t sweeps = 0;
    TU::OnGT([&] {
        inserted = Insert(a[5], a[6]);
        sweeps = coop::floppy_slot_sync::dev::Sweeps();
    });
    if (!inserted) return "INVALID the guest's level box L3 did not take the marker disc";
    if (!TU::Poll("a sweep of the disc lane since the marker disc", 60,
                  [&] { return coop::floppy_slot_sync::dev::Sweeps() > sweeps; }))
        return "INVALID this guest's disc lane never swept after the marker disc";
    if (!WalkTo(a[4])) return "INVALID the guest's walk back to the marker box L2 did not arrive";
    bool sent = false;
    TU::OnGT([&] { sent = SendRepair(a[4]); });
    if (!sent) return "INVALID the guest's repair of the marker box L2 was not sent";
    return answer(false);
}

// err;x;y;z;mark -- once the marker prop is gone here.
std::string After6(const std::vector<std::string>& a) {
    if (a.size() < 5) return "INVALID after6 needs five words";
    if (!TU::Poll("the marker prop gone here", 120, [&] { return !PropLive(a[4]); }))
        return "INVALID the host's destroy of the marker prop never showed here";
    const ue_wrap::FVector spot = AtOf(a, 1);
    bool error = false;
    int walls = 0;
    TU::OnGT([&] {
        error = PropLive(a[0]);
        walls = WallsNear(spot);
    });
    return TU::Text("ok err=%d wall=%d", error ? 1 : 0, walls);
}

// I -- this peer notes every box's broken flag, then destroys its box I.
std::string Destroy3(const std::vector<std::string>& a) {
    bool gone = false;
    TU::OnGT([&] {
        D::Farm farm;
        if (!D::ReadFarm(farm)) return;
        g_before.clear();
        for (const D::BoxRow& b : farm.boxes)
            if (b.live) g_before[D::Narrow(b.key)] = b.broken;
        void* const box = D::BoxByKey(farm, a[0]);
        gone = box && E::DestroyActor(box);
    });
    return gone ? std::string("ok") : "INVALID this guest had no live box I to destroy";
}

// F;G;I;M;k
std::string After3(const std::vector<std::string>& a) {
    if (a.size() < 5) return "INVALID after3 needs five words";
    if (g_before.empty()) return "INVALID this guest noted no flags before";
    if (!WaitMarker(a[3], a[4])) return MissingMarker(a[4]);
    bool f = false, g = false;
    int changed = -1;
    TU::OnGT([&] {
        D::Farm farm;
        if (!D::ReadFarm(farm)) return;
        f = ReadValues(a[0]).broken;
        g = ReadValues(a[1]).broken;
        changed = 0;
        for (const D::BoxRow& b : farm.boxes) {
            const std::string key = D::Narrow(b.key);
            const auto it = g_before.find(key);
            if (!b.live || it == g_before.end() || key == a[0] || key == a[1] || key == a[3]) continue;
            if (b.broken != it->second) {
                ++changed;
                UE_LOGI("%hs: broken flag changed on box %hs: %d->%d", TU::Tag(), key.c_str(), it->second ? 1 : 0,
                        b.broken ? 1 : 0);
            }
        }
    });
    if (changed < 0) return "INVALID this guest's farm did not read";
    return TU::Text("ok F=%d G=%d changed=%d", f ? 1 : 0, g ? 1 : 0, changed);
}

// J;M;k
std::string After5(const std::vector<std::string>& a) {
    if (a.size() < 3) return "INVALID after5 needs three words";
    if (!WaitMarker(a[1], a[2])) return MissingMarker(a[2]);
    Values j;
    TU::OnGT([&] { j = ReadValues(a[0]); });
    return TU::Text("ok J=%d", j.found && j.broken ? 1 : 0) + " J[" + Say(j) + "]";
}

std::string Run(int, const std::string& command) {
    if (!TU::Poll("the drill's readers", 60, [] { return D::ReadersReady(); }))
        return "INVALID the guest's readers did not resolve";
    const size_t space = command.find(' ');
    const std::string verb = command.substr(0, space);
    const std::vector<std::string> a = Args(space == std::string::npos ? std::string() : command.substr(space + 1));
    if (verb == "reach") return Reach();
    if (verb == "staged") return Staged(a);
    if (verb == "after1") return After1(a);
    if (verb == "seen2") return Seen2(a);
    if (verb == "repair2") return Repair2(a);
    if (verb == "stage4") return Stage4(a);
    if (verb == "press4") return Press4(a);
    if (verb == "after6") return After6(a);
    if (verb == "destroy3") return Destroy3(a);
    if (verb == "after3") return After3(a);
    if (verb == "leave" || verb == "joined") return "ok";
    if (verb == "after5") return After5(a);
    return "INVALID unknown command " + verb;
}

}  // namespace

void RunGuest() {
    TU::RunGuest(
        [] {
            return harness::session_runtime::Session().connected() && coop::net_pump::HasAnnouncedWorldReady() &&
                   coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle;
        },
        // The rig kills this guest and relaunches it at this line (--rejoin-marker).
        "leave", [] { UE_LOGI("dish_server_drill: the guest is ready to be relaunched"); }, &Run);
}

}  // namespace coop::dev::dish_server_drill::repair
