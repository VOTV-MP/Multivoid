// coop/props/wire_sync_ends.cpp -- a wire's two ends, this peer's copy of a wire made from them, and the book of the wires
// drawn and the keys cut. See coop/props/wire_sync.h.

#include "wire_sync_detail.h"

#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/player/players_registry.h"
#include "coop/props/actor_frame.h"
#include "coop/props/save_key.h"
#include "ue_wrap/actors/item_spawn.h"  // the wire class, loaded when this process has not
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/hit_result.h"
#include "ue_wrap/world/world_instances.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace coop::wire_sync::detail {
namespace {

namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace HR = ue_wrap::hit_result;
using ue_wrap::FVector;

std::unordered_map<std::string, ue_wrap::CachedObjRef> g_byKey;
// An end's place lies on the actor it names: a building piece is the largest, a few metres, so a place further than this
// from its actor's origin is no end any peer drew.
constexpr float kMaxRelCm = 5000.f;

R::InstanceOffset g_collA(L"coll_a"), g_collB(L"coll_b"), g_actorA(L"actor_a"), g_actorB(L"actor_b");

void* Held(const std::string& key) {
    const auto it = g_byKey.find(key);
    void* const wire = it == g_byKey.end() ? nullptr : it->second.Get();
    return wire && coop::save_key::KeyOf(wire) == key ? wire : nullptr;
}

// The actor, component and place an end names on this peer.
bool Resolve(const N::WireEnd& e, void*& actor, void*& comp, FVector& at) {
    actor = EndActor(e);
    if (!actor) return false;
    comp = e.kind == N::kWireEndWire && e.comp ? PartOf(actor, e.comp == 1 ? g_collA : g_collB) : E::RootComponentOf(actor);
    return comp && coop::actor_frame::ToWorld(actor, e.rel, at);
}

void Attach(void* wire, const wchar_t* fn, void* actor, void* comp, const FVector& at, void* player) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(wire), fn));
    if (f.valid() && HR::Write(f, L"hit", actor, comp, at) && f.Set<void*>(L"player", player)) ue_wrap::Call(wire, f);
}

// ---- the book: the host's wires and cuts, for a joiner ----

constexpr size_t kMaxBorn = 4096;  // the wires made this session a joiner is told of, and the keys cut
struct Born { std::string key; N::WireEnd a, b; };
// Every wire drawn in this world with its ends since the watches went in (a session's first tick), one drawn with no one
// else there included: a joiner's save cannot tie them. Outlives a session, as the wires do; a world change clears it, and
// one that is gone is dropped when the list is read.
std::vector<Born> g_born;
std::unordered_set<std::string> g_cutKeys;   // the keys cut this session: HOST for a joiner, CLIENT against a held birth

void SendBorn(const Born& w, int toSlot) {
    N::WireBornPayload p{};
    CopyKey(p.key, w.key);
    p.a = w.a;
    p.b = w.b;
    if (toSlot >= 0) g_session->SendReliableToSlot(toSlot, N::ReliableKind::WireBorn, &p, sizeof(p));
    else g_session->SendReliable(N::ReliableKind::WireBorn, &p, sizeof(p));
}

const Born* RowOf(const std::string& key) {
    for (const Born& w : g_born)
        if (w.key == key) return &w;
    return nullptr;
}

// The prop or piece an end stands on through the wire it names: attach_a on a wire's second end takes that wire's second
// actor, attach_b on a first end its first, followed until no wire is left. False, the end unchanged, when a wire of the
// chain has no row.
bool Through(N::WireEnd& e) {
    N::WireEnd at = e;
    for (size_t step = 0; at.kind == N::kWireEndWire && step <= g_born.size(); ++step) {
        const Born* const on = RowOf(KeyText(at.key));
        if (!on) return false;
        at = at.comp == 2 ? on->b : on->a;
    }
    if (at.kind == N::kWireEndWire) return false;
    e = at;
    return true;
}

