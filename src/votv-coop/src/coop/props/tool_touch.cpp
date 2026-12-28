// coop/props/tool_touch.cpp -- see coop/props/tool_touch.h.

#include "coop/props/tool_touch.h"

#include "coop/creatures/kerfur_entity.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/intent_bucket.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_hold.h"
#include "coop/props/toolgun_limits.h"
#include "coop/props/toolgun_sight.h"
#include "coop/requester_feedback/requester_feedback.h"
#include "coop/session/grants_sync.h"

#include "ue_wrap/actors/food.h"
#include "ue_wrap/actors/hook.h"  // ComponentByName
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/prop_gather.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_path.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/hit_result.h"
#include "ue_wrap/facts/function_row.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <string>
#include <vector>

namespace coop::tool_touch {
namespace {

namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace F  = ue_wrap::food;
namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
using ue_wrap::FVector;

UE_FACT_FN(kRowChrome, "tool_touch", L"tool_chromium_C", L"init", Declared);
UE_FACT_FN(kRowModel, "tool_touch", L"tool_modelManipulator_C", L"init", Declared);
UE_FACT_FN(kRowRipe, "tool_touch", L"tool_foodRipe_C", L"init", Declared);
UE_FACT_FN(kRowTemp, "tool_touch", L"tool_foodTemp_C", L"init", Declared);
UE_FACT_FN(kRowHandModel, "tool_touch", L"prop_modelmanipulator_C", L"playerHandUse_LMB", Declared);
enum Press : int { kChrome, kModel, kRipe, kTemp, kHandModel, kPresses };
constexpr const ue_wrap::facts::Function* kRows[kPresses] = {&kRowChrome, &kRowModel, &kRowRipe, &kRowTemp, &kRowHandModel};
constexpr int kTagBase = 0x54544300;   // 'TTC', then the press

constexpr const wchar_t* kGun = L"prop_toolgun_C";
constexpr const wchar_t* kHandTool = L"prop_modelmanipulator_C";
constexpr const wchar_t* kChromePath = L"/Game/test/inst_spec2_dyn.inst_spec2_dyn";
constexpr uint64_t kMendMs = 1000;
constexpr size_t kMaxTouches = 1024;
constexpr int32_t kMaxSlots = 32;        // a component's materials
constexpr float kMostKelvin = 10000.f;
constexpr float kMostRipe = 1.0e6f;
constexpr int kMostTries = 5;            // a touch that does not take is let be

struct Touch {
    N::ToolTouchPayload p{};
    ue_wrap::CachedObjRef on;   // the copy it was made on
    int tries = 0;
};

N::Session* g_session = nullptr;
std::vector<Touch> g_touches;   // in the order they were made: a chrome goes over the mesh before it
N::IntentBucket g_buckets[N::kMaxPeers];
bool g_ownHeld = false;         // HOST: its own press, read before the body ran
N::ToolTouchPayload g_own{};
ue_wrap::CachedObjRef g_ownOn;

N::Session* Live(N::Role role) { return g_session && g_session->running() && g_session->role() == role ? g_session : nullptr; }

template <size_t Cap>
bool PutText(char (&to)[Cap], const std::wstring& s) {
    if (s.empty() || s.size() >= Cap) return false;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] < 0x21 || s[i] > 0x7E) return false;
        to[i] = static_cast<char>(s[i]);
    }
    return true;
}
template <size_t Cap>
bool ReadText(const char (&from)[Cap], std::wstring& out) {
    out.clear();
    for (const char c : from) {
        if (!c) return !out.empty();
        if (c < 0x21 || c > 0x7E) return false;
        out.push_back(static_cast<wchar_t>(c));
    }
    return false;   // no end
}

