// coop/dev/printer_drill_host.cpp -- the host's steps of the printer drill: it holds a printer, prints (or lets the client's
// press print), says its samples at the job's first moments and its end, and judges what the client reports. See
// coop/dev/printer_drill.h. The log, chat and verdict are printer_drill.cpp.

#include "printer_drill_detail.h"

#include "coop/commands/command_sync.h"
#include "coop/net/session.h"
#include "coop/player/roster_ledger.h"
#include "coop/props/printer_sync.h"
#include "coop/props/prop_snapshot.h"
#include "coop/player/players_registry.h"
#include "coop/save/join_window_baseline.h"

#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"

#include <cstdio>
#include <string>

namespace coop::dev::printer_drill::detail {

namespace PS = coop::printer_sync::dev;
namespace E  = ue_wrap::engine;
namespace OI = ue_wrap::object_index;
namespace R  = ue_wrap::reflection;

namespace {

// A later checkpoint every this many samples (about ten seconds) until the job ends: each is a line the client judges, so a print
// of minutes is a run of drill lines and never a silence the rig's stall watch would take for a hung drill.
constexpr int kLaterEverySamples = 100;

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
uint16_t g_job = 0, g_joinSeq = 0;
uint16_t g_lastSaidSeq = 0;      // the sample number the host said last: the next later checkpoint counts from it
char g_noJobWhy[320] = {};      // the INVALID text of a press that started no job: what the printer held after the press

void HGo(HS s) {
    g_h = s;
    Go();
}

std::string PlayerNo() { return "#" + std::to_string(coop::roster_ledger::Get(1).playerNo); }

}  // namespace

bool HostMayStart(coop::net::Session& s) {
    return s.IsSlotWorldReady(1) && coop::prop_snapshot::IsBracketClosed(1) && !coop::join_window_baseline::IsLateWindowOpen(1);
}

// A drill's own printer (a printer is the base's, and a fresh game's may have none placed).
void* SpawnPrinter(float asideCm) {
    void* const me = coop::players::Registry::Get().Local();
    void* const cls = OI::ClassByName(L"3dPrinterAnim_C");
    ue_wrap::FVector at{};
    if (!cls || !me || !E::TryGetActorLocation(me, at)) return nullptr;
    const ue_wrap::FVector fwd = E::GetActorForwardVector(me);
    const ue_wrap::FVector to{at.X + fwd.X * 200.f - fwd.Y * asideCm, at.Y + fwd.Y * 200.f + fwd.X * asideCm, at.Z - 60.f};
    void* const a = E::BeginDeferredSpawn(cls, to, {});
    const bool ran = a && E::FinishDeferredSpawn(a, to, {});
    Fact("spawned a printer two metres ahead and %.0f cm aside (ran %d)", asideCm, ran ? 1 : 0);
    return ran ? a : nullptr;
}

namespace {

// A component's BoxExtent, read off the printer's own component property (the game's `displayBox` writes box_s; box_b is the
// printer's volume). False when the property or its component is absent.
bool BoxExtentOf(void* printer, const wchar_t* comp, ue_wrap::FVector& out) {
    const int32_t co = R::FindPropertyOffset(R::ClassOf(printer), comp);
    void* const c = co >= 0 ? *reinterpret_cast<void* const*>(static_cast<const char*>(printer) + co) : nullptr;
    const int32_t bo = c ? R::FindPropertyOffset(R::ClassOf(c), L"BoxExtent") : -1;
    if (bo < 0) return false;
    out = *reinterpret_cast<const ue_wrap::FVector*>(static_cast<const char*>(c) + bo);
    return true;
}

// The printer's state right after the host's press, said as one fact line, and kept as the INVALID text of a job that never
// starts: the game's own refusal of a model (too big, unreadable) is a hint on screen the log cannot see, so these values are
// what tells a refusal (an empty model box, no verts) from a start that was lost.
void SayPress(void* printer) {
    ue_wrap::FVector box{}, vol{};
    const bool haveBox = BoxExtentOf(printer, L"box_s", box), haveVol = BoxExtentOf(printer, L"box_b", vol);
    const int32_t vo = R::FindPropertyOffset(R::ClassOf(printer), L"sumOfVerts");
    const int verts = vo >= 0 ? reinterpret_cast<const ue_wrap::field_io::TArrayView*>(static_cast<const char*>(printer) + vo)->num : -1;
    const int32_t no = R::FindPropertyOffset(R::ClassOf(printer), L"meshName");
    const std::wstring name = no >= 0 ? ue_wrap::field_io::ReadFStringAt(printer, no) : std::wstring();
    int32_t ao = -1;
    uint8_t am = 0;
    const int active = R::FindBoolProperty(R::ClassOf(printer), L"active", ao, am) && ao >= 0
                           ? ((*(static_cast<const uint8_t*>(printer) + ao) & am) ? 1 : 0)
                           : -1;
    char line[280];
    std::snprintf(line, sizeof(line), "model box <%.1f,%.1f,%.1f>%s volume <%.1f,%.1f,%.1f>%s verts %d name '%ls' active %d", box.X, box.Y,
                  box.Z, haveBox ? "" : " (unread)", vol.X, vol.Y, vol.Z, haveVol ? "" : " (unread)", verts, name.c_str(), active);
    Fact("after the press: %s", line);
    std::snprintf(g_noJobWhy, sizeof(g_noJobWhy), "the host's print never became a job; after the press: %s", line);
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
    if (!PrepareAssets()) return;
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
    SayPress(printer);
    HGo(HS::WaitJob);
}

void HostWaitJob() {
    PS::HostJobView v;
    if (!PS::HostJob(v)) {
        Late(ClientPrints(ArmOf()) ? "the host never started a job from the client's ask" : g_noJobWhy);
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
    g_lastSaidSeq = v.seq;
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
    if (PS::HostJob(v) && v.job == g_job && static_cast<int16_t>(v.seq - g_lastSaidSeq) >= kLaterEverySamples) {
        g_lastSaidSeq = v.seq;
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
    double v[1];
    if (!Numbers(rest, v, 1)) return Invalid("the client's done line could not be read");
    const int products = static_cast<int>(v[0]);
    if (products != 1) return Fail("the client holds %d new printed objects after the print, not one", products);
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
    g_job = g_joinSeq = 0;
    g_lastSaidSeq = 0;
    g_noJobWhy[0] = 0;
}

}  // namespace coop::dev::printer_drill::detail
