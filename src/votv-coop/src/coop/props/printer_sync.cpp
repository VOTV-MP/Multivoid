// coop/props/printer_sync.cpp -- the 3D printer lane's install, its watches, its tick and what its files share. See the
// header.

#include "coop/props/printer_sync.h"

#include "coop/element/death_seam.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/printer_models.h"
#include "printer_internal.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fstring_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/ufunction_hook.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cmath>
#include <string>
#include <vector>

namespace coop::printer_sync {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace N  = coop::net;
namespace OI = ue_wrap::object_index;
namespace PM = coop::printer_models;
namespace sg = ue_wrap::script_gate;
namespace DS = coop::element::death_seam;
namespace D  = detail;

std::atomic<N::Session*> g_session{nullptr};

UE_FACT_FN(kRowPrint, "printer_sync", L"3dPrinterAnim_C", L"print", Declared);
UE_FACT_FN(kRowSelect, "printer_sync", L"3dPrinterAnim_C", L"selectMesh", Declared);
UE_FACT_FN(kRowFinish, "printer_sync", L"3dPrinterAnim_C", L"finish", Declared);
UE_FACT_FN(kRowTick, "printer_sync", L"3dPrinterAnim_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowAction, "printer_sync", L"printedObject_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowLoad, "printer_sync", L"printedObject_C", L"load", Declared);
UE_FACT_FN(kRowFromPrinter, "printer_sync", L"printedObject_C", L"loadFromPrinter", Declared);
UE_FACT_FN(kRowFinishSpawn, "printer_sync", L"GameplayStatics", L"FinishSpawningActor", Declared);
constexpr int kTag = 0x50520001;  // 'PR' 1

void* g_printedClass = nullptr;
void* g_printerClass = nullptr;

// Every row of the lane that the gate takes by name: its pre and post, in one place, so a row is registered and settled
// with the others.
struct Watch {
    const ue_wrap::facts::Function* row;
    sg::PreFn pre;
    sg::PostFn post;
};
const Watch kWatches[] = {
    {&kRowPrint, &D::OnPrintPre, &D::OnPrintPost},
    {&kRowSelect, &D::OnSelectPre, nullptr},
    {&kRowFinish, &D::OnFinishPre, nullptr},
    {&kRowTick, &D::OnTickPre, &D::OnTickPost},
    {&kRowAction, &D::OnActionPre, &D::OnActionPost},
    {&kRowLoad, &D::OnLoadPre, &D::OnLoadPost},
    {&kRowFromPrinter, nullptr, &D::OnFromPrinterPost},
};
constexpr int kWatchCount = static_cast<int>(sizeof(kWatches) / sizeof(kWatches[0]));

bool g_watchesRegistered = false, g_watchesSettled = false, g_finishHooked = false, g_endSubscribed = false,
     g_printedEndSubscribed = false;

// Registers every row once, and settles them: the gate resolves a name watch's names on the game thread, so this is driven
// from the load window's install until every row is live or dead for good. The rows read the role and the session at
// each call, so a session's end restores nothing.
void SettleWatches() {
    if (g_watchesSettled) return;
    if (!g_watchesRegistered) {
        g_watchesRegistered = true;
        int refused = 0;
        for (const Watch& w : kWatches)
            if (!sg::WatchName(*w.row, kTag, w.pre, w.post)) ++refused;
        if (refused) {
            g_watchesSettled = true;
            UE_LOGE("printer_sync: the gate took %d of %d watches -- a print stays its machine's", kWatchCount - refused,
                    kWatchCount);
            return;
        }
    }
    sg::ResolvePendingNames();
    for (const Watch& w : kWatches)
        if (!sg::NameWatchSettled(*w.row, kTag)) return;
    g_watchesSettled = true;
    int live = 0;
    for (const Watch& w : kWatches) live += sg::NameWatchLive(*w.row, kTag) ? 1 : 0;
    UE_LOGI("printer_sync: watches settled (%d of %d live)", live, kWatchCount);
}

// The Func patch on the finish of a spawn, the seam a printer's product is minted at (host_spawn_watcher's seam). Every
// Blueprint spawn passes it, so it is installed DISARMED and armed only while a host job runs (ufunction_hook.h's shape for a
// native every Blueprint calls). Only the host's has a use for it.
void* g_finishFn = nullptr;
int g_finishTries = 0;
constexpr int kFinishTries = 600;  // GameplayStatics is resident from boot: a miss for ten seconds of ticks is a real one

void EnsureFinishHook() {
    if (g_finishHooked || g_finishTries >= kFinishTries) return;
    const ue_wrap::facts::Resolved fn = ue_wrap::facts::Resolve(kRowFinishSpawn);
    if (!fn) {  // GameplayStatics not resolved yet: the next tick asks again, a bounded number of times
        if (++g_finishTries == kFinishTries)
            UE_LOGE("printer_sync: FinishSpawningActor did not resolve in %d ticks -- a printer's product is minted at its load",
                    kFinishTries);
        return;
    }
    g_finishHooked = true;
    const bool taken = ue_wrap::ufunction_hook::InstallPostHook(fn, &D::OnFinishSpawn, D::HostJobsRunning());
    if (taken) g_finishFn = fn.Fn();
    UE_LOGI("printer_sync: FinishSpawningActor Func-patched for a printer's product: %d", taken ? 1 : 0);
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

namespace detail {

N::Session* Running() {
    N::Session* s = g_session.load(std::memory_order_acquire);
    return (s && s->running()) ? s : nullptr;
}
N::Session* Live() {
    N::Session* s = Running();
    return (s && s->connected()) ? s : nullptr;
}
bool IsHost() { N::Session* s = Running(); return s && s->role() == N::Role::Host; }
bool IsClient() { N::Session* s = Running(); return s && s->role() == N::Role::Client; }

void ArmFinishHook(bool on) {
    if (g_finishFn) ue_wrap::ufunction_hook::SetArmed(g_finishFn, &OnFinishSpawn, on);
}

void* PrintedClass() {
    if (!g_printedClass || !R::IsLive(g_printedClass)) g_printedClass = OI::ClassByName(L"printedObject_C");
    return g_printedClass;
}
bool IsPrinter(void* actor) {
    if (!g_printerClass || !R::IsLive(g_printerClass)) g_printerClass = OI::ClassByName(L"3dPrinterAnim_C");
    return actor && g_printerClass && R::ClassOf(actor) == g_printerClass;
}

std::vector<void*> AllPrinted() {
    std::vector<void*> out;
    if (void* const c = PrintedClass())
        OI::ForEachInstance(c, [](void* ctx, void* obj, int32_t) {
            if (obj && R::IsLive(obj) && !R::NameStartsWith(R::NameOf(obj), L"Default__"))
                static_cast<std::vector<void*>*>(ctx)->push_back(obj);
        }, &out);
    return out;
}

std::wstring KeyOf(void* obj) {
    const R::FName k = Get<R::FName>(obj, L"key", R::FName{0, 0});
    if (k.ComparisonIndex == 0) return {};
    std::wstring s = R::ToString(k);
    return s == L"None" ? std::wstring() : s;
}

bool CallNoArgs(void* obj, const wchar_t* fn) {
    void* const f = obj ? R::FindDispatchFunctionCached(R::ClassOf(obj), fn) : nullptr;
    ue_wrap::ParamFrame frame(f);
    return f && frame.valid() && ue_wrap::Call(obj, frame);
}

coop::element::ElementId EidOf(void* actor) {
    return actor ? coop::element::Registry::Get().EidForActor(actor) : coop::element::kInvalidId;
}
void* ActorOf(uint32_t eid) {
    coop::element::Element* el = coop::element::Registry::Get().Get(static_cast<coop::element::ElementId>(eid));
    void* const a = el ? el->GetActor() : nullptr;
    return (a && R::IsLiveByIndex(a, el->GetInternalIdx())) ? a : nullptr;
}

bool SelectMesh(void* printer, const std::wstring& name) {
    void* const fn = printer ? R::FindDispatchFunctionCached(R::ClassOf(printer), L"selectMesh") : nullptr;
    ue_wrap::ParamFrame f(fn);
    uint8_t buf[16] = {};
    Ours ours;
    return fn && f.valid() && ue_wrap::fstring_utils::MintFString(name, buf) && f.SetRaw(L"meshName", buf, sizeof(buf)) &&
           ue_wrap::Call(printer, f);
}

std::wstring TextOf(const char* s, uint8_t len, size_t max) { return PM::FromUtf8(s, len <= max ? len : max); }

bool InReach(int slot, void* actor) {
    coop::RemotePlayer* rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(slot));
    ue_wrap::FVector p{}, a{};
    if (!rp || !rp->valid() || !rp->TryGetLocation(p) || !E::TryGetActorLocation(actor, a)) return false;
    const float x = p.X - a.X, y = p.Y - a.Y, z = p.Z - a.Z;
    return x * x + y * y + z * z <= kReachCm * kReachCm;
}

int16_t Cm16(float v) {
    const float r = std::round(v);
    return static_cast<int16_t>(r < -32768.f ? -32768.f : (r > 32767.f ? 32767.f : r));
}

// The layout of a procedural mesh's `LocalBounds`, resolved once per class: UProceduralMeshComponent keeps the box under
// that name, and the struct's own member names say which box it is (an FBox's Min and Max, or an FBoxSphereBounds' Origin
// and BoxExtent), so the read follows them.
struct BoundsLayout {
    void* cls = nullptr;
    int32_t base = -1, a = -1, b = -1, valid = -1;
    bool minMax = false;
};

bool ReadLocalBounds(void* comp, ue_wrap::FVector& centre, ue_wrap::FVector& half) {
    using ue_wrap::FVector;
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
        if (!said)
            UE_LOGW("printer_sync: a procedural mesh reflects no readable LocalBounds -- a job and an object go out with "
                    "no bounds");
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

}  // namespace detail

// The session, and the gate's rows: called from the load window's install (coop/session/subsystems), so a joiner's save
// load and begin play are watched.
void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    SettleWatches();
}

void Tick() {
    N::Session* s = D::Running();
    if (!s) return;
    SettleWatches();
    EnsureEndSubscribed();
    if (s->role() == N::Role::Host) {
        EnsureFinishHook();
        D::HostObjectsTick();
    } else {
        D::ClientJobTick();
    }
}

void SendJoin(int slot) {
    if (!D::IsHost()) return;
    D::SendObjects(slot);
    D::SendJobs(slot);
}

void OnDisconnect() {
    D::ResetHostObjects();
    D::ResetHostJobs();
    D::ResetClientObjects();
    D::ResetClientJobs();
}

}  // namespace coop::printer_sync
