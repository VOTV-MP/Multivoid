// coop/dev/atv_seat_drill_script.cpp -- the order the ATV seat drill runs in, for each of its peers; see coop/dev/atv_seat_drill.h.
// Two peers, the host (H) and one client (C1):
//   1 C1 boards seat 1; the view drive    2 C1 leaves by the key and boards seats 2 and 3    3 the judge on a test ATV
//   4 H leaves the driver's seat    5 a ragdoll, the mod's teleport, a refused /tp, the game's own teleport    6 H's kerfur beside C1
//   7 C1 dies    8 the roles turn: C1 drives, H boards    9 C1 leaves the driver's seat, H drives again and destroys the ATV C1 rides
// The short run `kerfur`, two peers: C1 boards seat 3 past a kerfur H stands between them, three times.
// Three peers (`trio`), C1 driving and C2 riding:
//   t0 C1 takes the driver's seat    t1 C2 boards seat 1    t2 C1 drives while H re-sends its blocks    t3 C2 leaves
//   t4 H boards seat 1    t5 C2 quits and joins again, and finds H seated
// A peer that is not the actor of a step waits for the host's `go`, then decides with the others (atv_seat_drill_steps.cpp).

#include "atv_seat_drill_detail.h"

#include "atv_gate_drill_detail.h"   // co-located private header of the gate drill: CopyResolves
#include "atv_seat_drill_view.h"
#include "atv_seat_picture.h"