// The wire under `gone` is no more, the wires drawn from its ends still stand: their rows name the prop or piece instead,
// so a joiner ties them there. `send` sends each rewritten row again, for a client still holding its birth on `gone`.
void Unchain(const std::string& gone, bool send) {
    if (Red("unchain")) return;
    for (Born& w : g_born) {
        bool changed = false;
        for (N::WireEnd* e : {&w.a, &w.b})
            if (e->kind == N::kWireEndWire && KeyText(e->key) == gone && Through(*e)) changed = true;
        if (changed && send) SendBorn(w, -1);
    }
}

// Drops the wires that went with an end of theirs.
void DropGone() {
    std::vector<std::string> gone;
    for (const Born& w : g_born)
        if (!FindWire(w.key)) gone.push_back(w.key);
    for (const std::string& key : gone) Unchain(key, false);  // every gone row still there for the chain to follow
    std::erase_if(g_born, [&gone](const Born& w) { return std::find(gone.begin(), gone.end(), w.key) != gone.end(); });
}

}  // namespace

bool IsWire(void* o) { return o && R::IsLive(o) && R::NameEquals(R::NameOf(R::ClassOf(o)), kWireClass); }

void* PartOf(void* wire, R::InstanceOffset& prop) {
    const int32_t off = wire ? prop.Of(wire) : -1;
    void* part = nullptr;
    if (off >= 0) std::memcpy(&part, static_cast<const uint8_t*>(wire) + off, sizeof(part));
    return part;
}

void CopyKey(char (&dst)[N::kWireKeyChars], const std::string& k) {
    std::memset(dst, 0, sizeof(dst));
    std::memcpy(dst, k.data(), k.size() < sizeof(dst) ? k.size() : sizeof(dst) - 1);
}

std::string KeyText(const char (&src)[N::kWireKeyChars]) { return std::string(src, strnlen(src, sizeof(src) - 1)); }

void* FindWire(const std::string& key) {
    if (key.empty()) return nullptr;
    if (void* const wire = Held(key)) return wire;
    g_byKey.clear();
    ue_wrap::world_instances::ForEach(
        kWireClass,
        [](void*, void* wire) {
            const std::string k = coop::save_key::KeyOf(wire);
            if (!k.empty()) g_byKey[k].Set(wire);
        },
        nullptr);
    return Held(key);
}

void NoteWire(const std::string& key, void* wire) { g_byKey[key].Set(wire); }
void ForgetWires() {
    g_byKey.clear();
    g_cutKeys.clear();
}

void ForgetBook() {
    g_born.clear();
    ForgetWires();
}

void Destroy(void* wire) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(wire), L"K2_DestroyActor"));
    if (!f.valid()) return;
    g_applying = true;
    ue_wrap::Call(wire, f);
    g_applying = false;
}

