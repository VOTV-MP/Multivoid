// coop/dev/roach_drill.cpp -- see coop/dev/roach_drill.h.

#include "coop/dev/roach_drill.h"

#include "harness/autotest.h"  // IsClientRole
#include "harness/autotest/peer_signal.h"
#include "harness/session_runtime.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/roach_consume.h"
#include "coop/creatures/roach_glide.h"
#include "coop/creatures/roach_sync.h"
#include "coop/dev/drill_props.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_echo_suppress.h"  // IsMirrorSpawn: a husk that came as the host's copy
#include "coop/session/host_world_settle.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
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
constexpr int kHostRoaches = 8;           // the roaches the host adds around its player (roach_drill_count on the glide arm)
constexpr int kClientCap = 3;             // the take arm's roach cap on the client, below the host's count
constexpr uint32_t kSettledSnapshots = 2; // snapshots applied past the cap with no rebuild: the take arm's PASS
constexpr int kLookRoaches = 3;           // roaches a look roll must have passed over to be judged
constexpr uint32_t kGlideSnapshots = 40;  // the glide arm watches the client's roaches over this many host snapshots
constexpr float kBigStepCm = 10.f;        // a frame's step of one roach past this is a jump
constexpr float kGlideMovedCm = 100.f;    // the client's roaches moved less than this in the watch: INVALID
constexpr float kJumpShare = 0.1f;        // more of the motion than this in jumps: FAIL
constexpr float kTurnOffDeg = 20.f;       // a roach turned this far past the host's own turns: FAIL

