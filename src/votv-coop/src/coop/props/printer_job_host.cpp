// coop/props/printer_job_host.cpp -- the host's printing: a client's ask judged, the job started, its state sampled and
// its end said. See coop/props/printer_sync.h.
//
// MTA moves an object by one server-side animation a joiner is handed the rest of (CObject.cpp:242,
// CStaticFunctionDefinitions.cpp:8409-8450, CPositionRotationAnimation.cpp:60-80: a start, a duration, a closed form).
// A print is no function of time: its head follows the waypoints makePath() traced on the model, one reached per tick, at
// a constant speed with the arrival tick's leftover dropped, and its reveal is a lerp over the waypoints reached, so its
// length depends on this host's frame times and a start stamp with a rate would drift. The state itself is sampled
// (PrinterProgress) and a joiner is handed the live state as the resume fields of PrinterJob.

#include "coop/props/printer_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/permissions/gameplay_nodes.h"
#include "coop/permissions/permission_host.h"
#include "coop/player/roster_ledger.h"
#include "coop/props/printer_models.h"
#include "printer_internal.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/ufunction_hook.h"
#include "ue_wrap/devices/printed_model.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_procmesh.h"
#include "ue_wrap/facts/function_row.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cwchar>
#include <string>
#include <unordered_map>
#include <vector>