#include "coop/config/config.h"
#include "coop/dev/atv_seat_arm.h"
#include "coop/interactables/atv_sync.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/net_pump.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace coop::dev::atv_seat_drill::detail {
namespace {

constexpr uint8_t F = kFree;
constexpr int kKerfurTries = 3;        // step 6's boardings beside the kerfur
constexpr int kResentBlocks = 20;      // t2's blocks of the driving client, re-sent by the host
// Step 1: the eye's step at rest (p99), and at speed over the driver's own (p95), at most. At speed a window holds some 70 frames, so a
// p99 there is its one worst frame; over sixteen drives the riders' p95 lay up to 1.9 cm above their drivers'.
constexpr float kEyeSlackCm = 3.f;

// This process is the life the rig restarted (mp.py --rejoin-env).
bool RejoinedLife() {
    static const bool rejoined = coop::config::ReadEnv("VOTVCOOP_ATV_SEAT_REJOIN") == "1";
    return rejoined;
}

bool WorldUp() {
    return PollFn("the announced world", kJoinS, [] {
               bool ready = false;
               OnGt([&] { ready = coop::net_pump::HasAnnouncedWorldReady(); });
               return ready ? 1 : 0;
           }) &&
           PollFn("the host's puppet", 60, [] {
               bool up = false;
               OnGt([&] {
                   coop::RemotePlayer* p = coop::players::Registry::Get().Puppet(0);
                   up = p && p->valid();
               });
               return up ? 1 : 0;
           });
}

std::string RoleMark(Role r, const char* what) { return std::string(RoleName(r)) + "_" + what; }

// The key and the copy of the host's ATV on a client.
bool TakeKey() {
    std::string t;
    if (!AwaitMark("atv-key", t, kSignalS)) return false;
    g_key.assign(t.begin(), t.end());
    if (!coop::dev::atv_gate_drill::detail::CopyResolves(g_key)) {
        Invalid("this client's copy of the host's ATV is not indexed");
        return false;
    }
    return true;
}

// The host's decision on the answer to `who`'s request for the ATV: a grant of seat `grant`, else FAIL.
bool JudgeAnswer(uint32_t& cursor, Role who, uint8_t grant, const std::string& step, const char* red) {
    const int32_t tag = Tag();
    DE::Rec r;
    return PollFn("the host's answer to the request", kSignalS + kWalkS, [&]() -> int {
        if (!NextRec(DE::kSeatAnswered, cursor, [&](const DE::Rec& x) { return x.i0 == who && x.i3 == tag; }, r)) return 0;
        if (r.i1 == 0 && r.i2 == grant) return 1;
        std::string text = std::string("the host answered ") + RoleName(who) + "'s request ";
        text += r.i1 == 0 ? "with a grant of " : "with reason " + std::to_string(r.i1) + " for ";
        text += r.i2 == 0 ? std::string("no passenger seat (a driver's request)") : "seat " + std::to_string(r.i2);
        Fail(step, red, text + ", expected a grant of seat " + std::to_string(grant));
        return -1;
    });
}

// The host's answer to `who`'s leave of seat `seat`.
bool AwaitLeaveAnswer(uint32_t& cursor, Role who, uint8_t seat) {
    const int32_t tag = Tag();
    DE::Rec r;
    return PollFn("the host's answer to the leave", kEventS, [&] {
        return NextRec(DE::kSeatAnswered, cursor, [&](const DE::Rec& x) { return x.i0 == who && x.i3 == tag && x.i2 == seat; }, r) ? 1 : 0;
    });
}

// The host's table names `who` as the driver; kFree: nobody.
bool AwaitDriver(uint8_t who) {
    return PollFn("the host's table to name the driver", kEventS, [who] {
        bool is = false;
        OnGt([&] {
            coop::atv_sync::TableView table;
            is = coop::atv_sync::ReadTable(g_key, table) && table.occupantSlot == who;
        });
        return is ? 1 : 0;
    });
}

// Ends a step on this peer: for the host, the others' ok marks (a step the host acts in has no other wait).
bool EndStep(const std::string& id) {
    if (MyRole() == kHost) return AwaitOks(id);
    return true;
}

// A boarding: `who` presses the use key asking seat `ask`, the host's judge grants `grant`; every peer then decides `expect`. The host
// holds the ATV braked at rest with itself in the driver's seat before it opens the step.
bool BoardStep(const std::string& id, const std::string& step, Role who, uint8_t ask, uint8_t grant, const Rows& expect,
               const char* answerRed, const char* settleRed) {
    const Role me = MyRole();
    if (me == kHost) {
        if (!Park()) return false;
        uint32_t answers = DE::Count(DE::kSeatAnswered);
        Go(id);
        std::string t;
        if (!JudgeAnswer(answers, who, grant, step, answerRed) || !AwaitAct(id, t)) return false;
        Done(id);
    } else if (!AwaitGo(id)) {
        return false;
    } else if (me == who) {
        if (!Board(step, ask)) return false;
        ActDone(id, "seated");
    }
    return Settle(id, step, expect, settleRed) && EndStep(id);
}

// A leave: `who` gives up seat `seat` by `how`; the host waits for the answer to the leave when one was sent, then every peer decides.
bool LeaveStep(const std::string& id, const std::string& step, Role who, Leave how, uint8_t seat, const Rows& expect, const char* red) {
    const Role me = MyRole();
    if (me == kHost) {
        if (!Park()) return false;
        uint32_t answers = DE::Count(DE::kSeatAnswered);
        Go(id);
        std::string t;
        if (!AwaitAct(id, t)) return false;
        // A leave that was sent is answered; one that was never sent (the red's case) has no answer to wait for.
        if (t != "leave_sent=0" && !AwaitLeaveAnswer(answers, who, seat)) return false;
        Done(id);
    } else if (!AwaitGo(id)) {
        return false;
    } else if (me == who) {
        int sent = 0;
        if (!LeaveBy(how, sent)) return false;
        ActDone(id, "leave_sent=" + std::to_string(sent));
    }
    return Settle(id, step, expect, red) && EndStep(id);
}

// A step the host acts in alone; every peer decides `expect` after it.
bool HostActStep(const std::string& id, const std::string& step, bool (*act)(), const Rows& expect, const char* red) {
    if (MyRole() == kHost) {
        if (!act()) return false;
        Done(id);
    }
    return Settle(id, step, expect, red) && EndStep(id);
}

// ---- the view ----

// The rider's verdict: the seat held, the eye still at rest, and at speed no rougher than the driver's (`driverP95`), who sits in
// the game's own seat: the ground shakes both. A FAIL names the numbers.
bool JudgeView(const std::string& step, const view::Report& r, float driverP95) {
    char numbers[260];
    std::snprintf(numbers, sizeof(numbers), "seatOff max=%.1f cm (at most %.0f), eyeStep p99 rest=%.2f cm (at most %.0f), run p95=%.2f (at most the driver's %.2f+%.0f), %d run frames",
                  static_cast<double>(r.seatOffMax), static_cast<double>(kRigidCm), static_cast<double>(r.rest.eyeStep.p99),
                  static_cast<double>(kEyeSlackCm), static_cast<double>(r.run.eyeStep.p95), static_cast<double>(driverP95),
                  static_cast<double>(kEyeSlackCm), r.run.frames);
    const bool offSeat = r.seatOffMax > kRigidCm;
    if (!offSeat && (r.full || r.run.frames < view::kMinRunFrames || !(driverP95 > 0.f))) {
        Invalid(std::string("the view drive holds too little to judge: ") + numbers + (r.full ? ", the sample store full" : ""));
        return false;
    }
    // The rest window is judged first: a parked ATV that shakes its rider would otherwise excuse any drive.
    if (offSeat || r.rest.eyeStep.p99 > kEyeSlackCm || r.run.eyeStep.p95 > driverP95 + kEyeSlackCm) {
        Fail(step, "view_lag", std::string("the rider's view: ") + numbers);
        return false;
    }
    StepPass(step, std::string("the rider's view held: ") + numbers);
    return true;
}

// The recorder is disarmed on every way out of a view drive.
struct Recording {
    ~Recording() { view::Stop(); }
};

// A drive with the view recorded on the peer that rides seat `seat` and on the one that drives: each takes its rest window, the driver
// drives once the rider has its own, and both say their windows. With `judged` the rider's windows decide the step, a rider off its
// seat at once.
bool ViewDrive(const std::string& id, const std::string& step, Role rider, int seat, bool judged, const std::function<bool()>& drive) {
    const Role me = MyRole();
    const bool riding = me == rider;
    if (me == kHost) {
        if (!riding && !Park()) return false;
        Go(id);
    } else if (!AwaitGo(id)) {
        return false;
    }
    const Recording recording;
    const bool lag = riding && judged && coop::dev::atv_seat_arm::Is("view_lag");
    if (!view::Start(g_key, riding ? seat : 0, lag)) {
        Invalid("the view recorder was not taken on the frame tick");
        return false;
    }
    if (!PollFn("the view's rest window", kRestS, [] { return view::Seconds() >= view::kRestWindowS ? 1 : 0; })) return false;
    std::string t;
    if (riding) {
        PS::Mark(Mk(id, "rest").c_str());
        if (!PollFn("the view drive to end", kSignalS + kWalkS, [&] {
                return (judged && view::WorstSeatOffCm() > kRigidCm) || PS::Peek(Mk(id, "driven").c_str(), t) ? 1 : 0;
            }))
            return false;
    } else {
        if (!AwaitMark(Mk(id, "rest"), t, kSignalS) || !drive()) return false;
    }
    view::Stop();
    const view::Report report = view::Reduce(g_topCmPerS);
    // Too few run frames give no measure to hold the rider to: a zero, which the judge refuses.
    if (!riding) PS::Mark(Mk(id, "driven").c_str(), std::to_string(report.run.frames < view::kMinRunFrames ? 0.f : report.run.eyeStep.p95));
    view::Say(RoleName(me), riding ? seat : 0, report);
    if (riding && judged && !JudgeView(step, report, static_cast<float>(std::atof(t.c_str())))) return false;
    SayOk(id);
    return EndStep(id);
}

// ---- the two-peer steps ----

// Step 1's view drive: the host drives one straight with the rider recorded, then the ATV goes back to where it started.
bool S1View() {
    ue_wrap::FVector start{};
    ue_wrap::FRotator rot{};
    float speed = -1.f;
    if (MyRole() == kHost) OnGt([&] { ReadRoot(start, rot, speed); });
    if (!ViewDrive("s1v", "1", kC1, 1, true, &DriveStraight)) return false;
    return MyRole() != kHost || ReturnTo(start, rot);
}

bool S2() {
    return LeaveStep("s2a", "2", kC1, Leave::Key, 1, MakeRows(F, F, F), "unsit_row_off") &&
           BoardStep("s2b", "2", kC1, 2, 2, MakeRows(F, kC1, F), "", "") &&
           LeaveStep("s2c", "2", kC1, Leave::Key, 2, MakeRows(F, F, F), "unsit_row_off") &&
           BoardStep("s2d", "2", kC1, 3, 3, MakeRows(F, F, kC1), "", "");
}

// Step 3: the client stands (a rider is refused as seated already, before the rows are counted), then the host judges its sit on a
// test ATV in-process.
bool S3() {
    if (!LeaveStep("s3l", "3", kC1, Leave::Key, 3, MakeRows(F, F, F), "")) return false;
    std::string t;
    if (MyRole() == kHost) {
        if (!HostJudgeRows()) return false;
        Done("s3j");
    } else if (!AwaitMark(Mk("s3j", "done"), t, kSignalS + kWalkS)) {
        return false;
    }
    SayOk("s3j");
    return EndStep("s3j");
}

// Step 4: the client boards, the host leaves the driver's seat and the row must stay; the host then sits again.
bool S4() {
    if (!BoardStep("s4b", "4", kC1, 1, 1, MakeRows(kC1, F, F), "", "")) return false;
    if (!HostActStep("s4", "4", &HostLeaveSeat, MakeRows(kC1, F, F), "driver_leave_clears")) return false;
    return MyRole() != kHost || HostSitAgain();
}

// Step 5's end: the game's own teleport call moves the seated client, measured only, and the client stands down.
bool S5Raw() {
    const Role me = MyRole();
    const std::string id = "s5g";
    if (me == kHost) {
        if (!Park()) return false;
        uint32_t answers = DE::Count(DE::kSeatAnswered);
        Go(id);
        std::string t;
        if (!AwaitAct(id, t) || !AwaitLeaveAnswer(answers, kC1, 1)) return false;
        Done(id);
    } else if (!AwaitGo(id)) {
        return false;
    } else {
        if (!RawTeleport()) return false;
        StandDown();
        if (!PollFn("the client standing", kEventS, [] { return Standing() ? 1 : 0; })) return false;
        ActDone(id, "stood");
    }
    return Settle(id, "5", MakeRows(F, F, F), "") && EndStep(id);
}

// Step 5: a ragdoll and the mod's teleport give the seat up; the /tp order on a seated client is refused.
bool S5() {
    const Rows held = MakeRows(kC1, F, F), none = MakeRows(F, F, F);
    if (!LeaveStep("s5r", "5", kC1, Leave::Ragdoll, 1, none, "") || !BoardStep("s5b", "5", kC1, 1, 1, held, "", "") ||
        !LeaveStep("s5t", "5", kC1, Leave::Teleport, 1, none, "") || !BoardStep("s5c", "5", kC1, 1, 1, held, "", ""))
        return false;
    if (MyRole() == kHost) {
        if (!Park() || !HostRefusesTp()) return false;
        Done("s5p");
    }
    return Settle("s5p", "5", held, "") && EndStep("s5p") && S5Raw();
}

// Step 6: the client boards seat 3 beside the host's riding kerfur, three times; every one must seat.
bool S6() {
    if (MyRole() == kHost && !HostKerfurRides()) return false;
    for (int i = 1; i <= kKerfurTries; ++i) {
        const std::string n = std::to_string(i);
        if (!BoardStep("s6b" + n, "6", kC1, 3, 3, MakeRows(F, F, kC1), "", "") ||
            !LeaveStep("s6l" + n, "6", kC1, Leave::Key, 3, MakeRows(F, F, F), ""))
            return false;
    }
    return true;
}

// Step 7: the client dies in seat 1 and the row goes; it revives before the next step.
bool S7() {
    if (!BoardStep("s7b", "7", kC1, 1, 1, MakeRows(kC1, F, F), "", "") ||
        !LeaveStep("s7", "7", kC1, Leave::Death, 1, MakeRows(F, F, F), "death_off"))
        return false;
    std::string t;
    if (MyRole() == kHost) return AwaitAct("s7v", t);
    if (!AwaitRevived()) return false;
    ActDone("s7v", "revived");
    return true;
}

// Step 8: the client takes the driver's seat, the host boards seat 1 by its own use key, and the client drives the host.
bool S8() {
    const Role me = MyRole();
    std::string t, why;
    uint32_t cursor = 0;
    if (me == kHost) {
        if (!Park() || !HostLeaveSeat()) return false;
        Go("s8t");
        if (!AwaitAct("s8t", t) || !AwaitDriver(kC1) || !Board("8", 1)) return false;
        Done("s8b");
    } else {
        if (!AwaitGo("s8t")) return false;
        if (!AD::WalkToAtv(g_key, why)) {
            Invalid(why);
            return false;
        }
        if (!SitDriver()) {
            Invalid("the client's seat verb did not seat it as the driver");
            return false;
        }
        if (!Park()) return false;
        cursor = DE::Count(DE::kPassengerRows);
        ActDone("s8t", "seated");
    }
    const Since boarded{cursor, true, MakeRows(F, F, F)};
    if (!Settle("s8b", "8", MakeRows(kHost, F, F), "", me == kHost ? nullptr : &boarded) || !EndStep("s8b")) return false;
    return ViewDrive("s8v", "8", kHost, 1, false, [] { return DriveTo(g_topCmPerS * kTopFraction); });
}

// The host gets off its passenger seat by the game's key and takes the driver's.
bool HostRiderToDriver() {
    int sent = 0;
    return LeaveBy(Leave::Key, sent) && HostSitAgain();
}

// Step 9: the client leaves the driver's seat and the host stays in its own. The two then change places, and the host destroys the
// ATV from beside it with the client in seat 1: both peers decide at the record of the entry's end that no seat of it remains. The
// rider is the client since the game itself puts off a player whose own ATV is destroyed under it.
bool S9() {
    const Role me = MyRole();
    std::string t, why;
    if (me == kHost) {
        Go("s9l");
        if (!AwaitAct("s9l", t) || !AwaitDriver(kFree)) return false;
        Done("s9l");
    } else {
        if (!AwaitGo("s9l")) return false;
        if (!AD::Leave(g_key, why)) {
            Invalid(why);
            return false;
        }
        ActDone("s9l", "left");
    }
    if (!Settle("s9l", "9", MakeRows(kHost, F, F), "") || !EndStep("s9l") ||
        !HostActStep("s9h", "9", HostRiderToDriver, MakeRows(F, F, F), "") ||
        !BoardStep("s9b", "9", kC1, 1, 1, MakeRows(kC1, F, F), "", "") ||
        !HostActStep("s9o", "9", HostLeaveSeat, MakeRows(kC1, F, F), ""))
        return false;

    uint32_t cursor = DE::Count(DE::kRetired);
    if (me == kHost) {
        if (!AwaitAct("s9", t)) return false;
        Go("s9");
        if (!HostDestroys()) return false;
    } else {
        ActDone("s9", "armed");
        if (!AwaitGo("s9")) return false;
    }
    const int32_t tag = Tag();
    DE::Rec r;
    if (!PollFn("the ATV's retire record", kEventS, [&] {
            return NextRec(DE::kRetired, cursor, [tag](const DE::Rec& x) { return x.i0 == tag; }, r) ? 1 : 0;
        }))
        return false;
    if (!CheckRetired(why)) {
        Fail("9", "retire_off", why);
        return false;
    }
    StepPass("9", "the ATV's end left no seat");
    SayOk("s9");
    return EndStep("s9");
}

bool Steps() {
    return BoardStep("s1", "1", kC1, 1, 1, MakeRows(kC1, F, F), "board_off", "rows_wire_off") && S1View() && S2() && S3() && S4() &&
           S5() && S6() && S7() && S8() && S9();
}

// The run `kerfur`: the rider at rest beside the ATV, a kerfur stood between it and the seat, then a boarding that must seat.
bool KerfurSteps() {
    for (int i = 1; i <= kKerfurTries; ++i) {
        const std::string n = std::to_string(i), id = "k" + n;
        std::string t;
        if (MyRole() == kHost) {
            Go(id + "s");
            if (!AwaitAct(id + "s", t) || !HostStandsKerfur(3)) return false;
            Go(id + "k");
        } else {
            if (!AwaitGo(id + "s") || !Stage()) return false;
            ActDone(id + "s", "staged");
            if (!AwaitGo(id + "k") || !KerfurInTheWay(3)) return false;
        }
        if (!BoardStep(id + "b", "k", kC1, 3, 3, MakeRows(F, F, kC1), "", "") ||
            !LeaveStep(id + "l", "k", kC1, Leave::Key, 3, MakeRows(F, F, F), ""))
            return false;
    }
    return true;
}

bool KerfurRun() { return coop::dev::atv_seat_arm::Is("kerfur") || coop::dev::atv_seat_arm::Is("kerfur_kept"); }

// ---- the three-peer steps ----

// The second client reads every block it applies from `cursor`: once one has named it in seat 1, every later one must. `blocks`
// counts those that did. False when a block let its row go, the FAIL said.
bool KeepsRow(const std::string& step, uint32_t& cursor, bool& held, int& blocks) {
    const int32_t tag = Tag();
    DE::Rec r;
    while (NextRec(DE::kPassengerRows, cursor, [tag](const DE::Rec& x) { return x.i0 == tag; }, r)) {
        const Rows rows = RowsOfRecord(r.i1);
        if (rows.seat[0] == kC2) {
            held = true;
            ++blocks;
        } else if (held) {
            Fail(step, "resend_rows_off", "a block after the grant let this rider's row go: the rows are " + RowsText(rows));
            return false;
        }
    }
    return true;
}

bool Sitting() {
    bool on = false;
    OnGt([&] { on = LocalSeated(); });
    return on && AtASeat();
}

// The host's picture of the driver and the rider, for a person to look at and only when the rig asks for it. The rig's watcher
// marks it taken, so the ATV stays parked under the camera until then; a picture never decides the run.
bool TwoOnOneAtv() {
    if (coop::config::ReadEnv("VOTVCOOP_ATV_SEAT_PICTURE") != "1") return true;
    ue_wrap::FVector aim{};
    bool read = false;
    OnGt([&] {
        coop::RemotePlayer* const rider = coop::players::Registry::Get().Puppet(kC2);
        read = rider && rider->valid() && ue_wrap::engine::TryGetActorLocation(rider->GetActor(), aim);
    });
    if (!read) {
        UE_LOGI("atv-seat: no picture: the rider's body does not read");
        return true;
    }
    // This window alone is made large for it: three large ones beside a build ran the machine out of memory.
    OnGt([] { ue_wrap::engine::ExecuteConsoleCommand(L"r.SetRes 1920x1080w"); });
    atv_seat_picture::Take({g_key, "atv-two-seated", true, nullptr, &Aborted}, aim);
    std::string t;
    PS::WaitFor("the picture", kRestS, [&] { return Aborted() || PS::Peek("picture_taken", t); }, false);
    OnGt([] { ue_wrap::engine::ExecuteConsoleCommand(L"r.SetRes 640x360w"); });
    return !Aborted();
}

bool TrioSteps() {
    const Role me = MyRole();
    std::string t, why;
    uint32_t boardedFrom = 0, leftFrom = 0;   // the driving client's cursors, taken before the row changes they wait for
    uint32_t kept = 0;                        // the second client's cursor over every block it applies
    bool held = false;
    int blocks = 0;

    // t0: the first client takes the driver's seat and holds the ATV braked at rest.
    if (me == kHost) {
        Go("t0");
        if (!AwaitAct("t0", t) || !AwaitDriver(kC1)) return false;
    } else if (me == kC1) {
        if (!AwaitGo("t0")) return false;
        if (!AD::WalkToAtv(g_key, why)) {
            Invalid(why);
            return false;
        }
        if (!SitDriver()) {
            Invalid("the client's seat verb did not seat it as the driver");
            return false;
        }
        if (!Park()) return false;
        boardedFrom = DE::Count(DE::kPassengerRows);
        ActDone("t0", "seated");
    }

    // t1: the second client boards seat 1.
    if (me == kHost) {
        uint32_t answers = DE::Count(DE::kSeatAnswered);
        Go("t1");
        if (!JudgeAnswer(answers, kC2, 1, "t1", "") || !AwaitAct("t1", t)) return false;
        Done("t1");
    } else if (me == kC2) {
        if (!AwaitGo("t1")) return false;
        kept = DE::Count(DE::kPassengerRows);
        uint32_t leaves = DE::Count(DE::kPassengerLeft);
        if (!PressSeat("t1", 1)) return false;
        const int32_t tag = Tag();
        if (!PollFn("the rider seated with its row", kEventS, [&]() -> int {
                if (!KeepsRow("t1", kept, held, blocks)) return -1;
                DE::Rec r;
                if (NextRec(DE::kPassengerLeft, leaves, [tag](const DE::Rec& x) { return x.i1 == tag; }, r)) {
                    Fail("t1", "", "the host accepted the seat and the game's sit did not take");
                    return -1;
                }
                return held && Sitting() ? 1 : 0;
            }))
            return false;
        ActDone("t1", "seated");
    }
    const Since boarded{boardedFrom, true, MakeRows(F, F, F)};
    if (!Settle("t1", "t1", MakeRows(kC2, F, F), "resend_rows_off", me == kC1 ? &boarded : nullptr) || !EndStep("t1")) return false;

    if (me == kHost && !TwoOnOneAtv()) return false;

    // t2: the first client drives a straight; the host re-sends its blocks and the second client keeps its row through them.
    if (me == kHost) {
        uint32_t sent = DE::Count(DE::kStampBuilt);
        const int32_t tag = Tag();
        int resent = 0;
        Go("t2");
        if (!PollFn("the drive ended and the driver's blocks re-sent", kSignalS + kWalkS, [&] {
                DE::Rec r;
                while (NextRec(DE::kStampBuilt, sent, [tag](const DE::Rec& x) { return x.i0 == tag && x.i2 == 1; }, r)) ++resent;
                return resent >= kResentBlocks && PS::Peek(Mk("t2", "act").c_str(), t) ? 1 : 0;
            }))
            return false;
        StepPass("t2", std::to_string(resent) + " blocks of the driving client re-sent");
        Done("t2");
    } else if (!AwaitGo("t2")) {
        return false;
    } else if (me == kC1) {
        if (!DriveStraight()) return false;
        leftFrom = DE::Count(DE::kPassengerRows);
        ActDone("t2", "drove");
    } else {
        if (!KeepsRow("t2", kept, held, blocks)) return false;
        blocks = 0;
        if (!PollFn("this rider's row held through the drive", kSignalS + kWalkS, [&]() -> int {
                const bool over = PS::Peek(Mk("t2", "done").c_str(), t);   // read first, so the blocks before it are all judged
                if (!KeepsRow("t2", kept, held, blocks)) return -1;
                return over && blocks >= kResentBlocks ? 1 : 0;
            }))
            return false;
        if (!Sitting()) {
            Fail("t2", "resend_rows_off", "this rider no longer sits after the drive");
            return false;
        }
        StepPass("t2", "the row held through " + std::to_string(blocks) + " blocks and the rider still sits");
    }
    SayOk("t2");
    if (!EndStep("t2")) return false;

    // t3: the second client leaves and the row is free on all three.
    if (me == kHost) {
        uint32_t answers = DE::Count(DE::kSeatAnswered);
        Go("t3");
        if (!AwaitAct("t3", t) || !AwaitLeaveAnswer(answers, kC2, 1)) return false;
        Done("t3");
    } else if (!AwaitGo("t3")) {
        return false;
    } else if (me == kC2) {
        int leavesSent = 0;
        if (!LeaveBy(Leave::Key, leavesSent)) return false;
        ActDone("t3", "leave_sent=" + std::to_string(leavesSent));
    }
    const Since left{leftFrom, true, MakeRows(kC2, F, F)};
    if (!Settle("t3", "t3", MakeRows(F, F, F), "", me == kC1 ? &left : nullptr) || !EndStep("t3")) return false;

    // t4: the host boards seat 1 of the ATV the first client holds parked.
    uint32_t hostFrom = DE::Count(DE::kPassengerRows);
    if (me == kHost) {
        if (!AwaitAct("t4", t)) return false;
        if (!Board("t4", 1)) return false;
        Done("t4");
    } else if (me == kC1) {
        ActDone("t4", "armed");
    }
    const Since hostBoarded{hostFrom, true, MakeRows(F, F, F)};
    if (!Settle("t4", "t4", MakeRows(kHost, F, F), "", me == kC1 ? &hostBoarded : nullptr) || !EndStep("t4")) return false;
    if (me == kHost) return true;

    // t5: the second client quits for the rig to start it again; a driving client gets no block for it and only says its ok.
    if (me == kC1) {
        if (!AwaitMark(Mk("t5", "done"), t, kRejoinS + kSignalS)) return false;
        SayOk("t5");
        return true;
    }
    UE_LOGI("atv-seat: REJOIN the second client leaves and is restarted by the rig");
    PS::Mark("c2_leaving");
    PollFn("the rig's restart of the client", kSignalS, [] { return 0; });
    return false;
}

// t5 on the host: the second client joins again and is named the ATV once more; its first block must seat the host.
bool T5Host() {
    std::string t;
    if (!AwaitMark("c2_leaving", t, kSignalS) || !AwaitMark("c2_rejoined", t, kRejoinS + kSignalS)) return false;
    PS::Mark("atv-key", Narrow(g_key));
    if (!AwaitMark("c2_has2", t, kSignalS)) return false;
    Done("t5");
    return Settle("t5", "t5", MakeRows(kHost, F, F), "rejoin_rows_off") && EndStep("t5");
}

}  // namespace

