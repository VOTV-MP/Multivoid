// coop/dev/roach_drill.cpp -- see coop/dev/roach_drill.h.

#include "coop/dev/roach_drill.h"

#include "harness/autotest.h"  // IsClientRole
#include "harness/autotest/peer_signal.h"
#include "harness/session_runtime.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/roach_sync.h"
#include "coop/dev/drill_props.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <string>

namespace coop::dev::roach_drill {
namespace {

namespace E   = ue_wrap::engine;
namespace PS  = harness::autotest::peer_signal;
namespace RV  = coop::rig_verdict;
namespace RS  = coop::roach_sync;
namespace DPR = coop::dev::drill_props;

constexpr int kStepSec = 120;             // a bound on the other peer's step or a copy's arrival: INVALID only
constexpr int kHostRoaches = 8;           // the roaches the host adds around its player
constexpr int kHostRoachesNeeded = 5;     // fewer than this added: the host's floor gave no room, INVALID
constexpr int kClientCap = 3;             // the take arm's roach cap on the client, below the host's count
constexpr uint32_t kSettledSnapshots = 2; // snapshots applied past the cap with no rebuild: the take arm's PASS
constexpr int kLookRoaches = 3;           // roaches a look roll must have passed over to be judged

std::string Arm() { return coop::config::ResolveEnum(coop::config_registry::rows::roach_drill); }
const char* Tag(const std::string& arm) {
    if (arm == "look") return "roach-look";
    return arm == "interval" ? "roach-interval" : "roach-take";
}

template <class Fn>
void OnGT(Fn&& fn) {
    if (ue_wrap::game_thread::RunAndWait([&fn](std::atomic<int>& d) { fn(); d.store(1); }) != 1)
        UE_LOGE("roach-drill: a game-thread task faulted -- what it was to read stays unread");
}

// Poll `pred` on the game thread every 100 ms for at most `seconds`; a bound passing is an INVALID verdict (named).
template <class Pred>
bool WaitGT(const char* what, int seconds, Pred pred) {
    return PS::WaitFor(what, seconds, [&] {
        bool ok = false;
        OnGT([&] { ok = pred(); });
        return ok;
    });
}

// HOST: its player stands and its world has settled, so what the drill adds is not taken back.
bool HostWorldUp() {
    return WaitGT("the host's world settled and the object index caught up", 360, [] {
        return coop::players::Registry::Get().Local() && coop::host_world_settle::Settled() &&
               ue_wrap::object_index::IsSeeded() && ue_wrap::object_index::Backlog() == 0;
    });
}

// CLIENT: its join is over and the host's puppet stands here.
bool ClientJoined() {
    return WaitGT("this client's join complete", 480, [] {
        coop::RemotePlayer* const host = coop::players::Registry::Get().Puppet(0);
        return harness::session_runtime::Session().connected() && coop::net_pump::HasAnnouncedWorldReady() &&
               coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle && host && host->valid();
    });
}

// ---- the host ----

void RunHost(const std::string& arm) {
    const char* const tag = Tag(arm);
    if (!HostWorldUp()) return;
    if (!PS::Await("client_ready", 480)) return;
    if (!WaitGT("the client's slot world-ready", kStepSec,
                [] { return harness::session_runtime::Session().IsSlotWorldReady(1); }))
        return;

    // Eight roaches on the floor round the host's player, by the game's own addRoach, all in one task so the host's next
    // snapshot carries them whole. The floor under each point is found first: addRoach's own trace needs one within 100 cm.
    int added = 0;
    OnGT([&] {
        void* const me = coop::players::Registry::Get().Local();
        ue_wrap::FVector at{};
        if (!me || !E::TryGetActorLocation(me, at)) return;
        for (int k = 0; k < kHostRoaches; ++k) {
            const float rad = static_cast<float>(k) * 0.7853982f;
            const float r = 600.f + 300.f * static_cast<float>(k % 3);
            const float x = at.X + std::cos(rad) * r, y = at.Y + std::sin(rad) * r;
            float floorZ = 0.f;
            if (!DPR::FloorAt(me, x, y, at.Z + 200.f, 800.f, 20.f, &floorZ)) continue;
            if (RS::DevAddRoach(x, y, floorZ + 30.f)) ++added;
        }
    });
    if (added < kHostRoachesNeeded) {
        RV::Say(tag, RV::Outcome::Invalid, "the host's addRoach added %d of %d roaches round its player (%d needed)", added,
                kHostRoaches, kHostRoachesNeeded);
        return;
    }
    UE_LOGI("roach-drill: HOST %d roach(es) added round its player", added);
    PS::Mark("roaches", std::to_string(added));

    std::string done;
    if (!PS::AwaitText("client_done", done, kStepSec) || done[0] != 'P') return;
    if (arm == "look")
        RV::Say(tag, RV::Outcome::Pass, "a client at food 0 held the burger mesh on every one of its roaches after a roll of the look");
    else if (arm == "interval")
        RV::Say(tag, RV::Outcome::Pass, "a client fed at the first roll and set to food 0 after it turned every roach to the burger mesh by the summoner's own tick interval, with no rebuild");
    else
        RV::Say(tag, RV::Outcome::Pass, "a client capped at %d roaches settled at them and applied %u more snapshots without a rebuild",
                kClientCap, kSettledSnapshots);
}

// ---- the client ----

void RunClientTake(const char* tag) {
    // The master's cap, once the lane has resolved the master and the property (the lane's own 1 Hz pass does).
    if (!WaitGT("this client's roach master resolved and its cap written", kStepSec,
                [] { return RS::DevSetMaxAmount(kClientCap); })) {
        PS::Mark("client_done", "I");
        return;
    }
    PS::Mark("client_ready");
    std::string added;
    if (!PS::AwaitText("roaches", added, kStepSec)) return;

    // At its cap: the client holds the cap's worth of the host's roaches. From there every snapshot applied must be an
    // ordinal drive (the counts agree), so a rebuild is the filter's failure, said at the rebuild; two snapshots applied past
    // it with none is the pass. The host's keepalive is the next snapshot, so neither waits on a clock but the bound.
    enum class End { Open, Looped, Settled } end = End::Open;
    bool armed = false;
    RS::DevReading base;
    RS::DevReading now;
    if (!WaitGT("the client at its roach cap and two more snapshots applied", kStepSec, [&] {
            now = RS::DevRead();
            if (!armed) {
                if (now.local == kClientCap && now.applied > 0) {
                    armed = true;
                    base = now;
                }
                return false;
            }
            if (now.rebuilds > base.rebuilds) end = End::Looped;
            else if (now.applied >= base.applied + kSettledSnapshots && now.local == kClientCap) end = End::Settled;
            return end != End::Open;
        }))
        return;
    if (end == End::Looped) {
        PS::Mark("client_done", "F");
        RV::Say(tag, RV::Outcome::Fail, "the client rebuilt its roaches again at its cap of %d (%u rebuild(s) after it was reached, host added %s)",
                kClientCap, now.rebuilds - base.rebuilds, added.c_str());
        return;
    }
    UE_LOGI("roach-drill: CLIENT settled at %d roach(es): %u snapshot(s) applied since, %u rebuild(s) in all", now.local,
            now.applied - base.applied, now.rebuilds);
    PS::Mark("client_done", "P");
}

void RunClientLook(const char* tag) {
    bool hungry = false;
    OnGT([&] {
        float food = 100.f;
        hungry = ue_wrap::vitals::Write(ue_wrap::vitals::Field::Food, 0.f) &&
                 ue_wrap::vitals::Read(ue_wrap::vitals::Field::Food, &food) && food <= 0.5f;
    });
    if (!hungry) {
        PS::Mark("client_done", "I");
        RV::Say(tag, RV::Outcome::Invalid, "this client's food could not be set to 0");
        return;
    }
    PS::Mark("client_ready");
    std::string added;
    if (!PS::AwaitText("roaches", added, kStepSec)) return;

    // Judged at the first roll that passed over the roaches: at food 0 every roach is rolled a burger, and the mesh on each
    // component is the engine's own record of it.
    RS::DevReading r;
    if (!WaitGT("a roll of the burger look over this client's roaches", kStepSec, [&] {
            r = RS::DevRead();
            return r.rollSaw >= kLookRoaches && r.tracked >= kLookRoaches;
        }))
        return;
    UE_LOGI("roach-drill: CLIENT a roll passed over %d roach(es); %d of %d tracked hold the burger mesh", r.rollSaw, r.burgers,
            r.tracked);
    if (r.burgers != r.tracked) {
        PS::Mark("client_done", "F");
        RV::Say(tag, RV::Outcome::Fail, "at food 0 a roll of the look passed over %d roaches and %d of %d tracked hold the burger mesh",
                r.rollSaw, r.burgers, r.tracked);
        return;
    }
    PS::Mark("client_done", "P");
}

// The look after the first roll, rolled by the summoner's own interval. The client is fed at the roll the first snapshot
// sets (weight 1: every roach keeps the roach mesh), then set to food 0; a roll that passes over the roaches again, with no
// rebuild to cause it, can only be the timer, and it must turn every one to the burger mesh. The interval is read off the
// summoner's class through its parents: a failed read is the FAIL, said at the read, since no later roll ever runs.
void RunClientInterval(const char* tag) {
    bool fed = false;
    OnGT([&] {
        float food = 0.f;
        fed = ue_wrap::vitals::Write(ue_wrap::vitals::Field::Food, 100.f) &&
              ue_wrap::vitals::Read(ue_wrap::vitals::Field::Food, &food) && food >= 99.5f;
    });
    if (!fed) {
        PS::Mark("client_done", "I");
        RV::Say(tag, RV::Outcome::Invalid, "this client's food could not be set to 100");
        return;
    }
    PS::Mark("client_ready");
    std::string added;
    if (!PS::AwaitText("roaches", added, kStepSec)) return;

    RS::DevReading r;
    if (!WaitGT("the first roll of the look over this client's roaches", kStepSec, [&] {
            r = RS::DevRead();
            return r.intervalFailed > 0 || (r.rollSaw >= kLookRoaches && r.tracked >= kLookRoaches);
        }))
        return;
    if (r.intervalFailed > 0) {
        PS::Mark("client_done", "F");
        RV::Say(tag, RV::Outcome::Fail, "the summoner's tick interval could not be read (%u failed read(s), interval %lld ms): the look is rolled once per rebuild and never by the timer",
                r.intervalFailed, r.intervalMs);
        return;
    }
    if (r.burgers != 0) {
        PS::Mark("client_done", "I");
        RV::Say(tag, RV::Outcome::Invalid, "%d of %d roaches already held the burger mesh at a fed roll", r.burgers, r.tracked);
        return;
    }
    const RS::DevReading base = r;
    bool hungry = false;
    OnGT([&] {
        float food = 100.f;
        hungry = ue_wrap::vitals::Write(ue_wrap::vitals::Field::Food, 0.f) &&
                 ue_wrap::vitals::Read(ue_wrap::vitals::Field::Food, &food) && food <= 0.5f;
    });
    if (!hungry) {
        PS::Mark("client_done", "I");
        RV::Say(tag, RV::Outcome::Invalid, "this client's food could not be set to 0 after the first roll");
        return;
    }
    bool rebuilt = false;
    if (!WaitGT("a timed roll of the look that turned this client's roaches to the burger mesh", kStepSec, [&] {
            r = RS::DevRead();
            rebuilt = r.rebuilds > base.rebuilds;
            return rebuilt || (r.tracked >= kLookRoaches && r.burgers == r.tracked);
        }))
        return;
    if (rebuilt) {
        PS::Mark("client_done", "I");
        RV::Say(tag, RV::Outcome::Invalid, "a rebuild of the roaches rolled the look: the timer was not what turned it");
        return;
    }
    UE_LOGI("roach-drill: CLIENT interval %lld ms: %d of %d tracked roaches hold the burger mesh, no rebuild since", r.intervalMs,
            r.burgers, r.tracked);
    PS::Mark("client_done", "P");
}

void RunClient(const std::string& arm) {
    if (!ClientJoined()) return;
    if (arm == "look") RunClientLook(Tag(arm));
    else if (arm == "interval") RunClientInterval(Tag(arm));
    else RunClientTake(Tag(arm));
}

}  // namespace

DWORD WINAPI Thread(LPVOID /*arg*/) {
    const std::string arm = Arm();
    if (!PS::Begin(Tag(arm))) return 0;
    if (harness::autotest::IsClientRole()) RunClient(arm);
    else RunHost(arm);
    return 0;
}

}  // namespace coop::dev::roach_drill