namespace coop::printer_sync {
using namespace detail;

namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace N  = coop::net;
namespace OI = ue_wrap::object_index;
namespace PM = coop::printer_models;
namespace PX = ue_wrap::engine::procmesh;
namespace sg = ue_wrap::script_gate;
using coop::element::ElementId;
using ue_wrap::FLinearColor;
using ue_wrap::FVector;

double NowMs() {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

struct HostJob {
    void* printer = nullptr;
    int32_t idx = -1;
    uint32_t eid = 0;
    uint16_t job = 0;
    int asker = -1;  // the slot whose ask started it, -1 for any other press
    uint16_t seq = 0;
    double nextAt = 0.0;
    N::PrinterProgressRow row{};
    TakenHash hash;
};
std::unordered_map<void*, HostJob> g_jobs;  // by printer actor
// The model each printer's selectMesh last loaded, by printer actor: the job a print of it starts takes its hash.
struct Selection {
    int32_t idx = -1;
    std::wstring name;
    TakenHash hash;
};
std::unordered_map<void*, Selection> g_selected;
// A printed object a running printer's tick has finished spawning -> that printer, until the printer's own loadFromPrinter
// gives it its model: the link its end is found by (the call's caller frame is not trusted to be a printer's).
std::unordered_map<void*, void*> g_productOf;
uint16_t g_nextJob = 1;
int g_asker = -1;  // the slot whose ask the print call in flight serves, -1 for any other
uint64_t g_printsRun = 0, g_jobsStarted = 0, g_jobsEnded = 0;
dev::HostEndView g_lastEnd;  // the drill's read of the last job that ended
bool g_hasEnd = false;

UE_FACT_FN(kRowFinishSpawn, "printer_sync", L"GameplayStatics", L"FinishSpawningActor", Declared);

// The Func patch on the finish of a spawn, the seam a printer's product is minted at (host_spawn_watcher's seam). Every
// Blueprint spawn passes it, so it is installed DISARMED and armed only while a host job runs (ufunction_hook.h's shape for a
// native every Blueprint calls). Only the host's has a use for it.
void* g_finishFn = nullptr;
int g_finishTries = 0;
constexpr int kFinishTries = 600;  // GameplayStatics is resident from boot: a miss for ten seconds of ticks is a real one
bool g_finishHooked = false;

// The first section material the game's print made: the print colour it set on it.
bool ReadPrintColour(void* printer, FLinearColor& out) {
    const int32_t off = Off(printer, L"dynmats");
    if (off < 0) return false;
    const auto* arr = reinterpret_cast<const ue_wrap::field_io::TArrayView*>(static_cast<const char*>(printer) + off);
    if (!arr->data || arr->num < 1) return false;
    void* const mid = *reinterpret_cast<void* const*>(arr->data);
    return mid && E::GetVectorParameterValue(mid, L"inprint_color", out);
}

uint8_t Byte(float v) { return static_cast<uint8_t>(std::lround(std::clamp(v, 0.f, 1.f) * 255.f)); }

// The printer's tick state as a row of the progress stream.
void ReadRow(const HostJob& j, N::PrinterProgressRow& r) {
    void* const printer = j.printer;
    r.printerEid = j.eid;
    r.job = j.job;
    r.seq = j.seq;
    r.s = Get<float>(printer, L"s", 0.f);
    r.hz = E::GetComponentRelativeLocation(Get<void*>(printer, L"h", nullptr)).Z;
    const FVector head = E::GetComponentRelativeLocation(Get<void*>(printer, L"head", nullptr));
    r.headX = head.X;
    r.headY = head.Y;
    r.moverY = E::GetComponentRelativeLocation(Get<void*>(printer, L"printer_prot2_mover_Y", nullptr)).Y;
}

// The job as a peer learns of it. `resumed` fills the resume fields with the printer's state now (a joiner's), else they
// stay zero (a live start).
void MakeJob(HostJob& j, bool resumed, N::PrinterJobPayload& p) {
    void* const printer = j.printer;
    p = N::PrinterJobPayload{};
    p.printerEid = j.eid;
    p.job = j.job;
    const std::wstring name = Str(printer, L"meshName");
    p.nameLen = PutText(p.name, PM::ToUtf8(name));
    p.hash = j.hash.Carried(name);
    FVector centre{}, half{};
    if (void* const mesh = Get<void*>(printer, L"mesh", nullptr)) {
        if (PX::LocalBounds(mesh, centre, half)) {
            p.half[0] = Cm16(half.X); p.half[1] = Cm16(half.Y); p.half[2] = Cm16(half.Z);
            p.centre[0] = Cm16(centre.X); p.centre[1] = Cm16(centre.Y); p.centre[2] = Cm16(centre.Z);
        }
        const FVector loc = E::GetComponentRelativeLocation(mesh);
        p.meshLoc[0] = loc.X; p.meshLoc[1] = loc.Y; p.meshLoc[2] = loc.Z;
    }
    const FVector offset = Get<FVector>(printer, L"offset", FVector{});
    p.offset[0] = offset.X; p.offset[1] = offset.Y; p.offset[2] = offset.Z;
    FLinearColor col{};
    if (ReadPrintColour(printer, col)) {
        p.colour[0] = Byte(col.R); p.colour[1] = Byte(col.G); p.colour[2] = Byte(col.B); p.colour[3] = Byte(col.A);
    }
    if (!resumed) return;
    N::PrinterProgressRow r{};
    ReadRow(j, r);
    p.flags = N::kPrinterJobResumed;
    p.s = r.s;
    p.hz = r.hz;
    p.headX = r.headX;
    p.headY = r.headY;
    p.moverY = r.moverY;
}

// A job's latest row, as one datagram of the stream: every running printer sends its own, so no count of printers can
// leave one out. Nothing is sent while no peer is connected.
void Publish(const HostJob& j) {
    if (N::Session* const s = Live()) s->PublishPrinterProgress(j.row);
}

void EndJob(std::unordered_map<void*, HostJob>::iterator it, uint8_t reason, uint32_t product) {
    g_lastEnd = dev::HostEndView{it->second.job, reason, product, it->second.row.seq, it->second.row.s};
    g_hasEnd = true;
    if (N::Session* const s = Live()) {
        N::PrinterJobEndPayload e{};
        e.printerEid = it->second.eid;
        e.productEid = product;
        e.job = it->second.job;
        e.reason = reason;
        s->SendReliable(N::ReliableKind::PrinterJobEnd, &e, sizeof(e));
    }
    UE_LOGI("printer_sync: printer eid=%u's job %u ended (%s, product eid=%u)", it->second.eid,
            static_cast<unsigned>(it->second.job), reason == N::kPrinterJobDone ? "done" : "gone", product);
    for (auto link = g_productOf.begin(); link != g_productOf.end();)
        link = link->second == it->first ? g_productOf.erase(link) : std::next(link);
    g_jobs.erase(it);
    if (g_jobs.empty()) ArmFinishHook(false);
    ++g_jobsEnded;
}

// Whether a printed object holds sections to build: loadFromPrinter's first step stores its parameter in the object's
// `multisectionData`, so after the call the object's own copy says whether the call carried a model. The printer's call does;
// the construction script's does not (it passes empty arrays).
bool MeshDataFilled(void* product) {
    static void* cls = nullptr;
    static int32_t dataOff = -1, geomOff = -1;
    static bool said = false;
    void* const c = R::ClassOf(product);
    if (c != cls) {
        cls = c;
        dataOff = R::FindPropertyOffset(c, L"multisectionData");
        void* const st = dataOff >= 0 ? R::PropertyInnerStruct(c, L"multisectionData") : nullptr;
        geomOff = st ? R::FindPropertyOffsetByPrefix(st, L"geometry_") : -1;
    }
    if (dataOff < 0 || geomOff < 0) {
        // Unreadable: the product's link to its printer already says it is the printer's, so it stands for the model.
        if (!said) UE_LOGW("printer_sync: a printed object's multisectionData is not readable -- every printer's load ends its job");
        said = true;
        return true;
    }
    const auto* geometry =
        reinterpret_cast<const ue_wrap::field_io::TArrayView*>(static_cast<const char*>(product) + dataOff + geomOff);
    return geometry->num > 0;
}

void Reply(int slot, uint32_t eid, uint8_t reason) {
    N::PrintReplyPayload r{};
    r.printerEid = eid;
    r.reason = reason;
    if (N::Session* const s = Live()) s->SendReliableToSlot(slot, N::ReliableKind::PrintReply, &r, sizeof(r));
    UE_LOGI("printer_sync: slot %d's print on eid=%u answered %u", slot, eid, static_cast<unsigned>(reason));
}

bool AskerHasJob(int slot) {
    for (const auto& [printer, j] : g_jobs)
        if (j.asker == slot) return true;
    return false;
}

// A job of this printer, started and recorded: its job id and its first row. The sender tells the peers.
// Null when the printer has no element id.
HostJob* BeginJob(void* printer, int asker) {
    const ElementId eid = EidOf(printer);
    if (eid == coop::element::kInvalidId) return nullptr;
    HostJob j;
    j.printer = printer;
    j.idx = R::InternalIndexOf(printer);
    j.eid = static_cast<uint32_t>(eid);
    j.job = g_nextJob++;
    if (!g_nextJob) g_nextJob = 1;
    j.asker = asker;
    j.nextAt = NowMs() + kSampleMs;
    if (const auto sel = g_selected.find(printer);
        sel != g_selected.end() && sel->second.idx == j.idx && sel->second.name == Str(printer, L"meshName"))
        j.hash = sel->second.hash;
    ReadRow(j, j.row);
    ++g_jobsStarted;
    HostJob* const rec = &(g_jobs[printer] = j);
    if (g_jobs.size() == 1) ArmFinishHook(true);
    return rec;
}

}  // namespace

namespace detail {

// The game's selectMesh has run on the host's printer and loaded `meshName`: its hash is taken here, while the folder is
// the one the mesh was made from. A running printer's selectMesh returns early and changes nothing.
void OnSelectPost(const sg::Call& c) {
    if (!IsHost() || !c.object || Get<uint8_t>(c.object, L"active", 0)) return;
    Selection sel{R::InternalIndexOf(c.object), Str(c.object, L"meshName"), {}};
    sel.hash.With(sel.name);
    g_selected[c.object] = std::move(sel);
}

// The game's print has run on the host's printer: when it is printing, its job starts and every peer is told. A print that
// is already a job (the press again, the game's own no-op) starts none.
void OnPrintPost(const sg::Call& c) {
    if (!IsHost() || !c.object || g_jobs.count(c.object) || !Get<uint8_t>(c.object, L"active", 0)) return;
    HostJob* const j = BeginJob(c.object, g_asker);
    if (!j) {
        UE_LOGW("printer_sync: a printer with no element id is printing -- its job is not sent");
        return;
    }
    N::PrinterJobPayload p{};
    MakeJob(*j, false, p);
    // Developer red arm of the printer drill: the job is recorded and sampled, and no peer is told of it.
    static const bool jobOff = coop::config::ResolveFlag(coop::config_registry::rows::printer_job_off);
    if (N::Session* const s = Live(); s && !jobOff) s->SendReliable(N::ReliableKind::PrinterJob, &p, sizeof(p));
    UE_LOGI("printer_sync: printer eid=%u prints '%s' as job %u (hash %016llx, half %d,%d,%d cm, centre %d,%d,%d cm, asker %d)",
            j->eid, ue_wrap::log::Text(Str(c.object, L"meshName")).c_str(), static_cast<unsigned>(j->job),
            static_cast<unsigned long long>(p.hash), p.half[0], p.half[1], p.half[2], p.centre[0], p.centre[1],
            p.centre[2], j->asker);
    Publish(*j);
}

// The printer's tick has run: about ten times a second a running job's state goes out.
void OnTickPost(const sg::Call& c) {
    if (g_jobs.empty() || !IsHost()) return;
    const auto it = g_jobs.find(c.object);
    if (it == g_jobs.end()) return;
    const double now = NowMs();
    if (now < it->second.nextAt) return;
    it->second.nextAt = now + kSampleMs;
    // The job's end does not rest on the product's link alone: the printer's own tick is the call that finishes a print (it
    // clears `active` in the same body that spawns and loads the object), and this POST runs after that body, so a printer
    // reading idle with its job still recorded is one whose link did not end it. The sample read here already sees the tick.
    if (!Get<uint8_t>(c.object, L"active", 0)) {
        UE_LOGI("printer_sync: printer eid=%u reads idle with job %u still recorded (no product link ended it) -- the job ends "
                "as stopped", it->second.eid, static_cast<unsigned>(it->second.job));
        EndJob(it, N::kPrinterJobGone, 0);
        return;
    }
    ++it->second.seq;
    ReadRow(it->second, it->second.row);
    Publish(it->second);
}

bool HostJobsRunning() { return !g_jobs.empty(); }

void EnsureFinishHook() {
    if (g_finishHooked || g_finishTries >= kFinishTries) return;
    const ue_wrap::facts::Resolved fn = ue_wrap::facts::Resolve(kRowFinishSpawn);
    if (!fn) {  // GameplayStatics not resolved yet: the next tick asks again, a bounded number of times
        if (++g_finishTries == kFinishTries)
            UE_LOGE("printer_sync: FinishSpawningActor did not resolve in %d ticks -- no product is linked to its printer, so a "
                    "job ends when its printer's tick reads it idle and the object is announced at its load",
                    kFinishTries);
        return;
    }
    g_finishHooked = true;
    const bool taken = ue_wrap::ufunction_hook::InstallPostHook(fn, &OnFinishSpawn, HostJobsRunning());
    if (taken) g_finishFn = fn.Fn();
    if (taken) {
        UE_LOGI("printer_sync: FinishSpawningActor Func-patched for a printer's product");
    } else {
        UE_LOGW("printer_sync: FinishSpawningActor could not be Func-patched -- no product is linked to its printer, so a job "
                "ends when its printer's tick reads it idle and the object is announced at its load");
    }
}

void ArmFinishHook(bool on) {
    if (g_finishFn) ue_wrap::ufunction_hook::SetArmed(g_finishFn, &OnFinishSpawn, on);
}

void OnFinishSpawn(void* /*context*/, void* /*sourceObject*/, void* spawnedResult) {
    if (g_jobs.empty() || !spawnedResult || !IsHost() || R::ClassOf(spawnedResult) != ue_wrap::printed_model::LoadedClass()) return;
    // Only the object a running printer's own tick spawns: the finish runs inside that tick's body.
    const sg::Active a = sg::CurrentThreadCall();
    if (!a.active || !a.name || ::_wcsicmp(a.name, L"ReceiveTick") != 0 || !g_jobs.count(a.object)) return;
    g_productOf[spawnedResult] = a.object;
    MintProduct(spawnedResult);
}

// A printed object has been given a model by loadFromPrinter; when it is a running printer's product and the call carried
// the model (the printer's own, not the construction script's empty one), the job is done. The printer is found by the
// product's link from its spawn, not by the call's caller frame, which a Blueprint-to-Blueprint call may not name.
void OnFromPrinterPost(const sg::Call& c) {
    if (g_jobs.empty() || !IsHost() || !c.object) return;
    const auto link = g_productOf.find(c.object);
    if (link == g_productOf.end() || !MeshDataFilled(c.object)) return;
    void* const printer = link->second;
    g_productOf.erase(link);
    const auto it = g_jobs.find(printer);
    if (it == g_jobs.end()) return;
    const ElementId product = AnnounceProduct(c.object, it->second.hash);
    EndJob(it, N::kPrinterJobDone, product == coop::element::kInvalidId ? 0u : static_cast<uint32_t>(product));
}

void OnPrinterEnd(const coop::element::death_seam::ActorEnd& end) {
    if (!IsHost()) return;
    if (const auto sel = g_selected.find(end.actor); sel != g_selected.end() && sel->second.idx == end.actorIndex)
        g_selected.erase(sel);
    const auto it = g_jobs.find(end.actor);
    if (it != g_jobs.end() && it->second.idx == end.actorIndex) EndJob(it, N::kPrinterJobGone, 0);
}

// A job the host's session never saw begin (a printer printing as the session started) has no record: every printer found
// printing is recorded now, its state being the live one, and the joiner is handed each job with that state as its resume
// fields. A job that began with the session running is recorded at its print, a peer or none.
void SendJobs(int slot) {
    N::Session* const s = Live();
    if (!s) return;
    if (void* const cls = OI::ClassByName(L"3dPrinterAnim_C"))   // 3dPrinter_desktop_C prints too
        OI::ForEachInstanceOfKind(cls, [](void*, void* obj, int32_t) {
            if (obj && R::IsLive(obj) && !R::NameStartsWith(R::NameOf(obj), L"Default__") && !g_jobs.count(obj) &&
                Get<uint8_t>(obj, L"active", 0) && BeginJob(obj, -1))
                UE_LOGI("printer_sync: printer eid=%u was printing before any peer joined -- its job is recorded now",
                        static_cast<unsigned>(g_jobs[obj].eid));
        }, nullptr);
    // A record whose printer has stopped printing or is gone is over: it is ended (every peer is told), never handed on.
    std::vector<void*> over;
    for (const auto& [printer, j] : g_jobs)
        if (!R::IsLiveByIndex(j.printer, j.idx) || !Get<uint8_t>(j.printer, L"active", 0)) over.push_back(printer);
    for (void* const printer : over)
        if (const auto it = g_jobs.find(printer); it != g_jobs.end()) EndJob(it, N::kPrinterJobGone, 0);
    // Developer red arm of the printer drill: the joiner is handed no job.
    static const bool joinOff = coop::config::ResolveFlag(coop::config_registry::rows::printer_job_join_off);
    int sent = 0;
    for (auto& [printer, j] : g_jobs) {
        if (joinOff || !R::IsLiveByIndex(j.printer, j.idx)) continue;
        N::PrinterJobPayload p{};
        MakeJob(j, true, p);
        s->SendReliableToSlot(slot, N::ReliableKind::PrinterJob, &p, sizeof(p));
        ++sent;
    }
    if (sent) UE_LOGI("printer_sync: %d running job(s) sent to joiner slot %d", sent, slot);
}

void ResetHostJobs() {
    UE_LOGI("printer_sync: host jobs at session end (prints run %llu, jobs started %llu ended %llu)",
            static_cast<unsigned long long>(g_printsRun), static_cast<unsigned long long>(g_jobsStarted),
            static_cast<unsigned long long>(g_jobsEnded));
    g_jobs.clear();
    g_productOf.clear();
    g_selected.clear();
    ArmFinishHook(false);
    g_asker = -1;
    g_hasEnd = false;
    g_printsRun = g_jobsStarted = g_jobsEnded = 0;
}

}  // namespace detail

// The ask, judged in this order: the sender's right (the node, default granted), the printer, the name, the sender's
// reach, the sender's job still running, the printer's own, and the host's folder. The host prints what it holds.
// `busy` means one of two things, by design: here, that this slot already has a running job on any printer (a client holds
// one job at a time); on the client (printer_job_client), that its own earlier ask has not been answered yet.
void OnAsk(int senderSlot, const coop::net::PrintAskPayload& p) {
    N::Session* const s = Live();
    if (!s || s->role() != N::Role::Host || senderSlot < 1 || senderSlot >= coop::net::kMaxPeers) return;
    namespace GN = coop::permissions::gameplay_nodes;
    const std::string guid =
        s->ProvedGuidForSlotWithToken(senderSlot, coop::roster_ledger::Get(senderSlot).bornGeneration);
    if (guid.empty() ||
        !coop::permissions::host::Allows(guid, GN::kPrinterUse.node, GN::kPrinterUse.defaultGranted, false)) {
        Reply(senderSlot, p.printerEid, N::kPrintReplyNodeRefused);
        return;
    }
    const std::wstring name = TextOf(p.name, p.nameLen, N::kPrintNameMax);
    void* const printer = coop::element::LivePropActor(static_cast<ElementId>(p.printerEid));
    if (!printer || !IsPrinter(printer)) {
        Reply(senderSlot, p.printerEid, N::kPrintReplyNoPrinter);
        return;
    }
    if (!PM::IsPlainName(name)) {
        Reply(senderSlot, p.printerEid, N::kPrintReplyNoModel);
        return;
    }
    if (!InReach(senderSlot, printer)) {
        Reply(senderSlot, p.printerEid, N::kPrintReplyOutOfReach);
        return;
    }
    if (AskerHasJob(senderSlot)) {
        Reply(senderSlot, p.printerEid, N::kPrintReplyBusy);
        return;
    }
    if (Get<uint8_t>(printer, L"active", 0)) {
        Reply(senderSlot, p.printerEid, N::kPrintReplyPrinterActive);
        return;
    }
    if (!PM::HasModel(name)) {
        Reply(senderSlot, p.printerEid, N::kPrintReplyHostLacksModel);
        return;
    }
    // The host's printer takes the model as the client's did, from the host's own file, and prints it.
    g_asker = senderSlot;
    bool ran = false;
    const bool sel = PrintUnattended(printer, name, &ran);
    g_asker = -1;
    ++g_printsRun;
    const bool started = g_jobs.count(printer) != 0;
    UE_LOGI("printer_sync: slot %d's print of '%s' on eid=%u (selected %d, ran %d, job %d)", senderSlot,
            ue_wrap::log::Text(name).c_str(),
            p.printerEid, sel ? 1 : 0, ran ? 1 : 0, started ? 1 : 0);
    Reply(senderSlot, p.printerEid, started ? N::kPrintReplyPrinting : N::kPrintReplyNoModel);
}

namespace detail {

bool PrintUnattended(void* printer, const std::wstring& name, bool* ran) {
    static const bool keep = coop::config::ResolveFlag(coop::config_registry::rows::prn_screen_keep);
    const ue_wrap::printed_model::ScreenAt at(printer, keep);
    const bool sel = SelectMesh(printer, name);
    *ran = sel && CallNoArgs(printer, L"print");
    return sel;
}

}  // namespace detail

namespace dev {

bool HostJob(HostJobView& out) {
    for (const auto& [printer, j] : g_jobs) {
        if (!R::IsLiveByIndex(j.printer, j.idx)) continue;
        out = HostJobView{j.eid, j.job, j.row.seq, j.row.s, j.asker};
        return true;
    }
    return false;
}

bool HostLastEnd(HostEndView& out) {
    if (!g_hasEnd) return false;
    out = g_lastEnd;
    return true;
}

bool PrintAsAsked(uint32_t printerEid, const std::wstring& name) {
    bool ran = false;
    void* const printer = ActorOf(printerEid);
    return printer && PrintUnattended(printer, name, &ran) && ran;
}

bool SlotInReach(int slot, uint32_t printerEid) {
    void* const printer = ActorOf(printerEid);
    return printer && InReach(slot, printer);
}

}  // namespace dev

}  // namespace coop::printer_sync
