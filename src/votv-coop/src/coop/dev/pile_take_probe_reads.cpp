// coop/dev/pile_take_probe_reads.cpp -- what the probe reads off a pile, a born piece and the player's hands, the births
// around one call, and the game's own verbs by reflection. See coop/dev/pile_take_probe.h.

#include "pile_take_probe_detail.h"

#include "coop/dev/director/aimed_grab.h"
#include "coop/element/registry.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/hit_result.h"

#include <cmath>

namespace coop::dev::pile_take_probe::detail {
namespace {

namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;
namespace OI = ue_wrap::object_index;
namespace UP = ue_wrap::prop;

constexpr float kDegToRad = 3.14159265f / 180.f;

struct Raw {
    void* obj;
    void* cls;
    int32_t idx;
};
std::vector<Raw> g_born;
void* g_actorClass = nullptr;
bool g_listening = false;

void OnCreated(void*, void* obj, void* cls, int32_t index) {
    if (g_actorClass && UP::WalksToBase(cls, g_actorClass)) g_born.push_back({obj, cls, index});
}
void OnDeleted(void*, void*, void*, int32_t) {}

constexpr OI::Listener kBirths{nullptr, &OnCreated, &OnDeleted};

ue_wrap::FVector Ahead(const ue_wrap::FVector& from, const ue_wrap::FRotator& rot, float cm) {
    const float pitch = rot.Pitch * kDegToRad, yaw = rot.Yaw * kDegToRad;
    return ue_wrap::FVector{from.X + std::cos(pitch) * std::cos(yaw) * cm, from.Y + std::cos(pitch) * std::sin(yaw) * cm,
                            from.Z + std::sin(pitch) * cm};
}

void* Function(void* obj, const wchar_t* name) {
    return obj && R::IsLive(obj) ? R::FindDispatchFunctionCached(R::ClassOf(obj), name) : nullptr;
}

}  // namespace

std::wstring PileKey(void* pile) {
    std::wstring key = UP::GetInteractableKeyString(pile);
    if (key == L"None") return std::wstring();
    if (key.size() > 31) key.resize(31);
    return key;
}

std::wstring ClassOrNone(void* obj) {
    return obj && R::IsLive(obj) ? R::ClassNameOf(obj) : std::wstring(L"none");
}

std::wstring PieceText(void* actor) {
    if (!actor || !R::IsLive(actor)) return L"none";
    std::wstring row = UP::IsDescendantOfProp(actor) ? UP::GetPropNameString(actor) : std::wstring();
    if (row.empty()) row = L"-";
    std::wstring out = L"class=";
    out += R::ClassNameOf(actor);
    out += L" name=";
    out += row;
    out += E::IsActorRootSimulatingPhysics(actor) ? L" simulates=1" : L" simulates=0";
    return out;
}

uint32_t EidOf(void* actor) {
    if (!actor) return 0u;
    const coop::element::ElementId eid = coop::element::Registry::Get().EidForActor(actor);
    return eid == coop::element::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}

std::wstring EidText(uint32_t eid) {
    if (!eid) return L"eid=none";
    const auto id = static_cast<coop::element::ElementId>(eid);
    std::wstring out = L"eid=" + std::to_wstring(eid);
    if (coop::element::Registry::IsAllowedPeerAllocatedEid(id)) out += L" (peer range)";
    else if (coop::element::Registry::IsAllowedHostAllocatedEid(id)) out += L" (host range)";
    else out += L" (neither range)";
    return out;
}

std::wstring ProbeWireText(const char* data, int len, int cap) {
    if (len > cap) len = cap;
    std::wstring out;
    for (int i = 0; i < len; ++i) out.push_back(static_cast<wchar_t>(static_cast<unsigned char>(data[i])));
    return out;
}

bool BeginBirths() {
    g_born.clear();
    g_listening = false;
    if (!g_actorClass) g_actorClass = OI::ClassByName(L"Actor");
    // Drained first, so a birth before the call is not heard.
    if (!g_actorClass || OI::DrainAll() == SIZE_MAX) return false;
    g_listening = OI::AddListener(kBirths);
    return g_listening;
}

void EndBirths(std::vector<ue_wrap::CachedObjRef>& out, std::vector<std::wstring>& gone) {
    out.clear();
    gone.clear();
    if (!g_listening) return;
    OI::DrainAll();
    OI::RemoveListener(kBirths);
    g_listening = false;
    for (const Raw& b : g_born) {
        if (!R::IsLiveByIndex(b.obj, b.idx)) {
            gone.push_back(R::ToString(R::NameOf(b.cls)));   // born and ended inside the call: its class outlives it
            continue;
        }
        if (R::NameStartsWith(R::NameOf(b.obj), L"Default__")) continue;
        ue_wrap::CachedObjRef ref;
        ref.Set(b.obj);
        out.push_back(ref);
    }
    g_born.clear();
}

bool ReadHands(void* player, Hands& out) {
    E::MainPlayerGrabState gs{};
    if (!E::ReadMainPlayerGrabState(player, gs)) return false;
    out.grab = gs.grabbingActor && R::IsLive(gs.grabbingActor) ? gs.grabbingActor : nullptr;
    out.hold = gs.holdingActor && R::IsLive(gs.holdingActor) ? gs.holdingActor : nullptr;
    out.grabLen = gs.grabLen;
    return true;
}

ue_wrap::FVector CameraPoint(float aheadCm) { return Ahead(E::GetCameraLocation(), E::GetCameraRotation(), aheadCm); }

float HoldGap(void* player, void* actor) {
    Hands h;
    ue_wrap::FVector cam{}, at{};
    if (!actor || !ReadHands(player, h) || !E::ReadMainPlayerCameraLocation(player, cam) || !E::TryGetActorLocation(actor, at))
        return -1.f;
    const ue_wrap::FVector hold = Ahead(cam, E::GetCameraRotation(), h.grabLen);
    const ue_wrap::FVector d{at.X - hold.X, at.Y - hold.Y, at.Z - hold.Z};
    return std::sqrt(d.X * d.X + d.Y * d.Y + d.Z * d.Z);
}

bool SetLooking(void* player) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!player || !R::FindBoolProperty(R::ClassOf(player), L"isLookingAt", off, mask)) return false;
    *(static_cast<uint8_t*>(player) + off) |= mask;
    return true;
}

