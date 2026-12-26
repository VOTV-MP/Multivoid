// coop/dev/inventory_pickup_drill_client.cpp -- the pickup drill's client half (see coop/dev/inventory_pickup_drill.h):
// life 1 walks to the host's three things, pockets them and walks off; the rejoined life checks what it came back with.

#include "coop/comms/chat_sync.h"
#include "coop/config/config.h"
#include "coop/dev/director/director.h"
#include "coop/dev/director/routes.h"
#include "coop/dev/prop_act_drill.h"   // the act drill's handshake reads: the host's line, OwnJoinOver, NowMs
#include "coop/player/players_registry.h"
#include "coop/props/prop_act_request.h"
#include "inventory_pickup_drill_detail.h"   // co-located private headers (src tree, not include/)
#include "record_digest.h"
#include "ue_wrap/actors/floppy_disc.h"
#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/desk/drive_chain.h"
#include "ue_wrap/engine/engine.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

namespace coop::dev::inventory_pickup_drill::detail {
namespace {

namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;
namespace DC = ue_wrap::drive_chain;
namespace FD = ue_wrap::floppy_disc;
namespace SR = ue_wrap::save_record;
namespace KI = coop::prop_key_index;
namespace PAR = coop::prop_act_request;
namespace PAD = coop::dev::prop_act_drill::detail;
namespace RV = coop::rig_verdict;

constexpr int kWalkDeadlineS = 60, kAwayDeadlineS = 150;

bool HoldsData(Kind kind, void* actor) {
    if (kind == Kind::Drive) {
        ue_wrap::signal_dynamic::Row row;
        return DC::EnsureResolved() && DC::ReadDriveRow(actor, row) && row.size > 0.f;
    }
    if (kind == Kind::Disc) {
        FD::DiscContent c;
        return FD::EnsureResolved() && FD::ReadDiscContent(actor, c) && !c.data.empty();
    }
    return true;
}

// CLIENT, with VOTVCOOP_INV_PICKUP_DRILL_SAVE set: ask the engine to write this world's save
// object, once. A client's save cycle is held off before it ever reaches the engine, so the gate on
// the engine's save function is never asked in a normal run and would rot unseen. The slot name is
// a scratch one the boot sweep removes, in case the gate ever lets it through.
void ClientWriteGateProbe() {
    static const bool s_on = !::coop::config::ReadEnv("VOTVCOOP_INV_PICKUP_DRILL_SAVE").empty();
    if (!s_on) return;
    void* slot = ue_wrap::inventory::ResolveSaveSlot();
    void* gsCdo = R::FindClassDefaultObject(L"GameplayStatics");
    void* fn = gsCdo ? R::FindFunction(R::ClassOf(gsCdo), L"SaveGameToSlot") : nullptr;
    if (!slot || !fn) {
        UE_LOGE("[INV-PICKUP-DRILL] CLIENT write gate probe: not resolvable (slot=%p fn=%p)", slot, fn);
        return;
    }
    std::wstring name = L"zcoop_gateprobe";
    R::FString fs{};
    fs.Data = name.data();
    fs.Num  = static_cast<int32_t>(name.size()) + 1;
    fs.Max  = fs.Num;
    ue_wrap::ParamFrame f(fn);
    f.Set<void*>(L"SaveGameObject", slot);
    f.SetRaw(L"SlotName", &fs, sizeof(fs));
    f.Set<int32_t>(L"UserIndex", 0);
    const bool called = ue_wrap::Call(gsCdo, f);
    const bool wrote = called && f.Get<uint8_t>(L"ReturnValue") != 0;
    UE_LOGI("[INV-PICKUP-DRILL] CLIENT write gate probe: SaveGameToSlot('%ls') -> %hs", name.c_str(),
            !called ? "CALL FAILED" : wrote ? "WRITTEN -- THE GATE LET A CLIENT WORLD SAVE THROUGH"
                                            : "refused (the gate held)");
}

// Pocket waits for one pocket's outcome; Away is life 1's walk off; Check is the rejoined life's whole job.
enum class Step : uint8_t { Join, Find, Walk, Pocket, Away, Check, Done };
struct ClientRun {
    Step     step = Step::Join;
    uint64_t stepAt = 0, feedAt = 0;
    int      life = 0;                  // as the host said it, 0 until then
    int      thing = 0;                 // the index into kThings being pocketed
    bool     asked = false;             // the pocket in flight was asked of the host
    ue_wrap::CachedObjRef prop;
    std::shared_ptr<coop::director::BackgroundWalk> walk;
    uint32_t refused[coop::net::kPropActReasons] = {};   // the refusal counts before the pocket in flight
};
ClientRun g_client;

constexpr const char* kReasons[coop::net::kPropActReasons] = {"granted", "gone", "wrong family", "held", "reach", "queue full",
                                                              "dead"};

void Enter(Step step) {
    g_client.step = step;
    g_client.stepAt = PAD::NowMs();
}

bool Late() { return PAD::NowMs() - g_client.stepAt > kBoundMs; }

constexpr int kBoundS = static_cast<int>(kBoundMs / 1000);

// The three keys off the host's seeded line.
bool ParseKeys(const std::string& line) {
    size_t at = 0;
    for (std::wstring& key : g_keys) {
        at = line.find_first_not_of(' ', at);
        if (at == std::string::npos) return false;
        const size_t end = line.find(' ', at);
        const std::string word = line.substr(at, end == std::string::npos ? end : end - at);
        key.assign(word.begin(), word.end());
        at = end;
    }
    return true;
}

// The join over, then the host's two lines. The life line is a live row only while it is on screen, so it is read from the
// session's start.
void ClientJoinTick() {
    ClientRun& c = g_client;
    const uint64_t now = PAD::NowMs();
    if (now - c.feedAt < kFeedEveryMs) return;
    c.feedAt = now;
    std::string said;
    if (!c.life && PAD::HostSaidLive(kHostLife, &said)) c.life = std::atoi(said.c_str());
    if (!LocalPlayer() || !PAD::OwnJoinOver()) {
        c.stepAt = 0;   // the wait counts from the join's end
        return;
    }
    if (!c.stepAt) c.stepAt = now;
    std::string keys;
    const bool seeded = PAD::HostSaid(kHostSeeded, &keys);
    if (!seeded || c.life <= 0) {
        if (Late()) Decide(RV::Outcome::Invalid, "the host never said %s within %d s",
                           seeded ? "which life this is" : "it had seeded", kBoundS);
        return;
    }
    if (!ParseKeys(keys)) {
        Decide(RV::Outcome::Invalid, "the host's seeded line does not carry three keys: '%s'", keys.c_str());
        return;
    }
    KeyCensus();   // what stands in the world BEFORE this peer acts
    Enter(c.life == 1 ? Step::Find : Step::Check);
}

// Life 1 is over once the walk off has ended, or there was none to make.
void ClientLifeDone(const char* tail) {
    UE_LOGI("[INV-PICKUP-DRILL] CLIENT LIFE DONE%hs", tail);
    KeyCensus();
    Enter(Step::Done);
}

// The rest of life 1 once the three are carried: the write-gate probe, the vitals no fresh life has, and a walk off, so the
// pose the profile records is somewhere the start point is not.
void ClientFinish() {
    ClientWriteGateProbe();

    namespace V = ue_wrap::vitals;
    const bool wrote = V::Write(V::Field::Food, kDrillFood) && V::Write(V::Field::Sleep, kDrillSleep);
    UE_LOGI("[INV-PICKUP-DRILL] vitals set to food=%.0f sleep=%.0f -> %hs", kDrillFood, kDrillSleep,
            wrote ? "written" : "WRITE FAILED");
    if (!wrote) {
        Decide(RV::Outcome::Invalid, "the food and sleep could not be written");
        return;
    }

    // A point the NavMesh can route to, eight ways round at 15 m: the route's own last point is on the mesh by
    // construction, which a computed offset is not.
    void* player = LocalPlayer();
    ue_wrap::FVector me{}, end{};
    const char* why = nullptr;
    if (!player) why = "no local player";
    else if (!E::TryGetActorLocation(player, me)) why = "the player's location could not be read";
    else {
        why = "no route of 8 m or more from here";
        for (int k = 0; k < 8 && why; ++k) {
            const float a = static_cast<float>(k) * 0.785398f;
            const ue_wrap::FVector want{me.X + 1500.f * std::cos(a), me.Y + 1500.f * std::sin(a), me.Z};
            std::vector<ue_wrap::FVector> route;
            if (!coop::director::RouteFrom(player, me, want, &route) || route.size() < 2) continue;
            if (std::hypot(route.back().X - me.X, route.back().Y - me.Y) < 800.f) continue;  // a route that ends at our feet
            end = route.back();
            why = nullptr;
        }
    }
    if (why) {
        UE_LOGW("[INV-PICKUP-DRILL] %hs -- the player stays put", why);
        ClientLifeDone(" (no walk)");
        return;
    }
    g_client.walk = coop::director::StartBackgroundWalk(end, 200.f, kAwayDeadlineS);
    Enter(Step::Away);
}

// A walk that fails is said, not judged: the profile's content does not depend on it.
void ClientAwayTick() {
    if (g_client.walk->state.load() == 0) return;
    const coop::director::DirectorGoal& goal = g_client.walk->goal;
    if (void* player = coop::players::Registry::Get().Local()) {
        ue_wrap::FVector at{};
        ue_wrap::FRotator rot{};
        char place[48] = "(unread)", yaw[16] = "(unread)";   // no numbers for what was not read
        if (E::TryGetActorLocation(player, at)) std::snprintf(place, sizeof(place), "(%.0f, %.0f, %.0f)", at.X, at.Y, at.Z);
        if (E::TryGetActorRotation(player, rot)) std::snprintf(yaw, sizeof(yaw), "%.0f", rot.Yaw);
        UE_LOGI("[INV-PICKUP-DRILL] walked (%hs) -- the player now stands at %hs yaw=%hs",
                goal.reached ? "reached" : goal.failReason, place, yaw);
    }
    g_client.walk.reset();
    // The profile that says so reaches the host on the lane's next poll.
    ClientLifeDone("");
}

// The walk is over: the thing must hold its data, then the game's own verb pockets it, which a guest asks of the host.
void ClientPocket() {
    ClientRun& c = g_client;
    const Thing& t = kThings[c.thing];
    void* player = LocalPlayer();
    void* prop = c.prop.Get();
    if (!player || !prop) {
        Decide(RV::Outcome::Invalid, "the %s or the player was gone before the pickup", t.label);
        return;
    }
    if (!HoldsData(t.kind, prop)) {
        Decide(RV::Outcome::Fail, "the %s's contents did not reach this player", t.label);
        return;
    }
    // The record as the item itself serializes it, before the verb runs; the carried record differs from it in the bool group
    // by design (addObject appends the owner's `fridge` flag to bools[0]). The first capture for a class runs the codec's
    // convention check, which can eject that class from the record lane for the session; the warning then names it.
    SR::SaveRecord before;
    if (SR::CaptureRecord(prop, before))
        UE_LOGI("[INV-PICKUP-DRILL] before the pickup '%ls' key='%ls': %hs", t.cls, g_keys[c.thing].c_str(),
                coop::dev::record_digest::ValuesOf(before).c_str());
    for (size_t r = 0; r < coop::net::kPropActReasons; ++r)
        c.refused[r] = PAR::dev::RefusedCount(static_cast<coop::net::PropActReason>(r));
    bool taken = false;
    if (!E::CallPutObjectInventory2(player, prop, true, taken)) {
        Decide(RV::Outcome::Invalid, "the pickup call on the %s could not run", t.label);
        return;
    }
    c.asked = !taken && PAR::dev::PendingId() != 0;
    Enter(Step::Pocket);
}

// The pocket's outcome: the host's refusal, or the thing in the inventory once no request is open.
void ClientPocketTick() {
    ClientRun& c = g_client;
    const Thing& t = kThings[c.thing];
    for (size_t r = 0; r < coop::net::kPropActReasons; ++r) {
        if (PAR::dev::RefusedCount(static_cast<coop::net::PropActReason>(r)) == c.refused[r]) continue;
        Decide(RV::Outcome::Fail, "the host refused the pocket of the %s (%s)", t.label, kReasons[r]);
        return;
    }
    ue_wrap::inventory::PlayerInventory now;
    if (PAR::dev::PendingId() == 0 && ue_wrap::inventory::ReadAll(now) && FindCarried(now, g_keys[c.thing])) {
        UE_LOGI("[INV-PICKUP-DRILL] putObjectInventory2('%ls' key='%ls') -> POCKETED%hs", t.cls, g_keys[c.thing].c_str(),
                c.asked ? " (asked the host)" : "");
        if (++c.thing < kThingCount) Enter(Step::Find);
        else ClientFinish();
        return;
    }
    if (Late())
        Decide(RV::Outcome::Invalid, "the %s did not reach the inventory within %d s (%s)", t.label, kBoundS,
               c.asked ? "the host was asked" : "the host was not asked");
}

// The rejoined life: the three carried, and none of them also standing in this world.
void ClientCheckTick() {
    ue_wrap::inventory::PlayerInventory now;
    if (!ue_wrap::inventory::ReadAll(now)) {
        if (Late()) Decide(RV::Outcome::Invalid, "the rejoined player's inventory did not read within %d s", kBoundS);
        return;
    }
    for (int i = 0; i < kThingCount; ++i) {
        int count = 0;
        FindCarried(now, g_keys[i], &count);
        if (count == 1) continue;
        if (!count) Decide(RV::Outcome::Fail, "the rejoined player does not carry the %s", kThings[i].label);
        else Decide(RV::Outcome::Fail, "the rejoined player carries the %s %d times", kThings[i].label, count);
        return;
    }
    int which = 0;
    const KI::Read read = StandingInWorld(which);
    if (read == KI::Read::Hit) {
        Decide(RV::Outcome::Fail, "the %s is carried and also stands in the rejoined player's world", kThings[which].label);
        return;
    }
    if (read == KI::Read::Pending) {
        if (Late()) Decide(RV::Outcome::Invalid, "the object index did not answer for the %s within %d s", kThings[which].label,
                           kBoundS);
        return;
    }
    coop::chat_sync::QueueSend(kClientChecked);
    UE_LOGI("[INV-PICKUP-DRILL] CLIENT: life 2 carries the three and none of them stands in this world");
    KeyCensus();
    Enter(Step::Done);
}

}  // namespace

void ClientTick() {
    ClientRun& c = g_client;
    switch (c.step) {
    case Step::Join:
        ClientJoinTick();
        return;
    case Step::Find: {
        void* prop = nullptr;
        ue_wrap::FVector at{};
        if (!LocalPlayer() || KI::Resolve(g_keys[c.thing], &prop) != KI::Read::Hit || !E::TryGetActorLocation(prop, at)) {
            if (Late()) Decide(RV::Outcome::Invalid, "the %s was not found in this player's world within %d s",
                               kThings[c.thing].label, kBoundS);
            return;
        }
        c.prop.Set(prop);
        c.walk = coop::director::StartBackgroundWalk(at, kReachCm, kWalkDeadlineS, false, prop);
        Enter(Step::Walk);
        return;
    }
    case Step::Walk: {
        const int state = c.walk->state.load();
        if (state == 0) return;
        if (state != 1) {
            Decide(RV::Outcome::Invalid, "the walk to the %s failed: %s", kThings[c.thing].label, c.walk->goal.failReason);
            return;
        }
        c.walk.reset();
        ClientPocket();
        return;
    }
    case Step::Pocket:
        ClientPocketTick();
        return;
    case Step::Away:
        ClientAwayTick();
        return;
    case Step::Check:
        ClientCheckTick();
        return;
    case Step::Done:
        return;
    }
}

}  // namespace coop::dev::inventory_pickup_drill::detail
