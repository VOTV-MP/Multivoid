// coop/world/hexpillar_sync.cpp -- see coop/world/hexpillar_sync.h.

#include "coop/world/hexpillar_sync.h"

#include "coop/dev/hexpillar_red.h"  // [dev] the drill's red arms
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/net_clock.h"  // NowMs
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/world/world_actor_hexpillar.h"  // IsGrowth
#include "coop/world/world_actor_sync.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/hexpillar.h"

#include <algorithm>
#include <atomic>
#include <cstddef>  // offsetof
#include <unordered_map>
#include <unordered_set>

namespace coop::hexpillar_sync {
namespace {

namespace EL = coop::element;
namespace HP = ue_wrap::hexpillar;
namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowUpd, "hexpillar_sync", L"hexpillar_C", L"upd", Declared);
constexpr int kTag = 0x48585031;  // 'HXP1'

constexpr uint64_t kSendEveryMs = 1000;
constexpr size_t   kMaxEarly = 256;

std::atomic<N::Session*> g_session{nullptr};
bool g_watchTried = false;

uint64_t g_sentAtMs = 0;
uint32_t g_rounds = 0;                     // HOST: the growth rounds gone out, read by the drill
std::unordered_set<uint32_t> g_grown;      // HOST: the pillars drawn since the last send
std::unordered_map<uint32_t, float> g_early;  // CLIENT: growths whose mirror is not made yet

N::Session* RunningAs(N::Role role) {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() && s->role() == role ? s : nullptr;
}

// HOST: `upd` draws every growth, the tick's and a load's. One not enrolled yet is in its birth blob.
void OnUpdPost(const sg::Call& c) {
    N::Session* const s = RunningAs(N::Role::Host);
    if (!s || !s->connected() || !c.object) return;
    const EL::ElementId eid = EL::Registry::Get().EidForActor(c.object);
    if (eid != EL::kInvalidId) g_grown.insert(static_cast<uint32_t>(eid));
}

void SendGrown(N::Session& s) {
    if (g_grown.empty()) return;
    if (!s.connected()) {  // a joiner's birth blob carries what grew
        g_grown.clear();
        return;
    }
    const uint64_t now = N::NowMs();
    if (now - g_sentAtMs < kSendEveryMs) return;
    g_sentAtMs = now;
    const bool muted = coop::dev::hexpillar_red::Is("grow");  // [dev] the round goes by and sends nothing
    N::HexPillarGrowPayload p{};
    const auto send = [&] {
        if (p.count == 0 || muted) {
            p = {};
            return;
        }
        const int len = static_cast<int>(offsetof(N::HexPillarGrowPayload, rows) + p.count * sizeof(p.rows[0]));
        if (!s.SendReliable(N::ReliableKind::HexPillarGrow, &p, len))
            UE_LOGW("hexpillar_sync: the growth of %u pillar(s) was not sent", p.count);
        p = {};
    };
    for (const uint32_t eid : g_grown) {
        void* const pillar = HostPillar(eid);
        float a = 0.f;
        if (!pillar || !HP::ReadGrowth(pillar, a)) continue;
        p.rows[p.count++] = {eid, a};
        if (p.count == N::kHexPillarRows) send();
    }
    send();
    g_grown.clear();
    ++g_rounds;
}

void Raise(void* mirror, float a) {
    float now = 0.f;
    if (!HP::ReadGrowth(mirror, now) || a <= now) return;
    if (HP::WriteGrowth(mirror, a)) HP::Draw(mirror);
}

}  // namespace

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (!session || session->role() != N::Role::Host || g_watchTried) return;
    g_watchTried = true;
    if (sg::WatchName(kRowUpd, kTag, nullptr, &OnUpdPost))
        UE_LOGI("hexpillar_sync: the pillar's upd watch is registered");
    else
        UE_LOGE("hexpillar_sync: the pillar's upd watch was refused -- a client's pillars keep the height they were made with");
}

void Tick() {
    N::Session* const s = RunningAs(N::Role::Host);
    if (!s) return;
    SendGrown(*s);
}

void OnDisconnect() {
    g_grown.clear();
    g_early.clear();
    g_session.store(nullptr, std::memory_order_release);
}

void OnMirrorMaterialized(uint32_t eid, void* actor) {
    const auto it = g_early.find(eid);
    if (it == g_early.end()) return;
    const float a = it->second;
    g_early.erase(it);
    if (HP::IsClass(R::ClassOf(actor))) Raise(actor, a);
}

void OnMirrorEnded(uint32_t eid) { g_early.erase(eid); }

void OnGrow(const N::HexPillarGrowPayload& p) {
    if (!RunningAs(N::Role::Client)) return;
    const int count = std::min<int>(p.count, N::kHexPillarRows);
    for (int i = 0; i < count; ++i) {
        const uint32_t eid = p.rows[i].elementId;
        const float a = p.rows[i].growth;
        if (!EL::Registry::IsAllowedHostAllocatedEid(eid) || !coop::world_actor_hexpillar::IsGrowth(a)) {
            UE_LOGW("hexpillar_sync: a growth for eid=%u is out of range -- dropped", eid);
            continue;
        }
        void* const mirror = EL::LiveActorOfType(static_cast<EL::ElementId>(eid), EL::ElementType::WorldActor);
        if (mirror) {
            if (HP::IsClass(R::ClassOf(mirror))) Raise(mirror, a);
        } else if (g_early.size() < kMaxEarly || g_early.count(eid)) {
            float& held = g_early.try_emplace(eid, a).first->second;  // its class may still be loading
            held = std::max(held, a);
        }
    }
}

bool IsMirror(void* actor) {
    return actor && coop::world_actor_sync::IsMirroredActor(actor) && HP::IsClass(R::ClassOf(actor));
}

void* HostPillar(uint32_t eid) {
    void* const actor = EL::LiveActorOfType(static_cast<EL::ElementId>(eid), EL::ElementType::WorldActor);
    return actor && HP::IsClass(R::ClassOf(actor)) ? actor : nullptr;
}

namespace dev {

uint32_t GrowRounds() { return g_rounds; }

uint32_t GrowDue(uint32_t eid) { return g_rounds + (g_grown.count(eid) ? 1u : 0u); }

}  // namespace dev

}  // namespace coop::hexpillar_sync
