// coop/props/printer_sync.cpp -- the 3D printer lane's install, its watches and its tick. See the header.

#include "coop/props/printer_sync.h"

#include "coop/element/death_seam.h"
#include "coop/net/session.h"
#include "coop/printer_model/printer_model.h"
#include "coop/props/printer_models.h"
#include "printer_internal.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/devices/asset_folder_scope.h"
#include "ue_wrap/facts/function_row.h"

namespace coop::printer_sync {
namespace {

namespace N  = coop::net;
namespace PM = coop::printer_models;
namespace sg = ue_wrap::script_gate;
namespace DS = coop::element::death_seam;
namespace D  = detail;

UE_FACT_FN(kRowPrint, "printer_sync", L"3dPrinterAnim_C", L"print", Declared);
UE_FACT_FN(kRowSelect, "printer_sync", L"3dPrinterAnim_C", L"selectMesh", Declared);
UE_FACT_FN(kRowFinish, "printer_sync", L"3dPrinterAnim_C", L"finish", Declared);
UE_FACT_FN(kRowTick, "printer_sync", L"3dPrinterAnim_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowAction, "printer_sync", L"printedObject_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowLoad, "printer_sync", L"printedObject_C", L"load", Declared);
UE_FACT_FN(kRowFromPrinter, "printer_sync", L"printedObject_C", L"loadFromPrinter", Declared);
constexpr int kTag = 0x50520001;  // 'PR' 1

// Every row of the lane that the gate takes by name: its pre and post, in one place, so a row is registered and settled
// with the others.
struct Watch {
    const ue_wrap::facts::Function* row;
    sg::PreFn pre;
    sg::PostFn post;
};
const Watch kWatches[] = {
    {&kRowPrint, &D::OnPrintPre, &D::OnPrintPost},
    {&kRowSelect, &D::OnSelectPre, &D::OnSelectPost},
    {&kRowFinish, &D::OnFinishPre, nullptr},
    {&kRowTick, &D::OnTickPre, &D::OnTickPost},
    {&kRowAction, &D::OnActionPre, &D::OnActionPost},
    {&kRowLoad, &D::OnLoadPre, &D::OnLoadPost},
    {&kRowFromPrinter, nullptr, &D::OnFromPrinterPost},
};
constexpr int kWatchCount = static_cast<int>(sizeof(kWatches) / sizeof(kWatches[0]));

bool g_watchesTried = false, g_endSubscribed = false, g_printedEndSubscribed = false;

// Registers every row once. The rows read the role and the session at each call, so a session's end restores nothing.
void RegisterWatches() {
    if (g_watchesTried) return;
    g_watchesTried = true;
    // A refusal is final for this game build: one attempt, the outcome said once.
    int refused = 0;
    for (const Watch& w : kWatches)
        if (!sg::WatchName(*w.row, kTag, w.pre, w.post)) ++refused;
    if (refused)
        UE_LOGE("printer_sync: the gate took %d of %d watches -- a print stays its machine's", kWatchCount - refused,
                kWatchCount);
    else
        UE_LOGI("printer_sync: %d watches registered", kWatchCount);
}

// A printer's end of play ends its job, and a printed object's is told to every peer. The class names resolve through the
// engine, so each is asked until it does.
void EnsureEndSubscribed() {
    if (g_endSubscribed && g_printedEndSubscribed) return;
    if (!DS::Install()) return;
    if (!g_endSubscribed) g_endSubscribed = DS::SubscribeClass(L"3dPrinterAnim_C", &D::OnPrinterEnd);
    if (!g_printedEndSubscribed) g_printedEndSubscribed = DS::SubscribeClass(L"printedObject_C", &D::OnPrintedEnd);
}

}  // namespace

bool IsPrintedObject(void* actor) {
    void* const cls = actor ? D::PrintedClass() : nullptr;
    return cls && ue_wrap::reflection::ClassOf(actor) == cls;
}

// The session, and the gate's rows: called from the load window's install (coop/session/subsystems), so a joiner's save
// load and begin play are watched.
void Install(coop::net::Session* session) {
    D::SetSession(session);
    RegisterWatches();
    coop::printer_model::SetOwnFolder(&PM::ModelDir);
    coop::printer_model::OnStandingChange(&D::NoteStanding);
    coop::printer_model::OnStandingChange(&D::MarkMirrors);
}

void Tick() {
    N::Session* s = D::Running();
    if (!s) return;
    EnsureEndSubscribed();
    if (s->role() == N::Role::Host) {
        D::EnsureFinishHook();
        D::HostObjectsTick();
    } else {
        D::ClientJobTick();
        D::CopiesTick(D::MirrorsDue() ? &D::RebuildDueMirror : nullptr);
    }
}

void SendJoin(int slot) {
    if (!D::IsHost()) return;
    coop::printer_model::SendRows(slot);  // the files made of the models, ahead of what names them
    D::SendObjects(slot);
    D::SendJobs(slot);
}

void OnDisconnect(coop::subsystems::DisconnectEdge edge) {
    if (edge == coop::subsystems::DisconnectEdge::LastPeerLeft) return;
    // What this process read of model folders for others: none while no guest was connected.
    static uint64_t sFolders = 0, sScopes = 0;
    const uint64_t folders = coop::printer_models::FoldersRead(), scopes = ue_wrap::asset_folder_scope::ScopesOpened();
    UE_LOGI("printer_sync: at session end, model folders read %llu, asset-folder scopes opened %llu",
            static_cast<unsigned long long>(folders - sFolders), static_cast<unsigned long long>(scopes - sScopes));
    sFolders = folders;
    sScopes = scopes;
    D::ResetHostObjects();
    D::ResetHostJobs();
    D::ResetClientObjects();
    D::ResetCopies();
    D::ResetClientJobs();
}

}  // namespace coop::printer_sync