void* RefAt(void* obj, const wchar_t* name) {
    const int32_t off = obj ? R::FindPropertyOffset(R::ClassOf(obj), name) : -1;
    void* v = nullptr;
    if (off >= 0) std::memcpy(&v, static_cast<const uint8_t*>(obj) + off, sizeof(v));
    return v && R::IsLive(v) ? v : nullptr;
}
std::wstring TextAt(void* obj, const wchar_t* name) {
    const int32_t off = R::FindPropertyOffset(R::ClassOf(obj), name);
    return off >= 0 ? ue_wrap::field_io::ReadFStringAt(obj, off) : std::wstring();
}
bool FloatAt(void* obj, const wchar_t* name, float& out) {
    const int32_t off = R::FindPropertyOffset(R::ClassOf(obj), name);
    if (off >= 0) std::memcpy(&out, static_cast<const uint8_t*>(obj) + off, sizeof(out));
    return off >= 0;
}
std::wstring RowAt(void* obj, const wchar_t* name) {
    const int32_t off = R::FindPropertyOffset(R::ClassOf(obj), name);
    return off >= 0 ? R::ToString(*reinterpret_cast<const R::FName*>(static_cast<const uint8_t*>(obj) + off)) : std::wstring();
}

void* ActorOf(uint32_t eid) {
    const EL::Element* const e = EL::Registry::Get().Get(static_cast<EL::ElementId>(eid));
    return e ? e->LiveActor() : nullptr;
}

bool IsFood(uint8_t what) { return what == N::kTouchRipe || what == N::kTouchTemp; }

// A prop whose class is what it is: another row would leave its lane with a thing it does not know.
bool RowMayChange(void* prop) {
    return ue_wrap::prop::IsDescendantOfProp(R::ClassOf(prop)) && !ue_wrap::prop::IsTrashActor(prop) &&
           !ue_wrap::prop::IsTrashBitsPile(prop) && !coop::kerfur_entity::IsKerfurPropClass(R::ClassOf(prop));
}

// ---- a press, read ----

// What the press will do to which shared thing. False: nothing shared, or a press that only reads the thing (a right button).
bool ReadPress(int press, const sg::Call& c, N::ToolTouchPayload& p) {
    p = N::ToolTouchPayload{};
    const int32_t off = c.locals ? R::FindParamOffset(c.function, press == kHandModel ? L"player" : L"toolgun") : -1;
    void* from = nullptr;
    if (off >= 0) std::memcpy(&from, c.locals + off, sizeof(from));
    ue_wrap::hit_result::Hit hit;
    if (!from || !R::IsLive(from) || !ue_wrap::hit_result::ReadField(from, press == kHandModel ? L"hitResult" : L"outHit", &hit)) return false;
    if (!hit.blocking || !hit.actor || !hit.component) return false;
    int32_t rmb = -1;
    uint8_t mask = 0;
    if (press != kHandModel && press != kChrome && R::FindBoolProperty(R::ClassOf(from), L"isRMB", rmb, mask) && rmb >= 0 &&
        (static_cast<const uint8_t*>(from)[rmb] & mask) != 0)
        return false;
    const EL::ElementId eid = EL::Registry::Get().EidForActor(hit.actor);
    if (eid == EL::kInvalidId) return false;
    p.eid = static_cast<uint32_t>(eid);
    FVector eye{};
    void* const me = coop::players::Registry::Get().Local();
    if (!me || !E::ReadMainPlayerCameraLocation(me, eye)) return false;
    p.origin[0] = eye.X, p.origin[1] = eye.Y, p.origin[2] = eye.Z;
    p.hit[0] = hit.location.X, p.hit[1] = hit.location.Y, p.hit[2] = hit.location.Z;
    if (press == kRipe || press == kTemp) {
        p.what = press == kRipe ? N::kTouchRipe : N::kTouchTemp;
        return F::IsFood(hit.actor) && FloatAt(c.object, press == kRipe ? L"foodRipeness" : L"foodTemp", p.value);
    }
    p.what = press == kChrome ? N::kTouchChrome : N::kTouchMesh;
    std::wstring text;
    if (press == kModel || press == kHandModel) {
        void* const mesh = press == kHandModel ? RefAt(c.object, L"mesh") : nullptr;
        const std::wstring row = press == kModel ? TextAt(c.object, L"asProp") : mesh ? std::wstring() : RowAt(c.object, L"prop");
        if (!row.empty() && row != L"None" && ue_wrap::prop::IsDescendantOfProp(R::ClassOf(hit.actor))) {
            p.what = N::kTouchRow;
            return PutText(p.text, row);
        }
        text = press == kModel ? TextAt(c.object, L"model") : ue_wrap::object_path::Of(mesh);
        if (!PutText(p.text, text)) return false;
    }
    return R::OuterOf(hit.component) == hit.actor && PutText(p.part, R::ToString(R::NameOf(hit.component)));
}

