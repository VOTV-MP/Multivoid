// coop/dev/pile_take_drill_reads.cpp -- what the drill reads off the world and the player's hands, the births around one
// call, and the game's own verbs by reflection. See coop/dev/pile_take_drill.h.

#include "pile_take_drill_detail.h"

#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/props/prop_act_port_dev.h"
#include "coop/props/prop_act_request.h"
#include "coop/world/cover_sync.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflected_offset.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_physics.h"
#include "ue_wrap/engine/hit_result.h"

#include <cmath>

namespace coop::dev::pile_take_drill::detail {
namespace {

namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;
namespace OI = ue_wrap::object_index;
namespace UP = ue_wrap::prop;

constexpr float kDegToRad = 3.14159265f / 180.f;
constexpr float kAimAheadCm = 120.f;

struct Raw {
    void* obj;
    int32_t idx;
};
std::vector<Raw> g_born;
void* g_actorClass = nullptr;
bool g_listening = false;

void OnCreated(void*, void* obj, void* cls, int32_t index) {
    if (g_actorClass && UP::WalksToBase(cls, g_actorClass)) g_born.push_back({obj, index});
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

void CollectPile(void* ctx, void* obj, int32_t) {
    if (obj && R::IsLive(obj) && !R::NameStartsWith(R::NameOf(obj), L"Default__"))
        static_cast<std::vector<void*>*>(ctx)->push_back(obj);
}

const char* const kActReasonNames[] = {"granted", "gone", "wrong family", "held", "out of reach", "queue full", "dead"};
const char* const kCoverReasonNames[] = {"ok", "out of reach", "busy", "already", "not held", "no station", "rate"};

}  // namespace

Refusals MarkRefusals() {
    static_assert(coop::net::kPropActReasons == 7);
    Refusals r;
    const coop::prop_act_kit::dev::Seen seen = coop::prop_act_kit::dev::Read();
    r.answered = seen.replies - seen.granted;
    for (uint8_t i = 1; i < 7; ++i) {
        r.act[i] = coop::prop_act_request::dev::RefusedCount(static_cast<coop::net::PropActReason>(i));
        r.cover[i] = coop::cover_sync::AnswersSeen(i);
    }
    return r;
}

const char* RefusedSince(const Refusals& at) {
    const Refusals now = MarkRefusals();
    if (TheArm() == Arm::Plate) {   // the cover's asks have their own answers
        for (uint8_t i = 1; i < 7; ++i)
            if (now.cover[i] != at.cover[i]) return kCoverReasonNames[i];
        return nullptr;
    }
    if (now.answered == at.answered) return nullptr;
    for (uint8_t i = 1; i < 7; ++i)
        if (now.act[i] != at.act[i]) return kActReasonNames[i];
    return "no reason";
}

uint32_t EidOf(void* actor) {
    if (!actor) return 0u;
    const coop::element::ElementId eid = coop::element::Registry::Get().EidForActor(actor);
    return eid == coop::element::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}

void* LiveProp(uint32_t eid) {
    return eid ? coop::element::LivePropActor(static_cast<coop::element::ElementId>(eid)) : nullptr;
}

bool IsHostEid(uint32_t eid) {
    return coop::element::Registry::IsAllowedHostAllocatedEid(static_cast<coop::element::ElementId>(eid));
}

float Dist(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

std::vector<void*> LivePiles() {
    std::vector<void*> piles;
    if (void* const cls = UP::TrashBitsPileClass()) OI::ForEachInstanceOfKind(cls, &CollectPile, &piles);
    return piles;
}

void* PileNear(const ue_wrap::FVector& at, float cm) {
    void* best = nullptr;
    float bestCm = cm;
    for (void* p : LivePiles()) {
        ue_wrap::FVector where{};
        if (!E::TryGetActorLocation(p, where)) continue;
        const float d = Dist(at, where);
        if (d <= bestCm) {
            best = p;
            bestCm = d;
        }
    }
    return best;
}

bool ReadIntOf(void* obj, const wchar_t* name, int& out) {
    const int32_t off = obj && R::IsLive(obj) ? R::FindPropertyOffset(R::ClassOf(obj), name) : -1;
    if (off < 0) return false;
    out = *reinterpret_cast<const int32_t*>(static_cast<const char*>(obj) + off);
    return true;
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

void EndBirths(std::vector<ue_wrap::CachedObjRef>& out) {
    out.clear();
    if (!g_listening) return;
    OI::DrainAll();
    OI::RemoveListener(kBirths);
    g_listening = false;
    for (const Raw& b : g_born) {
        if (!R::IsLiveByIndex(b.obj, b.idx) || R::NameStartsWith(R::NameOf(b.obj), L"Default__")) continue;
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
    out.grabLen = gs.grabLen;
    return true;
}

float HoldGap(void* player, void* actor, float& ofOrigin) {
    Hands h;
    ue_wrap::FVector cam{}, at{}, mass{};
    if (!actor || !ReadHands(player, h) || !E::ReadMainPlayerCameraLocation(player, cam) || !E::TryGetActorLocation(actor, at) ||
        !E::GetComponentCenterOfMass(E::RootComponentOf(actor), mass))
        return -1.f;
    const ue_wrap::FVector hold = Ahead(cam, E::GetCameraRotation(), h.grabLen);
    ofOrigin = Dist(at, hold);
    return Dist(mass, hold);
}

bool Gripped(void* player, void* piece) {
    const int32_t off = ue_wrap::reflected_offset::MainPlayer_grabbing_component();
    void* const root = piece ? E::RootComponentOf(piece) : nullptr;
    return player && root && off >= 0 && *reinterpret_cast<void**>(static_cast<uint8_t*>(player) + off) == root;
}

// Without isLookingAt the game's pickupObject names the piece in grabbing_actor and returns before its grip.
bool SetLooking(void* player) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!player || !R::FindBoolProperty(R::ClassOf(player), L"isLookingAt", off, mask)) return false;
    *(static_cast<uint8_t*>(player) + off) |= mask;
    return true;
}

bool CallPlayerGrabbed(void* pile, void* player) {
    if (!SetLooking(player)) return false;
    ue_wrap::ParamFrame f(Function(pile, L"playerGrabbed"));
    const ue_wrap::FVector at = Ahead(E::GetCameraLocation(), E::GetCameraRotation(), kAimAheadCm);
    if (!f.valid() || !f.Set<void*>(L"player", player) ||
        !ue_wrap::hit_result::Write(f, L"hitResult", pile, nullptr, at))   // the take reads the hit's place alone
        return false;
    return ue_wrap::Call(pile, f);
}

bool CallBroomed(void* pile, const ue_wrap::FVector& at) {
    ue_wrap::ParamFrame f(Function(pile, L"broomed"));
    return f.valid() && f.Set<ue_wrap::FVector>(L"location", at) && ue_wrap::Call(pile, f);
}

bool PressE(void* target, void* player) {
    ue_wrap::ParamFrame f(Function(target, L"actionOptionIndex"));
    return player && f.valid() && f.Set<void*>(L"player", player) && f.Set<uint8_t>(L"action", uint8_t{4}) &&
           ue_wrap::Call(target, f);
}

bool SetDeskLook(void* desk, int plate) {
    const int32_t off = desk ? R::FindPropertyOffset(R::ClassOf(desk), L"lookingAtPanel") : -1;
    if (off < 0) return false;
    *reinterpret_cast<int32_t*>(static_cast<char*>(desk) + off) = plate;
    return true;
}

}  // namespace coop::dev::pile_take_drill::detail
