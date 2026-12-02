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
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"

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
namespace sg = ue_wrap::script_gate;
using coop::element::ElementId;
using ue_wrap::FLinearColor;
using ue_wrap::FRotator;
using ue_wrap::FVector;

constexpr double kSampleMs = 100.0;  // about 10 Hz while a job runs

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
};
std::unordered_map<void*, HostJob> g_jobs;  // by printer actor
uint16_t g_nextJob = 1;
int g_asker = -1;  // the slot whose ask the print call in flight serves, -1 for any other
uint64_t g_printsRun = 0, g_jobsStarted = 0, g_jobsEnded = 0, g_rowsDropped = 0;

int16_t Cm16(float v) {
    const float r = std::round(v);
    return static_cast<int16_t>(r < -32768.f ? -32768.f : (r > 32767.f ? 32767.f : r));
}

// A procedural mesh's local bounds, as its centre and half extent in the component's space. UProceduralMeshComponent keeps
// them as `LocalBounds`; the struct's own member names say which box it is (an FBox's Min and Max, or an
// FBoxSphereBounds' Origin and BoxExtent), so the read follows them. False, said once, when the class reflects no such
// property or the box is not valid (no section yet): the job then goes out with no bounds.
struct BoundsLayout {
    void* cls = nullptr;
    int32_t base = -1, a = -1, b = -1, valid = -1;
    bool minMax = false;
};
bool ReadLocalBounds(void* comp, FVector& centre, FVector& half) {
    static BoundsLayout lay;
    static bool said = false;
    void* const cls = comp ? R::ClassOf(comp) : nullptr;
    if (!cls) return false;
    if (lay.cls != cls) {
        lay = BoundsLayout{};
        lay.cls = cls;
        std::wstring type;
        lay.base = -1;
        R::PropertyOffsetAndClass(cls, L"LocalBounds", lay.base, type);
        if (void* const st = lay.base >= 0 ? R::PropertyInnerStruct(cls, L"LocalBounds") : nullptr) {
            std::wstring t;
            if (R::PropertyOffsetAndClass(st, L"Min", lay.a, t) && R::PropertyOffsetAndClass(st, L"Max", lay.b, t)) {
                lay.minMax = true;
                R::PropertyOffsetAndClass(st, L"IsValid", lay.valid, t);
            } else if (!R::PropertyOffsetAndClass(st, L"Origin", lay.a, t) ||
                       !R::PropertyOffsetAndClass(st, L"BoxExtent", lay.b, t)) {
                lay.base = -1;
            }
        } else {
            lay.base = -1;
        }
        UE_LOGI("printer_sync: a procedural mesh's LocalBounds is read as %s (property at +%d)",
                lay.base < 0 ? "nothing" : (lay.minMax ? "an FBox" : "an FBoxSphereBounds"), lay.base);
    }
    if (lay.base < 0) {
        if (!said) UE_LOGW("printer_sync: a procedural mesh reflects no readable LocalBounds -- a job goes out with no bounds");
        said = true;
        return false;
    }
    const char* const box = static_cast<const char*>(comp) + lay.base;
    const FVector x = *reinterpret_cast<const FVector*>(box + lay.a);
    const FVector y = *reinterpret_cast<const FVector*>(box + lay.b);
    if (!lay.minMax) {
        centre = x;
        half = y;
        return true;
    }
    if (lay.valid >= 0 && !*(box + lay.valid)) return false;
    centre = FVector{(x.X + y.X) * 0.5f, (x.Y + y.Y) * 0.5f, (x.Z + y.Z) * 0.5f};
    half = FVector{(y.X - x.X) * 0.5f, (y.Y - x.Y) * 0.5f, (y.Z - x.Z) * 0.5f};
    return true;
}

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
void MakeJob(const HostJob& j, bool resumed, N::PrinterJobPayload& p) {
    void* const printer = j.printer;
    p = N::PrinterJobPayload{};
    p.printerEid = j.eid;
    p.job = j.job;
    const std::wstring name = Str(printer, L"meshName");
    p.nameLen = PutText(p.name, PM::ToUtf8(name));
    p.hash = PM::ModelHash(name);
    FVector centre{}, half{};
    if (void* const mesh = Get<void*>(printer, L"mesh", nullptr)) {
        if (ReadLocalBounds(mesh, centre, half)) {
            p.half[0] = Cm16(half.X); p.half[1] = Cm16(half.Y); p.half[2] = Cm16(half.Z);
            p.centre[0] = Cm16(centre.X); p.centre[1] = Cm16(centre.Y); p.centre[2] = Cm16(centre.Z);
        }
        const FVector loc = E::GetComponentRelativeLocation(mesh);
        const FRotator rot = E::GetComponentRelativeRotation(mesh);
        p.meshLoc[0] = loc.X; p.meshLoc[1] = loc.Y; p.meshLoc[2] = loc.Z;
        p.meshRot[0] = rot.Pitch; p.meshRot[1] = rot.Yaw; p.meshRot[2] = rot.Roll;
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
    p.step = Get<int32_t>(printer, L"step", 0);
}

// Every running job's latest row, as one body of the stream. Nothing runs, nothing is sent.
void Publish() {
    N::Session* const s = Live();
    if (!s || g_jobs.empty()) return;
    N::PrinterProgressBody body{};
    for (const auto& [printer, j] : g_jobs) {
        if (body.count >= N::kMaxPrinterRows) {
            if (!g_rowsDropped++)
                UE_LOGW("printer_sync: more than %d printers run -- the rest send no progress", N::kMaxPrinterRows);
            break;
        }
        body.rows[body.count++] = j.row;
    }
    s->SetHostPrinterProgress(body);
}

void EndJob(std::unordered_map<void*, HostJob>::iterator it, uint8_t reason, uint32_t product) {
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
    g_jobs.erase(it);
    ++g_jobsEnded;
    Publish();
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
    ReadRow(j, j.row);
    ++g_jobsStarted;
    return &(g_jobs[printer] = j);
}

}  // namespace