bool CallPlayerGrabbed(void* pile, void* player, const ue_wrap::FVector& at) {
    ue_wrap::ParamFrame f(Function(pile, L"playerGrabbed"));
    if (!f.valid() || !f.Set<void*>(L"player", player) ||
        !ue_wrap::hit_result::Write(f, L"hitResult", pile, nullptr, at))   // the take reads the hit's place alone
        return false;
    return ue_wrap::Call(pile, f);
}

bool CallVacuumed(void* pile) {
    ue_wrap::ParamFrame f(Function(pile, L"vacuumed"));
    // The vacuum calls it with a zero location.
    return f.valid() && f.Set<ue_wrap::FVector>(L"location", ue_wrap::FVector{}) && ue_wrap::Call(pile, f);
}

bool CallPickupDirect(void* player, void* actor) {
    ue_wrap::ParamFrame f(Function(player, L"pickupObjectDirect"));
    return f.valid() && f.Set<void*>(L"actor", actor) && f.Set<void*>(L"component", nullptr) && ue_wrap::Call(player, f);
}

void ReleaseHands(void* player) {
    Hands h;
    if (!ReadHands(player, h)) return;
    if (h.grab) coop::director::CallOnPlayer(player, L"dropGrabObject");
    if (h.hold) coop::director::CallOnPlayer(player, L"throwHoldingProp");
}

}  // namespace coop::dev::pile_take_probe::detail
