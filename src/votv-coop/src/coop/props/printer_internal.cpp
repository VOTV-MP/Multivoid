// coop/props/printer_internal.cpp -- what the 3D printer lane's files share and no one of them owns: the session and the
// role, the lane's classes, and the small reads and calls on a printer and its printed objects. See printer_internal.h.

#include "printer_internal.h"

#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fstring_utils.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/engine/engine.h"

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

std::atomic<N::Session*> g_session{nullptr};

void* g_printedClass = nullptr;
void* g_printerClass = nullptr;

}  // namespace

namespace detail {

void SetSession(N::Session* session) { g_session.store(session, std::memory_order_release); }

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

void* PrintedClass() {
    if (!g_printedClass || !R::IsLive(g_printedClass)) g_printedClass = OI::ClassByName(L"printedObject_C");
    return g_printedClass;
}
bool IsPrinter(void* actor) {
    if (!g_printerClass || !R::IsLive(g_printerClass)) g_printerClass = OI::ClassByName(L"3dPrinterAnim_C");
    // 3dPrinter_desktop_C has no function of its own: it is a printer, and its job is the lane's like the base's.
    return actor && g_printerClass && R::IsDescendantOfAny(R::ClassOf(actor), &g_printerClass, 1, 8);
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

}  // namespace detail

}  // namespace coop::printer_sync
