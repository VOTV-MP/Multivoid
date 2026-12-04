// coop/props/wire_sync_ends.cpp -- a wire's save key and its two ends, and this peer's copy of a wire made from them.
// See coop/props/wire_sync.h.

#include "wire_sync_detail.h"

#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/player/players_registry.h"
#include "coop/props/actor_frame.h"
#include "coop/props/save_key.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/hit_result.h"

#include <cmath>
#include <cstring>
#include <unordered_map>

namespace coop::wire_sync::detail {
namespace {

namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace HR = ue_wrap::hit_result;
using ue_wrap::FVector;

std::unordered_map<std::string, void*> g_byKey;
// An end's place lies on the actor it names: a building piece is the largest, a few metres, so a place further than this
// from its actor's origin is no end any peer drew.
constexpr float kMaxRelCm = 5000.f;

}  // namespace

bool IsWire(void* o) { return o && R::IsLive(o) && R::NameEquals(R::NameOf(R::ClassOf(o)), L"wire_C"); }
bool IsPart(void* o) {
    if (!o || !R::IsLive(o)) return false;
    const R::FName& n = R::NameOf(R::ClassOf(o));
    return R::NameStartsWith(n, L"prop_wireComponent_") || R::NameStartsWith(n, L"prop_lightIntWall");
}

bool IsA(void* o, const wchar_t* cls) {
    for (void* c = o && R::IsLive(o) ? R::ClassOf(o) : nullptr; c; c = R::SuperStructOf(c))
        if (R::NameEquals(R::NameOf(c), cls)) return true;
    return false;
}

uint32_t EidOf(void* a) {
    const EL::ElementId eid = EL::Registry::Get().EidForActor(a);
    return eid == EL::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}

// ---- keys ----

std::string KeyOf(void* wire) { return coop::save_key::KeyOf(wire); }
void SetKey(void* wire, const char* key) { coop::save_key::SetKey(wire, key); }
std::string AssignKey(void* wire) { return coop::save_key::AssignKey(wire, "mvwire"); }

void CopyKey(char (&dst)[N::kWireKeyChars], const std::string& k) {
    std::memset(dst, 0, sizeof(dst));
    std::strncpy(dst, k.c_str(), sizeof(dst) - 1);
}

std::string KeyText(const char (&src)[N::kWireKeyChars]) {
    char k[N::kWireKeyChars];
    std::memcpy(k, src, sizeof(k));
    k[sizeof(k) - 1] = 0;
    return k;
}

void* FindWire(const std::string& key) {
    if (key.empty()) return nullptr;
    if (auto it = g_byKey.find(key); it != g_byKey.end() && IsWire(it->second) && KeyOf(it->second) == key) return it->second;
    g_byKey.clear();
    for (void* w : R::FindObjectsByClass(L"wire_C"))
        if (IsWire(w) && !R::NameStartsWith(R::NameOf(w), L"Default__")) {
            const std::string k = KeyOf(w);
            if (!k.empty()) g_byKey[k] = w;
        }
    auto it = g_byKey.find(key);
    return it == g_byKey.end() ? nullptr : it->second;
}

void NoteWire(const std::string& key, void* wire) { g_byKey[key] = wire; }
void ForgetWires() { g_byKey.clear(); }

void Destroy(void* a) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(a), L"K2_DestroyActor"));
    if (!f.valid()) return;
    g_applying = true;
    ue_wrap::Call(a, f);
    g_applying = false;
}

// ---- ends: an actor's own frame ----

bool EndOfHit(void* actor, void* component, const FVector& at, N::WireEnd& e) {
    e = N::WireEnd{};
    if (!actor || !R::IsLive(actor)) return false;
    if (IsWire(actor)) {
        const std::string k = AssignKey(actor);
        if (k.empty()) return false;
        e.kind = N::kWireEndWire;
        CopyKey(e.key, k);
        void** ca = Field<void*>(actor, L"coll_a");
        void** cb = Field<void*>(actor, L"coll_b");
        e.comp = ca && *ca == component ? 1 : cb && *cb == component ? 2 : 0;
    } else {
        const uint32_t eid = EidOf(actor);
        if (!eid) return false;
        if (EL::LiveActorOfType(eid, EL::ElementType::Prop) == actor) e.kind = N::kWireEndProp;
        else if (EL::LiveActorOfType(eid, EL::ElementType::Building) == actor) e.kind = N::kWireEndBuilding;
        else return false;
        e.eid = eid;
    }
    return coop::actor_frame::ToLocal(actor, at, e.rel);
}

bool EndValid(const N::WireEnd& e) {
    if (e.kind < N::kWireEndProp || e.kind > N::kWireEndWire || e._pad[0] || e._pad[1]) return false;
    if (e.kind == N::kWireEndWire ? (e.comp > 2 || e.eid != 0 || KeyText(e.key).empty()) : (e.comp != 0 || e.eid == 0))
        return false;
    for (const float v : e.rel)
        if (!std::isfinite(v) || std::fabs(v) > kMaxRelCm) return false;
    return true;
}

void* EndActor(const N::WireEnd& e) {
    void* actor = nullptr;
    if (e.kind == N::kWireEndProp) actor = EL::LiveActorOfType(e.eid, EL::ElementType::Prop);
    else if (e.kind == N::kWireEndBuilding) actor = EL::LiveActorOfType(e.eid, EL::ElementType::Building);
    else if (e.kind == N::kWireEndWire) actor = FindWire(KeyText(e.key));
    return actor && R::IsLive(actor) ? actor : nullptr;
}

bool Resolve(const N::WireEnd& e, void*& actor, void*& comp, FVector& at) {
    comp = nullptr;
    actor = EndActor(e);
    if (!actor) return false;
    if (e.kind == N::kWireEndWire && e.comp) {
        void** c = Field<void*>(actor, e.comp == 1 ? L"coll_a" : L"coll_b");
        comp = c ? *c : nullptr;
    } else {
        comp = E::RootComponentOf(actor);
    }
    return comp && coop::actor_frame::ToWorld(actor, e.rel, at);
}

void* MakeWire(const N::WireEnd& a, const N::WireEnd& b) {
    void* const me = coop::players::Registry::Get().Local();
    void *aa, *ca, *ab, *cb;
    FVector la{}, lb{};
    if (!me || !Resolve(a, aa, ca, la) || !Resolve(b, ab, cb, lb)) return nullptr;
    void* const cls = R::FindClass(L"wire_C");
    void* const wire = cls ? E::SpawnActor(cls, la) : nullptr;
    if (!wire) return nullptr;
    g_applying = true;
    ue_wrap::ParamFrame fa(R::FindDispatchFunctionCached(R::ClassOf(wire), L"attach_a"));
    if (fa.valid() && HR::Write(fa, L"hit", aa, ca, la) && fa.Set<void*>(L"player", me)) ue_wrap::Call(wire, fa);
    if (R::IsLive(wire)) {
        ue_wrap::ParamFrame fb(R::FindDispatchFunctionCached(R::ClassOf(wire), L"attach_b"));
        if (fb.valid() && HR::Write(fb, L"hit", ab, cb, lb) && fb.Set<void*>(L"player", me)) ue_wrap::Call(wire, fb);
    }
    g_applying = false;
    return R::IsLive(wire) ? wire : nullptr;
}

}  // namespace coop::wire_sync::detail