// ---- a touch, made ----

// Every slot in the chrome's material with the texture it had, as the tool's own graph does.
bool MakeChrome(void* comp) {
    void* const chrome = ue_wrap::asset_load::LoadObjectByPath(kChromePath);
    ue_wrap::ParamFrame count(R::FindDispatchFunctionCached(R::ClassOf(comp), L"GetNumMaterials"));
    if (!chrome || !count.valid() || !ue_wrap::Call(comp, count)) return false;
    const int32_t n = (std::min)(count.Get<int32_t>(L"ReturnValue"), kMaxSlots);
    const R::FName tex = ue_wrap::fname_utils::StringToFName(L"tex");
    for (int32_t i = 0; i < n; ++i) {
        void* const had = E::CreateDynamicMaterialInstance(comp, i);
        void* const texture = had ? E::GetTextureParameterValue(had, tex) : nullptr;
        void* const now = E::CreateDynamicMaterialInstance(comp, i, chrome);
        if (!now) return false;
        if (texture) E::SetTextureParameterValue(now, L"tex", texture);
    }
    return n > 0;
}

bool MakeMesh(void* comp, const std::wstring& path) {
    void* had = nullptr;
    if ((path.rfind(L"/Game/", 0) != 0 && path.rfind(L"/Engine/", 0) != 0) || !E::ReadStaticMesh(comp, had)) return false;
    void* const mesh = ue_wrap::asset_load::LoadObjectByPath(path.c_str());
    if (!mesh || !R::NameEquals(R::NameOf(R::ClassOf(mesh)), L"StaticMesh")) return false;
    if (had == mesh) return true;
    // A component set down as static takes no mesh: the hand tool's own graph makes it movable for the change.
    return E::SetStaticMesh(comp, mesh) && E::ReadStaticMesh(comp, had) &&
           (had == mesh || (E::SetComponentMobility(comp, 2) && E::SetStaticMesh(comp, mesh)));
}

bool MakeRow(void* prop, const std::wstring& row) {
    ue_wrap::prop_gather::PropDataFlags flags;
    bool found = false;
    if (!ue_wrap::prop_gather::ReadRowFlags(row, flags, found) || !found) return false;
    const int32_t off = RowMayChange(prop) ? R::FindPropertyOffset(R::ClassOf(prop), L"name") : -1;
    if (off < 0) return false;
    const R::FName name = ue_wrap::fname_utils::StringToFName(row.c_str());
    std::memcpy(static_cast<uint8_t*>(prop) + off, &name, sizeof(name));
    return ue_wrap::component_calls::CallParamlessNamed(prop, L"init");
}

bool Make(const N::ToolTouchPayload& p, void* actor) {
    std::wstring part, text;
    if (IsFood(p.what)) {
        F::Condition now;
        if (!F::IsFood(actor) || !F::Read(actor, now)) return false;
        (p.what == N::kTouchRipe ? now.ripeness : now.temperature) = p.value;
        return F::Write(actor, now);   // the food's own lane tells it
    }
    if (p.what == N::kTouchRow) return ReadText(p.text, text) && MakeRow(actor, text);
    if (!ReadText(p.part, part)) return false;
    void* const comp = ue_wrap::hook::ComponentByName(actor, part.c_str());
    if (!comp || !R::IsLive(comp)) return false;
    return p.what == N::kTouchChrome ? MakeChrome(comp) : ReadText(p.text, text) && MakeMesh(comp, text);
}

// ---- the touches kept ----