std::string Arm() { return coop::config::ResolveEnum(coop::config_registry::rows::roach_drill); }
// The roaches the host adds: roach_drill_count on the glide arm (a full infestation is 128), else kHostRoaches. Over the
// game's default cap both peers' caps are raised to it, so every one is taken.
int HostRoaches(const std::string& arm) {
    return arm == "glide" ? static_cast<int>(coop::config::ResolveInt(coop::config_registry::rows::roach_drill_count))
                          : kHostRoaches;
}
int RoachesNeeded(int want) { return want * 5 / 8; }  // fewer added: the host's floor gave no room, INVALID
const char* Tag(const std::string& arm) {
    if (arm == "look") return "roach-look";
    if (arm == "glide") return "roach-glide";
    if (arm == "stomp") return "roach-stomp";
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

// The dead roaches lying here, how many of them are copies of another peer's, and the longest-lived one's lifespan.
struct Husks {
    int count = 0;
    int copies = 0;
    float lifeS = 0.f;
};
float LifeSpanLeft(void* actor) {
    void* const fn = ue_wrap::reflection::FindDispatchFunctionCached(ue_wrap::reflection::ClassOf(actor), L"GetLifeSpan");
    ue_wrap::ParamFrame f(fn);
    return fn && f.valid() && ue_wrap::Call(actor, f) ? f.Get<float>(L"ReturnValue") : -1.f;
}
Husks ReadHusks() {
    Husks h;
    void* const cls = ue_wrap::object_index::ClassByName(L"prop_deadRoach_C");
    if (!cls) return h;
    ue_wrap::object_index::ForEachInstance(
        cls,
        [](void* ctx, void* o, int32_t) {
            if (!ue_wrap::reflection::IsLive(o)) return;
            Husks& to = *static_cast<Husks*>(ctx);
            ++to.count;
            if (coop::prop_echo_suppress::IsMirrorSpawn(o)) ++to.copies;
            to.lifeS = (std::max)(to.lifeS, LifeSpanLeft(o));
        },
        &h);
    return h;
}

// ---- the host ----

// The host's count before the client's step, its fall by one after it and the one husk its game left, with the 300 s the
// game gives one; the client judges its own side.
void RunHostStomp(const char* tag) {
    if (!PS::Await("client_holding", kStepSec)) return;
    int before = 0;
    Husks husks0, husks1;
    OnGT([&] { before = RS::DevRead().local; husks0 = ReadHusks(); });
    PS::Mark("host_counted");
    std::string stomped;
    if (!PS::AwaitText("stomped", stomped, kStepSec) || stomped != "yes") return;   // the client has said why
    int now = before;
    std::string done;
    if (!WaitGT("the host's count fallen after the client's step", kStepSec, [&] {
            now = RS::DevRead().local;
            husks1 = ReadHusks();
            return now != before || PS::Peek("client_done", done);
        }))
        return;
    if (now == before) return;   // the client is done first: its FAIL is said
    if (now != before - 1) {
        RV::Say(tag, RV::Outcome::Fail, "the host's roaches went from %d to %d at one step of the client's", before, now);
        return;
    }
    if (husks1.count != husks0.count + 1 || husks1.lifeS <= 0.f || husks1.lifeS > 300.f) {
        RV::Say(tag, RV::Outcome::Fail, "the roach the client crushed left %d husk(s) on the host, not 1 (the longest-lived ends in %.0f s)",
                husks1.count - husks0.count, husks1.lifeS);
        return;
    }
    PS::Mark("host_fell");
    if (!PS::AwaitText("client_done", done, kStepSec) || done[0] != 'P') return;
    RV::Say(tag, RV::Outcome::Pass, "a roach the client stepped on went from the host's %d by one ask, with no rebuild on the client, and the host's husk (%.0f s left) is the one there",
            before, husks1.lifeS);
}

void RunHost(const std::string& arm) {
    const char* const tag = Tag(arm);
    if (!HostWorldUp()) return;
    if (!PS::Await("client_ready", 480)) return;
    if (!WaitGT("the client's slot world-ready", kStepSec,
                [] { return harness::session_runtime::Session().IsSlotWorldReady(1); }))
        return;

    // The roaches on the floor round the host's player, by the game's own addRoach, all in one task so the host's next
    // snapshot carries them whole. The floor under each point is found first: addRoach's own trace needs one within 100 cm.
    // Eight are an eighth of a turn apart; more are spread on a golden-angle spiral.
    const int want = HostRoaches(arm);
    int added = 0;
    RS::DevReading sent0;
    OnGT([&] {
        void* const me = coop::players::Registry::Get().Local();
        ue_wrap::FVector at{};
        if (!me || !E::TryGetActorLocation(me, at)) return;
        if (want > kHostRoaches) RS::DevSetMaxAmount(want);
        sent0 = RS::DevRead();
        for (int k = 0; k < want; ++k) {
            const bool spiral = want > kHostRoaches;
            const float rad = static_cast<float>(k) * (spiral ? 2.3999632f : 0.7853982f);
            const float r = spiral ? 500.f + 1500.f * std::sqrt(static_cast<float>(k) / static_cast<float>(want))
                                   : 600.f + 300.f * static_cast<float>(k % 3);
            const float x = at.X + std::cos(rad) * r, y = at.Y + std::sin(rad) * r;
            float floorZ = 0.f;
            if (!DPR::FloorAt(me, x, y, at.Z + 200.f, 800.f, 20.f, &floorZ)) continue;
            if (RS::DevAddRoach(x, y, floorZ + 30.f)) ++added;
        }
    });
    if (added < RoachesNeeded(want)) {
        RV::Say(tag, RV::Outcome::Invalid, "the host's addRoach added %d of %d roaches round its player (%d needed)", added,
                want, RoachesNeeded(want));
        return;
    }
    const long long t0 = static_cast<long long>(GetTickCount64());
    UE_LOGI("roach-drill: HOST %d roach(es) added round its player", added);
    PS::Mark("roaches", std::to_string(added));
    if (arm == "stomp") {
        RunHostStomp(tag);
        return;
    }

    std::string done;
    if (!PS::AwaitText("client_done", done, kStepSec) || done[0] != 'P') return;
    // The lane's cost on the reliable channel over the watch, reported beside the verdict (not judged): pages and bytes
    // sent, failed sends, snapshots skipped behind a backlog, and the link's round trip at the end.
    RS::DevReading sent1;
    int rtt = -1;
    OnGT([&] { sent1 = RS::DevRead(); rtt = harness::session_runtime::Session().rttMsForSlot(1); });
    const long long ms = static_cast<long long>(GetTickCount64()) - t0;
    const uint32_t pages = sent1.pagesSent - sent0.pagesSent;
    UE_LOGI("roach-drill: HOST cost: %d roach(es), %u page(s) %llu bytes in %lld ms (%.0f B/s), %u failed, %u skipped behind "
            "a backlog, rtt %d ms", added, pages, static_cast<unsigned long long>(pages) * sizeof(coop::net::RoachStatePayload),
            ms, ms > 0 ? pages * sizeof(coop::net::RoachStatePayload) * 1000.0 / static_cast<double>(ms) : 0.0,
            sent1.sendFailed - sent0.sendFailed, sent1.skipped - sent0.skipped, rtt);
    if (arm == "glide")
        RV::Say(tag, RV::Outcome::Pass, "a client's roaches walked between the host's snapshots: %s", done.c_str() + 1);
    else if (arm == "look")
        RV::Say(tag, RV::Outcome::Pass, "a client at food 0 held the burger mesh on every one of its roaches after a roll of the look");
    else if (arm == "interval")
        RV::Say(tag, RV::Outcome::Pass, "a client fed at the first roll and set to food 0 after it turned every roach to the burger mesh by the summoner's own tick interval, with no rebuild");
    else
        RV::Say(tag, RV::Outcome::Pass, "a client capped at %d roaches settled at them and applied %u more snapshots without a rebuild",
                kClientCap, kSettledSnapshots);
}

// ---- the client ----

void RunClientTake(const char* tag) {
    // The master's cap, once the lane's class_ready group is ready and the master has been placed.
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

// The host's roaches walk while the client watches its copies over kGlideSnapshots of the host's snapshots: every frame's
// step of each, by the glide or by a snapshot set straight on it. A walk drawn frame by frame makes steps of a few centimetres; a copy set at each
// snapshot moves in jumps. The share of the motion made in steps over kBigStepCm is judged at the end. Each poll also reads
// every copy's rotation against the host's: a roach turned past the host's turns, or a rebuild of the population, is the
// FAIL, said at the poll that finds it.
void RunClientGlide(const char* tag) {
    const int want = HostRoaches("glide");
    if (want > kHostRoaches && !WaitGT("this client's roach master resolved and its cap raised", kStepSec,
                                       [want] { return RS::DevSetMaxAmount(want); })) {
        PS::Mark("client_done", "I");
        return;
    }
    PS::Mark("client_ready");
    std::string added;
    if (!PS::AwaitText("roaches", added, kStepSec)) return;
    RS::DevReading r;
    if (!WaitGT("this client holding the host's roaches through two snapshots", kStepSec, [&] {
            r = RS::DevRead();
            return r.tracked >= kLookRoaches && r.applied >= 2;
        }))
        return;
    const uint32_t applied0 = r.applied;
    const uint32_t rebuilds0 = r.rebuilds;
    OnGT([] { coop::roach_glide::DevBegin(kBigStepCm); });
    coop::roach_glide::DevSteps st;
    if (!WaitGT("the host's next snapshots on this client", kStepSec, [&] {
            r = RS::DevRead();
            coop::roach_glide::DevSampleTurns(kTurnOffDeg);
            st = coop::roach_glide::DevRead();
            return r.rebuilds > rebuilds0 || st.turnsOff > 0 || r.applied >= applied0 + kGlideSnapshots;
        }))
        return;
    if (r.rebuilds > rebuilds0) {
        PS::Mark("client_done", "F");
        RV::Say(tag, RV::Outcome::Fail, "the client rebuilt its roaches %u time(s) during the watch and holds %d",
                r.rebuilds - rebuilds0, r.local);
        return;
    }
    if (st.turnsOff > 0) {
        PS::Mark("client_done", "F");
        RV::Say(tag, RV::Outcome::Fail, "%u of %u read(s) found a client roach turned past the host's turns, the worst by %.0f deg",
                st.turnsOff, st.turnsSampled, st.worstTurnDeg);
        return;
    }
    if (st.turnsSampled == 0) {
        PS::Mark("client_done", "I");
        RV::Say(tag, RV::Outcome::Invalid, "no client roach's rotation was read through three snapshots");
        return;
    }
    const float share = st.movedCm > 0.f ? st.bigMovedCm / st.movedCm : 0.f;
    char said[200];
    std::snprintf(said, sizeof(said), "%u steps moved %d roach(es) %.0f cm over %u snapshots; %u step(s) over %.0f cm made %.0f cm (%.0f%%)",
                  st.steps, r.tracked, st.movedCm, kGlideSnapshots, st.bigSteps, kBigStepCm, st.bigMovedCm, share * 100.f);
    UE_LOGI("roach-drill: CLIENT glide: %s", said);
    if (st.movedCm < kGlideMovedCm) {
        PS::Mark("client_done", "I");
        RV::Say(tag, RV::Outcome::Invalid, "the host's roaches barely walked: %s", said);
        return;
    }
    if (share > kJumpShare) {
        PS::Mark("client_done", "F");
        RV::Say(tag, RV::Outcome::Fail, "the client's roaches jumped: %s", said);
        return;
    }
    PS::Mark("client_done", std::string("P") + said);
}

// The client steps on one of its roaches as its footstep does (the master's steppedOn), so the game's own deleteRoach
// removes it. Exactly one ask must leave at the step, the host's count must fall by one, and the client's population must
// not be rebuilt up to a snapshot after that. A refused ask shows as the rebuild that brings the roach back. The one husk
// there in the end is the host's.
void RunClientStomp(const char* tag) {
    PS::Mark("client_ready");
    std::string added;
    if (!PS::AwaitText("roaches", added, kStepSec)) return;
    // Two snapshots past the host's add: a world with roaches of its own fills this client before the added ones come.
    RS::DevReading r;
    uint32_t applied0 = 0;
    OnGT([&] { applied0 = RS::DevRead().applied; });
    if (!WaitGT("this client holding the host's roaches through two snapshots", kStepSec, [&] {
            r = RS::DevRead();
            return r.tracked >= kLookRoaches && r.applied >= applied0 + 2;
        }))
        return;
    PS::Mark("client_holding");
    if (!PS::Await("host_counted", kStepSec)) return;
    RS::DevReading base, after;
    uint32_t asked0 = 0, asked1 = 0;
    bool stepped = false;
    Husks husks0, husks;
    OnGT([&] {
        base = RS::DevRead();
        asked0 = coop::roach_consume::DevAsksSent();
        husks0 = ReadHusks();
        stepped = coop::roach_consume::DevStomp(coop::players::Registry::Get().Local());
        asked1 = coop::roach_consume::DevAsksSent();
        after = RS::DevRead();
    });
    if (!stepped || after.local != base.local - 1) {
        PS::Mark("client_done", "I");
        PS::Mark("stomped", "no");
        RV::Say(tag, RV::Outcome::Invalid, "this client's step on a roach removed none (%d before, %d after)", base.local,
                after.local);
        return;
    }
    if (asked1 - asked0 != 1) {
        PS::Mark("client_done", "F");
        PS::Mark("stomped", "no");
        RV::Say(tag, RV::Outcome::Fail, "the client's step removed a roach and %u RoachConsumed were sent, not 1", asked1 - asked0);
        return;
    }
    PS::Mark("stomped", "yes");
    std::string fell;
    bool seen = false;
    uint32_t appliedAtFall = 0, asked2 = 0;
    if (!WaitGT("the host's count fallen by one, and a snapshot after it applied here", kStepSec, [&] {
            r = RS::DevRead();
            asked2 = coop::roach_consume::DevAsksSent();
            if (!seen && PS::Peek("host_fell", fell)) {
                seen = true;
                appliedAtFall = r.applied;
            }
            return r.rebuilds > base.rebuilds || asked2 - asked0 != 1 || (seen && r.applied >= appliedAtFall + 2);
        }))
        return;
    if (r.rebuilds > base.rebuilds || asked2 - asked0 != 1) {
        PS::Mark("client_done", "F");
        RV::Say(tag, RV::Outcome::Fail, "after its step the client rebuilt its roaches %u time(s) and had sent %u RoachConsumed (the host's count %s)",
                r.rebuilds - base.rebuilds, asked2 - asked0, seen ? "had fallen" : "had not fallen");
        return;
    }
    // Judged once the host's husk is here as a copy; one of this client's own is born at its step, long before.
    if (!WaitGT("the host's husk of the crushed roach on this client as a copy", kStepSec, [&] {
            husks = ReadHusks();
            return husks.copies > husks0.copies;
        }))
        return;
    if (husks.count != husks0.count + 1) {
        PS::Mark("client_done", "F");
        RV::Say(tag, RV::Outcome::Fail, "the roach the client crushed left %d husks there, not the host's alone",
                husks.count - husks0.count);
        return;
    }
    PS::Mark("client_done", "P");
}

void RunClient(const std::string& arm) {
    if (!ClientJoined()) return;
    if (arm == "glide") RunClientGlide(Tag(arm));
    else if (arm == "look") RunClientLook(Tag(arm));
    else if (arm == "interval") RunClientInterval(Tag(arm));
    else if (arm == "stomp") RunClientStomp(Tag(arm));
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