bool RunHost() {
    std::string t;
    for (int r = kC1; r < Peers(); ++r)
        if (!AwaitMark(RoleMark(static_cast<Role>(r), "ready"), t, kJoinS)) return false;
    if (Trio()) atv_seat_picture::SetNoon(&Aborted);
    if (!HostSpawnAtv()) return false;
    PS::Mark("atv-key", Narrow(g_key));
    for (int r = kC1; r < Peers(); ++r)
        if (!AwaitMark(RoleMark(static_cast<Role>(r), "has"), t, kSignalS)) return false;
    if (!Trio() && !HostSeatAndRun()) return false;
    PS::Mark("h_ready", "top=" + std::to_string(static_cast<int>(g_topCmPerS)));
    for (int r = kC1; r < Peers(); ++r)
        if (!AwaitMark(RoleMark(static_cast<Role>(r), "at"), t, kWalkS)) return false;
    if (Crash() ? !CrashSteps() : Trio() ? !(TrioSteps() && T5Host()) : KerfurRun() ? !KerfurSteps() : !Steps()) return false;
    Pass("every step decided on its events");
    return true;
}

bool RunClient(Role me) {
    std::string t, why;
    if (Trio() && RejoinedLife()) {
        // The restarted life joins to find the host seated: t5's decision is all it runs.
        if (!WorldUp()) return false;
        PS::Mark("c2_rejoined");
        if (!TakeKey()) return false;
        PS::Mark("c2_has2");
        const Since first;   // the first block of this life
        return Settle("t5", "t5", MakeRows(kHost, F, F), "rejoin_rows_off", &first) && EndStep("t5");
    }
    if (!WorldUp()) return false;
    PS::Mark(RoleMark(me, "ready").c_str());
    if (!TakeKey()) return false;
    PS::Mark(RoleMark(me, "has").c_str());
    if (!AwaitMark("h_ready", t, kWalkS + kSignalS)) return false;
    if (t.rfind("top=", 0) == 0) g_topCmPerS = std::strtof(t.c_str() + 4, nullptr);
    if (!AD::WalkToAtv(g_key, why)) {
        Invalid(why);
        return false;
    }
    PS::Mark(RoleMark(me, "at").c_str());
    return Crash() ? CrashSteps() : Trio() ? TrioSteps() : KerfurRun() ? KerfurSteps() : Steps();
}

}  // namespace coop::dev::atv_seat_drill::detail