// Keeps the touch without its ask's place; false when too many stand.
bool Keep(N::ToolTouchPayload p, void* on) {
    std::memset(p.origin, 0, sizeof(p.origin));
    std::memset(p.hit, 0, sizeof(p.hit));
    // Another row is another thing's whole look; else one of a kind on a part, and the newest is the last made.
    g_touches.erase(std::remove_if(g_touches.begin(), g_touches.end(),
                                   [&](const Touch& t) {
                                       return t.p.eid == p.eid && (p.what == N::kTouchRow ||
                                                                   (t.p.what == p.what && std::memcmp(t.p.part, p.part, sizeof(p.part)) == 0));
                                   }),
                    g_touches.end());
    if (g_touches.size() >= kMaxTouches) return false;
    Touch t;
    t.p = p;
    if (on) t.on.Set(on);
    g_touches.push_back(t);
    return true;
}

// A thing that ended takes its touches with it: its number may be another's next.
void DropEnded() {
    g_touches.erase(std::remove_if(g_touches.begin(), g_touches.end(),
                                   [](const Touch& t) { return t.on.Raw() && !EL::Registry::Get().Get(static_cast<EL::ElementId>(t.p.eid)); }),
                    g_touches.end());
}

// A copy that came after the word, or came anew, is touched as the host's was.
void Mend() {
    for (Touch& t : g_touches) {
        void* const actor = ActorOf(t.p.eid);
        if (!actor || t.on.Is(actor) || t.tries >= kMostTries) continue;
        ++t.tries;
        if (!Make(t.p, actor)) continue;
        t.on.Set(actor);
        t.tries = 0;
        UE_LOGI("tool_touch: touch %u made on element %u here", static_cast<unsigned>(t.p.what), t.p.eid);
    }
}

void Tell(int slot, const N::ToolTouchPayload& p) {
    if (slot < 0) g_session->SendReliable(N::ReliableKind::ToolTouch, &p, sizeof(p));
    else g_session->SendReliableToSlot(slot, N::ReliableKind::ToolTouch, &p, sizeof(p));
}

// ---- the presses ----

sg::Verdict OnPre(const sg::Call& c) {
    const int press = c.tag - kTagBase;
    N::ToolTouchPayload p;
    g_ownHeld = false;
    if (press < 0 || press >= kPresses || !c.object || !g_session || !g_session->connected() || !ReadPress(press, c, p)) return sg::Verdict::Run;
    if (Live(N::Role::Host)) {
        g_own = p;
        g_ownOn.Set(ActorOf(p.eid));
        g_ownHeld = true;
        return sg::Verdict::Run;
    }
    if (!Live(N::Role::Client)) return sg::Verdict::Run;
    const bool sent = g_session->SendReliable(N::ReliableKind::ToolTouch, &p, sizeof(p));
    UE_LOGI("tool_touch: CLIENT touch %u of element %u asked of the host (sent=%d)", static_cast<unsigned>(p.what), p.eid, sent ? 1 : 0);
    if (IsFood(p.what)) return sg::Verdict::Run;
    if (press != kHandModel) E::DestroyActor(c.object);   // the body's own end would have done it
    return sg::Verdict::Cancel;
}

void OnPost(const sg::Call&) {
    if (!g_ownHeld) return;
    g_ownHeld = false;
    void* const on = g_ownOn.Get();
    if (!on || !Live(N::Role::Host) || IsFood(g_own.what)) return;
    if (Keep(g_own, on)) Tell(-1, g_touches.back().p);
}