namespace detail {

// The game's print has run on the host's printer: when it is printing, its job starts and every peer is told. A print that
// is already a job (the press again, the game's own no-op) starts none.
void OnPrintPost(const sg::Call& c) {
    if (!IsHost() || !c.object || g_jobs.count(c.object) || !Get<uint8_t>(c.object, L"active", 0)) return;
    const HostJob* const j = BeginJob(c.object, g_asker);
    if (!j) {
        UE_LOGW("printer_sync: a printer with no element id is printing -- its job is not sent");
        return;
    }
    N::PrinterJobPayload p{};
    MakeJob(*j, false, p);
    if (N::Session* const s = Live()) s->SendReliable(N::ReliableKind::PrinterJob, &p, sizeof(p));
    UE_LOGI("printer_sync: printer eid=%u prints '%ls' as job %u (hash %016llx, half %d,%d,%d cm, centre %d,%d,%d cm, asker %d)",
            j->eid, Str(c.object, L"meshName").c_str(), static_cast<unsigned>(j->job),
            static_cast<unsigned long long>(p.hash), p.half[0], p.half[1], p.half[2], p.centre[0], p.centre[1],
            p.centre[2], j->asker);
    Publish();
}

// The printer's tick has run: about ten times a second a running job's state goes out.
void OnTickPost(const sg::Call& c) {
    if (g_jobs.empty() || !IsHost()) return;
    const auto it = g_jobs.find(c.object);
    if (it == g_jobs.end()) return;
    const double now = NowMs();
    if (now < it->second.nextAt) return;
    it->second.nextAt = now + kSampleMs;
    ++it->second.seq;
    ReadRow(it->second, it->second.row);
    Publish();
}

void OnFinishSpawn(void* /*context*/, void* /*sourceObject*/, void* spawnedResult) {
    if (g_jobs.empty() || !spawnedResult || !IsHost() || R::ClassOf(spawnedResult) != PrintedClass()) return;
    // Only the object a running printer's own tick spawns: the finish runs inside that tick's body.
    const sg::Active a = sg::CurrentThreadCall();
    if (!a.active || !a.name || ::_wcsicmp(a.name, L"ReceiveTick") != 0 || !g_jobs.count(a.object)) return;
    MintProduct(spawnedResult);
}

// The printer's own loadFromPrinter: its product has its model, the job is done. (The construction script's empty call of
// the object itself has the object as its caller, and ends nothing.)
void OnFromPrinterPost(const sg::Call& c) {
    if (g_jobs.empty() || !IsHost() || !c.object || !c.callerObject || !IsPrinter(c.callerObject)) return;
    const auto it = g_jobs.find(c.callerObject);
    if (it == g_jobs.end()) return;
    const ElementId product = AnnounceProduct(c.object);
    EndJob(it, N::kPrinterJobDone, product == coop::element::kInvalidId ? 0u : static_cast<uint32_t>(product));
}

void OnPrinterEnd(const coop::element::death_seam::ActorEnd& end) {
    if (g_jobs.empty() || !IsHost()) return;
    const auto it = g_jobs.find(end.actor);
    if (it != g_jobs.end() && it->second.idx == end.actorIndex) EndJob(it, N::kPrinterJobGone, 0);
}

// A job that began while no peer was connected has no record: every printer found printing is recorded now, its state
// being the live one, and the joiner is handed each job with that state as its resume fields.
void SendJobs(int slot) {
    N::Session* const s = Live();
    if (!s) return;
    if (void* const cls = OI::ClassByName(L"3dPrinterAnim_C"))
        OI::ForEachInstance(cls, [](void*, void* obj, int32_t) {
            if (obj && R::IsLive(obj) && !R::NameStartsWith(R::NameOf(obj), L"Default__") && !g_jobs.count(obj) &&
                Get<uint8_t>(obj, L"active", 0) && BeginJob(obj, -1))
                UE_LOGI("printer_sync: printer eid=%u was printing before any peer joined -- its job is recorded now",
                        static_cast<unsigned>(g_jobs[obj].eid));
        }, nullptr);
    int sent = 0;
    for (const auto& [printer, j] : g_jobs) {
        if (!R::IsLiveByIndex(j.printer, j.idx)) continue;
        N::PrinterJobPayload p{};
        MakeJob(j, true, p);
        s->SendReliableToSlot(slot, N::ReliableKind::PrinterJob, &p, sizeof(p));
        ++sent;
    }
    if (sent) UE_LOGI("printer_sync: %d running job(s) sent to joiner slot %d", sent, slot);
    Publish();
}

void ResetHostJobs() {
    UE_LOGI("printer_sync: host jobs at session end (prints run %llu, jobs started %llu ended %llu)",
            static_cast<unsigned long long>(g_printsRun), static_cast<unsigned long long>(g_jobsStarted),
            static_cast<unsigned long long>(g_jobsEnded));
    g_jobs.clear();
    g_asker = -1;
    g_printsRun = g_jobsStarted = g_jobsEnded = g_rowsDropped = 0;
}

}  // namespace detail

// The ask, judged in this order: the sender's right (the node, default granted), the printer, the name, the sender's
// reach, the sender's job still running, the printer's own, and the host's folder. The host prints what it holds.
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
    const bool sel = SelectMesh(printer, name);
    const bool ran = sel && CallNoArgs(printer, L"print");
    g_asker = -1;
    ++g_printsRun;
    const bool started = g_jobs.count(printer) != 0;
    UE_LOGI("printer_sync: slot %d's print of '%ls' on eid=%u (selected %d, ran %d, job %d)", senderSlot, name.c_str(),
            p.printerEid, sel ? 1 : 0, ran ? 1 : 0, started ? 1 : 0);
    Reply(senderSlot, p.printerEid, started ? N::kPrintReplyPrinting : N::kPrintReplyNoModel);
}

}  // namespace coop::printer_sync
