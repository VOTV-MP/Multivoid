// coop/props/open_container_sync.cpp -- see coop/props/open_container_sync.h.

#include "coop/props/open_container_sync.h"

#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine_attach.h"

#include <algorithm>
#include <cstring>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <windows.h>

namespace coop::open_container_sync {
namespace {

namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;
namespace EL = coop::element;
namespace N = coop::net;

constexpr uint64_t kPollMs = 500;
coop::net::Session* g_session = nullptr;

uint64_t Now() { return ::GetTickCount64(); }

uint32_t EidOf(void* actor) {
    const EL::ElementId e = EL::Registry::Get().EidForActor(actor);
    return e == EL::kInvalidId ? 0u : static_cast<uint32_t>(e);
}
void* ActorOf(uint32_t eid) { return eid ? EL::LiveActorOfType(static_cast<EL::ElementId>(eid), EL::ElementType::Prop) : nullptr; }

// The container's `itemsInside` (a TArray of actors): each live one's element id, sorted, at most the payload's room.
std::vector<uint32_t> GluedOf(void* container) {
    std::vector<uint32_t> out;
    const int32_t off = R::FindPropertyOffset(R::ClassOf(container), L"itemsInside");
    if (off < 0) return out;
    struct Arr {
        void** data;
        int32_t num;
        int32_t max;
    };
    const Arr* const a = reinterpret_cast<const Arr*>(static_cast<const char*>(container) + off);
    if (!a->data || a->num <= 0 || a->num > 4096) return out;
    for (int32_t i = 0; i < a->num && out.size() < N::kOpenContainerItems; ++i) {
        void* const item = a->data[i];
        void* parent = nullptr;
        // A prop it let go of stays listed until its next gather: only one still attached to it is glued.
        if (!item || !R::IsLive(item) || !E::GetAttachParentActor(item, parent) || parent != container) continue;
        if (const uint32_t e = EidOf(item)) out.push_back(e);
    }
    std::sort(out.begin(), out.end());
    return out;
}

N::OpenContainerStatePayload Make(uint32_t eid, const std::vector<uint32_t>& items) {
    N::OpenContainerStatePayload p{};
    p.containerEid = eid;
    p.count = static_cast<uint16_t>(items.size());
    for (size_t i = 0; i < items.size(); ++i) p.items[i] = items[i];
    return p;
}

void ForEachContainer(void (*fn)(void* ctx, void* obj, int32_t), void* ctx) {
    static void* s_base = nullptr;
    if (!s_base) s_base = ue_wrap::object_index::ClassByName(L"prop_openContainer_C");
    if (!s_base) return;
    // The container and its kinds: each listed class whose chain reaches prop_openContainer_C, then its instances.
    std::vector<void*> classes;
    ue_wrap::object_index::ForEachClass(
        [](void* c, void* cls, void*) {
            if (R::IsDescendantOfAny(cls, &s_base, 1, 16)) static_cast<std::vector<void*>*>(c)->push_back(cls);
        },
        &classes);
    for (void* cls : classes) ue_wrap::object_index::ForEachInstance(cls, fn, ctx);
}

// ---- the host ----------------------------------------------------------------------------------
std::unordered_map<uint32_t, std::vector<uint32_t>> g_sent;
uint64_t g_nextPoll = 0;

void HostPoll(N::Session& s) {
    std::vector<void*> all;
    ForEachContainer([](void* ctx, void* obj, int32_t) { static_cast<std::vector<void*>*>(ctx)->push_back(obj); }, &all);
    std::unordered_set<uint32_t> seen;
    for (void* c : all) {
        if (!c || !R::IsLive(c) || R::NameStartsWith(R::NameOf(c), L"Default__")) continue;
        const uint32_t eid = EidOf(c);
        if (!eid) continue;
        seen.insert(eid);
        std::vector<uint32_t> items = GluedOf(c);
        auto it = g_sent.find(eid);
        if (it == g_sent.end() ? items.empty() : it->second == items) continue;
        const N::OpenContainerStatePayload p = Make(eid, items);
        if (!s.SendReliable(N::ReliableKind::OpenContainerState, &p, sizeof(p))) continue;
        UE_LOGI("open_container_sync: HOST container eid=%u holds %zu glued prop(s) -- sent to every peer", eid, items.size());
        g_sent[eid] = std::move(items);
    }
    for (auto it = g_sent.begin(); it != g_sent.end();) it = seen.count(it->first) ? std::next(it) : g_sent.erase(it);
}

// ---- the client --------------------------------------------------------------------------------
// Each container's glued props as the host last named them, and the copies this machine attached to it.
std::unordered_map<uint32_t, std::vector<uint32_t>> g_want;
std::unordered_map<uint32_t, std::unordered_set<uint32_t>> g_attached;

void Apply(uint32_t containerEid) {
    void* const c = ActorOf(containerEid);
    if (!c) return;
    const std::vector<uint32_t>& want = g_want[containerEid];
    std::unordered_set<uint32_t>& have = g_attached[containerEid];
    for (auto it = have.begin(); it != have.end();) {
        if (std::find(want.begin(), want.end(), *it) != want.end()) {
            ++it;
            continue;
        }
        void* const item = ActorOf(*it);
        void* parent = nullptr;
        if (item && E::GetAttachParentActor(item, parent) && parent == c) {
            E::DetachActorFromParent(item);
            UE_LOGI("open_container_sync: CLIENT eid=%u let go of by container eid=%u", *it, containerEid);
        }
        it = have.erase(it);
    }
    for (uint32_t e : want) {
        if (have.count(e)) continue;
        void* const item = ActorOf(e);
        if (!item) continue;   // not bound here yet: the next tick asks again
        void* parent = nullptr;
        if (!(E::GetAttachParentActor(item, parent) && parent == c)) {
            E::SetActorSimulatePhysics(item, false);
            if (!E::AttachActorToActorKeepWorld(item, c, false)) continue;
        }
        have.insert(e);
        UE_LOGI("open_container_sync: CLIENT eid=%u glued to container eid=%u", e, containerEid);
    }
}

}  // namespace

void Install(coop::net::Session* session) { g_session = session; }

void Tick(coop::net::Session& session) {
    if (!session.connected()) return;
    const uint64_t now = Now();
    if (now < g_nextPoll) return;
    g_nextPoll = now + kPollMs;
    if (session.role() == N::Role::Host) {
        HostPoll(session);
        return;
    }
    for (auto& [eid, items] : g_want) Apply(eid);
}

void OnState(const coop::net::OpenContainerStatePayload& p) {
    if (!g_session || g_session->role() != N::Role::Client || p.count > N::kOpenContainerItems) return;
    g_want[p.containerEid].assign(p.items, p.items + p.count);
    Apply(p.containerEid);
}

void SendJoin(int slot) {
    if (!g_session || g_session->role() != N::Role::Host) return;
    int sent = 0;
    for (const auto& [eid, items] : g_sent) {
        if (items.empty()) continue;
        const N::OpenContainerStatePayload p = Make(eid, items);
        if (g_session->SendReliableToSlot(slot, N::ReliableKind::OpenContainerState, &p, sizeof(p))) ++sent;
    }
    if (sent) UE_LOGI("open_container_sync: %d container(s) with glued props sent to joiner slot %d", sent, slot);
}

void OnDisconnect() {
    g_sent.clear();
    g_want.clear();
    g_attached.clear();
    g_nextPoll = 0;
}

}  // namespace coop::open_container_sync