const char* Refusal(uint8_t slot, const N::ToolTouchPayload& p, void*& actor) {
    const auto within = [](const float (&v)[3]) {
        return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]) && std::fabs(v[0]) <= N::kMaxCoord &&
               std::fabs(v[1]) <= N::kMaxCoord && std::fabs(v[2]) <= N::kMaxCoord;
    };
    if (!g_buckets[slot].Take(coop::toolgun_limits::kBudget, N::NowMs())) return "too fast";
    if (p.what < N::kTouchChrome || p.what > N::kTouchTemp || p.pad[0] || p.pad[1] || p.pad[2] || !within(p.origin) || !within(p.hit) ||
        !std::isfinite(p.value))
        return "malformed";
    if (p.what == N::kTouchTemp && (p.value < 0.f || p.value > kMostKelvin)) return "no temperature";
    if (p.what == N::kTouchRipe && std::fabs(p.value) > kMostRipe) return "no ripeness";
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(slot);
    FVector eye{};
    if (!g_session->IsSlotWorldReady(slot) || coop::players::Registry::Get().LifeOf(slot) != coop::players::PuppetLife::Alive || !rp ||
        !rp->valid() || !rp->HasPose() || !rp->TryGetEyePosition(eye))
        return "no living body";
    coop::hand_item::ApplyOwedNow(*g_session, slot);
    const bool gun = coop::hand_item::HeldClassIs(slot, kGun);
    const bool hand = (p.what == N::kTouchMesh || p.what == N::kTouchRow) && coop::hand_item::HeldClassIs(slot, kHandTool);
    if (!gun && !hand) return "not the tool in its hand";
    if (gun && !coop::session::grants_sync::MayHold(slot, coop::permissions::grants::Projected::SandboxMenu)) return "no right to the Sandbox menu";
    actor = ActorOf(p.eid);
    if (!actor) return "no live element";
    if (coop::prop_hold::HeldByOther(actor, slot)) return "held by another";
    const coop::toolgun_sight::SightResult s = coop::toolgun_sight::JudgeToolgunSight(
        rp->GetActor(), actor, FVector{p.origin[0], p.origin[1], p.origin[2]}, FVector{p.hit[0], p.hit[1], p.hit[2]}, eye);
    return s.ok ? nullptr : s.why;
}

void OnAsk(uint8_t slot, const N::ToolTouchPayload& p) {
    void* actor = nullptr;
    const char* why = Refusal(slot, p, actor);
    if (!why && !Make(p, actor)) why = "it did not take here";
    if (why) {
        UE_LOGW("tool_touch: HOST slot %u's touch %u of element %u refused -- %s", static_cast<unsigned>(slot),
                static_cast<unsigned>(p.what), p.eid, why);
        return coop::requester_feedback::Deny(*g_session, slot);
    }
    UE_LOGI("tool_touch: HOST slot %u's touch %u of element %u made", static_cast<unsigned>(slot), static_cast<unsigned>(p.what), p.eid);
    if (IsFood(p.what)) return;
    if (Keep(p, actor)) Tell(-1, g_touches.back().p);
}

}  // namespace

void Install(N::Session* session) {
    g_session = session;
    static bool s_watched = false;
    if (s_watched) return;
    s_watched = true;
    for (int i = 0; i < kPresses; ++i)
        if (!sg::WatchName(*kRows[i], kTagBase + i, &OnPre, &OnPost))
            UE_LOGE("tool_touch: watch %d was refused -- that tool changes its player's own copy alone", i);
}

void Tick() {
    static uint64_t s_next = 0;
    const uint64_t now = N::NowMs();
    if (g_touches.empty() || now < s_next || !g_session || !g_session->connected()) return;
    s_next = now + kMendMs;
    DropEnded();
    Mend();
}

void OnMsg(int senderSlot, const N::ToolTouchPayload& p) {
    if (Live(N::Role::Host)) {
        if (senderSlot >= 1 && senderSlot < N::kMaxPeers) OnAsk(static_cast<uint8_t>(senderSlot), p);
        return;
    }
    if (!Live(N::Role::Client) || senderSlot != 0 || p.what < N::kTouchChrome || p.what > N::kTouchRow) return;
    if (Keep(p, nullptr)) Mend();
}

void SendJoin(int slot) {
    if (!Live(N::Role::Host) || slot < 1 || slot >= N::kMaxPeers) return;
    g_buckets[slot].Reset();
    DropEnded();
    for (const Touch& t : g_touches) Tell(slot, t.p);
}

void OnDisconnect() {
    g_touches.clear();
    g_ownHeld = false;
}

size_t Standing() {
    size_t n = 0;
    for (const Touch& t : g_touches) n += t.on.Raw() && t.on.Is(ActorOf(t.p.eid)) ? 1 : 0;
    return n;
}

}  // namespace coop::tool_touch