bool EndOfHit(void* actor, void* component, const FVector& at, N::WireEnd& e) {
    e = N::WireEnd{};
    if (!actor || !R::IsLive(actor)) return false;
    if (IsWire(actor)) {
        // A client's key would be its own alone: only a wire that has one is named by a client.
        const std::string k = !IsClient() ? coop::save_key::AssignKey(actor, "mvwire") : coop::save_key::KeyOf(actor);
        if (k.empty() || k.size() >= sizeof(e.key)) return false;
        e.kind = N::kWireEndWire;
        CopyKey(e.key, k);
        e.comp = PartOf(actor, g_collA) == component ? 1 : PartOf(actor, g_collB) == component ? 2 : 0;
    } else {
        const EL::ElementId eid = EL::Registry::Get().EidForActor(actor);
        if (eid == EL::kInvalidId || eid == 0) return false;
        if (EL::LiveActorOfType(eid, EL::ElementType::Prop) == actor) e.kind = N::kWireEndProp;
        else if (EL::LiveActorOfType(eid, EL::ElementType::Building) == actor) e.kind = N::kWireEndBuilding;
        else return false;
        e.eid = static_cast<uint32_t>(eid);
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
    if (e.kind == N::kWireEndWire) {
        // A wire loaded from a save keeps no end, and a chain from it takes its far actor: it is here once it has both.
        void* const wire = FindWire(KeyText(e.key));
        void* const a = wire ? PartOf(wire, g_actorA) : nullptr;
        void* const b = wire ? PartOf(wire, g_actorB) : nullptr;
        return a && b && R::IsLive(a) && R::IsLive(b) ? wire : nullptr;
    }
    return EL::LiveActorOfType(static_cast<EL::ElementId>(e.eid),
                               e.kind == N::kWireEndProp ? EL::ElementType::Prop : EL::ElementType::Building);
}

// attach_a on another wire's second end takes that wire's own second actor, attach_b on a first end its first.
bool RunsBetween(void* wire, const N::WireEnd& a, const N::WireEnd& b) {
    void* ea = EndActor(a);
    void* eb = EndActor(b);
    if (a.kind == N::kWireEndWire) ea = PartOf(ea, g_actorB);
    if (b.kind == N::kWireEndWire) eb = PartOf(eb, g_actorA);
    return ea && eb && PartOf(wire, g_actorA) == ea && PartOf(wire, g_actorB) == eb;
}

void* MakeWire(const N::WireEnd& a, const N::WireEnd& b) {
    void* const me = coop::players::Registry::Get().Local();
    void *aa = nullptr, *ca = nullptr, *ab = nullptr, *cb = nullptr;
    FVector la{}, lb{};
    if (!me || !Resolve(a, aa, ca, la) || !Resolve(b, ab, cb, lb)) return nullptr;
    void* const cls = ue_wrap::item_spawn::LoadedClass(kWireClass);
    void* const wire = cls ? E::SpawnActor(cls, la) : nullptr;
    if (!wire) return nullptr;
    g_applying = true;
    Attach(wire, L"attach_a", aa, ca, la, me);
    if (R::IsLive(wire)) Attach(wire, L"attach_b", ab, cb, lb, me);
    g_applying = false;
    return R::IsLive(wire) ? wire : nullptr;
}

void HostRecord(void* wire, const N::WireEnd& a, const N::WireEnd& b) {
    const std::string key = coop::save_key::AssignKey(wire, "mvwire");  // saved with the wire, so a joiner's copy has it
    if (key.empty() || key.size() >= N::kWireKeyChars) {
        UE_LOGW("wire_sync: HOST a wire with no key that travels -- it stays the host's alone");
        return;
    }
    if (g_born.size() >= kMaxBorn) DropGone();
    if (g_born.size() < kMaxBorn) g_born.push_back({key, a, b});
    NoteWire(key, wire);
    if (IsHost() && !Red("told")) SendBorn({key, a, b}, -1);
    if (++g_counts.made <= 8) UE_LOGI("wire_sync: HOST wire %s made", key.c_str());
}

void HostCut(const std::string& key, int slot) {
    N::WireCutPayload p{};
    CopyKey(p.key, key);
    if (slot >= 0) {
        g_session->SendReliableToSlot(slot, N::ReliableKind::WireCut, &p, sizeof(p));
        return;
    }
    NoteCut(key);
    g_session->SendReliable(N::ReliableKind::WireCut, &p, sizeof(p));
    Unchain(key, !Red("told"));  // behind the cut, which drops a client's held birth on this wire
    std::erase_if(g_born, [&key](const Born& w) { return w.key == key; });
    if (++g_counts.cuts <= 8) UE_LOGI("wire_sync: HOST wire %s cut -- sent", key.c_str());
}

void NoteCut(const std::string& key) {
    if (g_cutKeys.size() < kMaxBorn) g_cutKeys.insert(key);
}

bool WasCut(const std::string& key) { return g_cutKeys.count(key) != 0; }

void TellJoiner(int slot) {
    for (const std::string& key : g_cutKeys) HostCut(key, slot);
    DropGone();
    for (const Born& w : g_born) SendBorn(w, slot);
    UE_LOGI("wire_sync: HOST joining slot %d told %zu cuts and %zu wires", slot, g_cutKeys.size(), g_born.size());
}

}  // namespace coop::wire_sync::detail
