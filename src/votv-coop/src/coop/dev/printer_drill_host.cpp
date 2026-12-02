// coop/dev/printer_drill_host.cpp -- the host's steps of the printer drill: it holds a printer, prints (or lets the client's
// press print), says its samples at the job's first moments and its end, and judges what the client reports. See
// coop/dev/printer_drill.h. The log, chat and verdict are printer_drill.cpp.

#include "printer_drill_detail.h"

#include "coop/commands/command_sync.h"
#include "coop/net/session.h"
#include "coop/player/roster_ledger.h"
#include "coop/props/printer_models.h"
#include "coop/props/printer_sync.h"
#include "coop/props/prop_snapshot.h"
#include "coop/player/players_registry.h"
#include "coop/save/join_window_baseline.h"

#include "ue_wrap/core/object_index.h"
#include "ue_wrap/engine/engine.h"

#include <cstdio>
#include <string>

namespace coop::dev::printer_drill::detail {

namespace PS = coop::printer_sync::dev;
namespace E  = ue_wrap::engine;
namespace OI = ue_wrap::object_index;

namespace {

constexpr int kMidAfterSamples = 100;   // a later checkpoint, ten seconds of samples on

enum class HS {
    Start, WaitPrinter,
    WaitNear,                   // the client-print arms: the client walks to the printer and says it is there
    WaitJob, WaitFirst, WaitEnd, WaitAnswer,
    WaitLeft, WaitRejoinSeq, WaitJoinAnswer   // the join arm
};
HS g_h = HS::Start;
bool g_firstLifeDone = false;   // the join arm: the first life's job was said and the client left (outlives a disconnect)
bool g_spawned = false;         // this host spawned the printer: its element is awaited
bool g_nodeTouched = false;     // a client-print arm cleared or withheld the node: it is put back
uint32_t g_printerEid = 0;
uint16_t g_job = 0, g_firstSeq = 0, g_joinSeq = 0;
bool g_midSaid = false;

void HGo(HS s) {
    g_h = s;
    Go();
}

std::string PlayerNo() { return "#" + std::to_string(coop::roster_ledger::Get(1).playerNo); }

bool HostMayStart(coop::net::Session& s) {
    return s.IsSlotWorldReady(1) && coop::prop_snapshot::IsBracketClosed(1) && !coop::join_window_baseline::IsLateWindowOpen(1);
}

// A printer two metres before the host's player, when its world holds none (a printer is the base's, and a fresh game's may
// have none placed).
void SpawnPrinter() {
    void* const me = coop::players::Registry::Get().Local();
    void* const cls = OI::ClassByName(L"3dPrinterAnim_C");
    ue_wrap::FVector at{};
    if (!cls || !me || !E::TryGetActorLocation(me, at)) return;
    const ue_wrap::FVector fwd = E::GetActorForwardVector(me);
    const ue_wrap::FVector to{at.X + fwd.X * 200.f, at.Y + fwd.Y * 200.f, at.Z - 60.f};
    void* const a = E::BeginDeferredSpawn(cls, to, {});
    const bool ran = a && E::FinishDeferredSpawn(a, to, {});
    Fact("no printer in this world: spawned one two metres ahead (ran %d)", ran ? 1 : 0);
}

void Sample(const PS::HostJobView& v, const char* head) {
    char buf[96];
    std::snprintf(buf, sizeof(buf), "%s %u %u %.2f", head, static_cast<unsigned>(v.job), static_cast<unsigned>(v.seq), v.s);
    Say(buf);
    Fact("said %s", buf);
}

void HostStart(coop::net::Session& s) {
    const Arm arm = ArmOf();
    if (arm == Arm::JoinMid && g_firstLifeDone) {
        // The rejoined client's world is ready and the host's answer to it has been sent (the ready edge's replay runs before
        // this tick sees the slot ready): the job must still run, or this run measures another state.
        if (!HostMayStart(s)) {
            Late("the rejoined client never became world-ready", kJoinBoundMs);
            return;
        }
        PS::HostJobView v;
        if (!PS::HostJob(v)) return Invalid("the print ended before the client rejoined");
        g_job = v.job;
        g_joinSeq = v.seq;
        Fact("the rejoined client's turn: job %u runs at sample %u", static_cast<unsigned>(v.job), static_cast<unsigned>(v.seq));
        HGo(HS::WaitRejoinSeq);
        return;
    }
    if (!HostMayStart(s)) {
        Late("the client never became world-ready", kJoinBoundMs);
        return;
    }
    if (!AllowCustomContent()) return Invalid("the Custom Content rule could not be set on");
    if (!coop::printer_models::HasModel(kModel)) return Invalid("the fixture model 'mvtest' is not in the host's asset folder");
    if (ClientPrints(arm)) {
        // A run that died before its own unset left the node withheld: it starts from none, then this arm's own state.
        coop::command_sync::Submit("mv user " + PlayerNo() + " permission unset multivoid.printer.use");
        g_nodeTouched = true;
    }
    HGo(HS::WaitPrinter);
}

void HostWaitPrinter() {
    uint32_t eid = 0;
    void* const printer = PrinterWithEid(&eid);
    if (!printer) {
        if (!g_spawned) {
            g_spawned = true;
            SpawnPrinter();
        }
        Late("no printer with an element id appeared in the host's world");
        return;
    }
    g_printerEid = eid;
    const Arm arm = ArmOf();
    if (ClientPrints(arm)) {
        if (arm == Arm::ClientPrintRevoked)
            coop::command_sync::Submit("mv user " + PlayerNo() + " permission set multivoid.printer.use false");
        Say("go " + std::to_string(eid));
        Fact("printer eid=%u: the client may walk to it", eid);
        HGo(HS::WaitNear);
        return;
    }
    if (!Press(printer, kModel)) return Invalid("the host's select and print did not run");
    Fact("printer eid=%u: pressed on the host with '%ls'", eid, kModel);
    HGo(HS::WaitJob);
}

void HostWaitJob() {
    PS::HostJobView v;
    if (!PS::HostJob(v)) {
        Late(ClientPrints(ArmOf()) ? "the host never started a job from the client's ask" : "the host's print never became a job");
        return;
    }
    if (ClientPrints(ArmOf()) && v.asker != 1) return Fail("the job on the host was started by slot %d, not the client's ask", v.asker);
    g_job = v.job;
    Fact("job %u runs on printer eid=%u (asker %d)", static_cast<unsigned>(v.job), v.printerEid, v.asker);
    if (ArmOf() == Arm::JoinMid) {
        Say("running");
        g_firstLifeDone = true;
        HGo(HS::WaitLeft);
        return;
    }
    HGo(HS::WaitFirst);
}

void HostWaitFirst() {
    PS::HostJobView v;
    PS::HostEndView e;
    if (!PS::HostJob(v) || v.job != g_job) {
        if (PS::HostLastEnd(e) && e.job == g_job) return Invalid("the print ended before its first sample");
        Late("the printer's job never took a sample");
        return;
    }
    if (v.seq < 1) {
        Late("the printer's job never took a sample");
        return;
    }
    g_firstSeq = v.seq;
    Sample(v, "sample");
    HGo(HS::WaitEnd);
}

void HostWaitEnd() {
    PS::HostEndView e;
    if (PS::HostLastEnd(e) && e.job == g_job) {
        if (e.reason != 0) return Fail("the printer's job %u ended with no object (reason %u)", static_cast<unsigned>(e.job), static_cast<unsigned>(e.reason));
        char buf[128];
        std::snprintf(buf, sizeof(buf), "end %u %u %.2f %u %u", static_cast<unsigned>(e.job), static_cast<unsigned>(e.lastSeq), e.lastS,
                      static_cast<unsigned>(e.reason), e.productEid);
        Say(buf);
        Fact("job %u ended: said %s", static_cast<unsigned>(e.job), buf);
        HGo(HS::WaitAnswer);
        return;
    }
    PS::HostJobView v;
    if (!g_midSaid && PS::HostJob(v) && v.job == g_job && static_cast<int16_t>(v.seq - g_firstSeq) >= kMidAfterSamples) {
        g_midSaid = true;
        Sample(v, "sample");
    }
    Late("the printer's job never ended", kPrintBoundMs);
}

void HostWaitAnswer() {
    std::string rest;
    if (!Rest("done ", &rest)) {
        Late("the client never answered the job's end");
        return;
    }
    double v[3];
    if (!Numbers(rest, v, 3)) return Invalid("the client's done line could not be read");
    const int products = static_cast<int>(v[0]);
    if (products != 1) return Fail("the client holds %d new printed objects after the print, not one", products);
    if (v[1] == 0.0) return Fail("the client's mirror of the job stood after its object was here");
    Pass(StandIn(ArmOf())
             ? "the mirror followed the host's samples as a box, and the one product is a box a trace from the client's player hits"
             : "the mirror followed the host's samples to the end, and the client holds exactly one product");
}

void HostWaitRejoinSeq() {
    PS::HostJobView v;
    if (!PS::HostJob(v) || v.job != g_job) return Invalid("the print ended before five samples after the rejoin");
    if (static_cast<int16_t>(v.seq - g_joinSeq) < 5) {
        Late("the printer's job took no sample after the rejoin");
        return;
    }
    Sample(v, "sample");
    HGo(HS::WaitJoinAnswer);
}

}  // namespace

void HostStep(coop::net::Session& s) {
    if (g_h != HS::Start && PeerFailed()) return;
    switch (g_h) {
    case HS::Start:
        HostStart(s);
        return;
    case HS::WaitPrinter:
        HostWaitPrinter();
        return;
    case HS::WaitNear:
        if (!Seen("near")) {
            Late("the client never reached the printer", kWalkBoundMs);
            return;
        }
        if (!PS::SlotInReach(1, g_printerEid)) {
            Late("the client's puppet never stood within the printer's reach on the host");
            return;
        }
        Say("press");
        HGo(HS::WaitJob);
        return;
    case HS::WaitJob:
        HostWaitJob();
        return;
    case HS::WaitFirst:
        HostWaitFirst();
        return;
    case HS::WaitEnd:
        HostWaitEnd();
        return;
    case HS::WaitAnswer:
        HostWaitAnswer();
        return;
    case HS::WaitLeft:
        // The client's own rig-driven exit: its slot is no longer world-ready, and the next connection is the rejoin.
        if (!s.IsSlotWorldReady(1)) HGo(HS::Start);
        else Late("the client never left");
        return;
    case HS::WaitRejoinSeq:
        HostWaitRejoinSeq();
        return;
    case HS::WaitJoinAnswer:
        if (!Seen("done ")) {
            Late("the rejoined client never answered");
            return;
        }
        Pass("the rejoined client's mirror reads the host's reveal within 5 cm at a sample five on, made by the host's answer to its world-ready");
        return;
    }
}

void HostCleanup() {
    if (!g_nodeTouched) return;
    g_nodeTouched = false;
    coop::command_sync::Submit("mv user " + PlayerNo() + " permission unset multivoid.printer.use");
}

void ResetHost() {
    g_h = HS::Start;
    g_spawned = false;
    g_printerEid = 0;
    g_job = g_firstSeq = g_joinSeq = 0;
    g_midSaid = false;
}

}  // namespace coop::dev::printer_drill::detail
