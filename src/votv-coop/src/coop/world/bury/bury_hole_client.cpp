// coop/world/bury/bury_hole_client.cpp -- see coop/world/bury/bury_hole_client.h.

#include "coop/world/bury/bury_hole_client.h"

#include "coop/net/protocol.h"
#include "coop/world/bury/bury_apply_latch.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/world/dirthole_hole.h"

#include <cstring>
#include <initializer_list>
#include <unordered_map>
#include <unordered_set>

namespace coop::bury_hole_client {
namespace {

namespace N = coop::net;
namespace H = ue_wrap::dirthole_hole;
namespace E = ue_wrap::engine;
static_assert(N::kBuryHoleClassCount == H::kClassCount, "a row's class index is the wrapper's: the two counts are one");

constexpr float kLifeSeconds = 300.f;   // a hole's life in the game

// A hole the host named, as this client holds it: the copy, and where its row said it stands.
struct Copy {
    ue_wrap::CachedObjRef actor;
    float at[3] = {};
};

std::unordered_map<uint32_t, Copy> g_copies;
std::unordered_set<uint32_t> g_expiredIds;   // rows refused for having no life left: the host was sent that id, so its end is not a stranger's
BornHook g_bornHook = nullptr;
DrainDoneHook g_drainHook = nullptr;
GoneHook g_goneSubs[kMaxGoneSubscribers] = {};
uint32_t g_world = 0;
uint32_t g_rows = 0, g_dup = 0, g_expired = 0, g_failed = 0, g_gone = 0, g_unknown = 0;
bool g_unknownSaid = false, g_failSaid = false;
bool g_drainApplied = false;   // the host's hole drain-done was applied in this world

// Another world's table is forgotten.
void SyncWorld() {
    const uint32_t gen = ue_wrap::world_identity::Generation();
    if (gen == g_world) return;
    g_world = gen;
    g_copies.clear();
    g_expiredIds.clear();
    g_rows = g_dup = g_expired = g_failed = g_gone = g_unknown = 0;
    g_unknownSaid = g_failSaid = g_drainApplied = false;
    H::ForgetFailedLoads();
}

void ApplyBorn(const N::BuryHoleBornPayload& row) {
    if (g_copies.count(row.id)) {
        ++g_dup;
        return;
    }
    const float life = kLifeSeconds - row.age;
    if (!(life > 0.f)) {   // the host's hole has no life left: its end is on its way
        ++g_expired;
        g_expiredIds.insert(row.id);
        return;
    }
    H::Hole h;
    h.cls = row.cls;
    h.at = ue_wrap::FVector{row.place[0], row.place[1], row.place[2]};
    h.rot = ue_wrap::FRotator{row.rot[0], row.rot[1], row.rot[2]};
    h.scale = ue_wrap::FVector{row.scale[0], row.scale[1], row.scale[2]};
    h.matType = row.matType;
    void* actor = nullptr;
    {
        coop::bury_apply_latch::Scope latch;   // the copy this lane makes passes the choke's own-hole test; its reveal is cancelled there
        actor = H::Spawn(h);
    }
    if (!actor) {
        ++g_failed;
        if (!g_failSaid) {
            g_failSaid = true;
            UE_LOGW("bury: a hole row could not be made here (class %d, id %u; said once, the rest are counted)", row.cls, row.id);
        }
        return;
    }
    // MTA's client ends an element only on the server's remove
    // (reference/mtasa-blue/Client/mods/deathmatch/logic/CPacketHandler.cpp:4298); this copy also keeps the hole's own life, a cosmetic
    // actor that ends by itself when the host's does, so a slot whose drain was dropped (no more ends sent) never keeps a hole past its
    // time. HoleGone meets it as a dead actor and is tolerated.
    E::SetActorLifeSpan(actor, life);
    Copy c;
    c.actor.Set(actor);
    std::memcpy(c.at, row.place, sizeof(c.at));
    g_copies[row.id] = c;
    ++g_rows;
    if (g_bornHook) g_bornHook(row.id, actor);
}

void ApplyGone(uint32_t id) {
    const auto it = g_copies.find(id);
    if (it == g_copies.end()) {
        if (g_expiredIds.erase(id) != 0) return;   // a row refused as expired, whose end the host sends all the same: counted at the row
        // an id this client never held: a row that could not be made, or one of another world
        ++g_unknown;
        if (!g_unknownSaid) {
            g_unknownSaid = true;
            UE_LOGW("bury: a hole end names id %u, which this client never held -- dropped (said once, the rest are counted)", id);
        }
        return;
    }
    if (void* actor = it->second.actor.Get()) E::DestroyActor(actor);
    for (GoneHook fn : g_goneSubs) if (fn) fn(id);
    g_copies.erase(it);
    ++g_gone;
}

}  // namespace

void OnMessage(const coop::bury_wire::Message& msg) {
    SyncWorld();
    switch (msg.op) {
    case N::bury_op::kHoleBorn:
        ApplyBorn(msg.hole);
        return;
    case N::bury_op::kHoleGone:
        ApplyGone(msg.id);
        return;
    case N::bury_op::kHoleDrainDone:
        UE_LOGI("bury: hole drain-done rows=%u applied=%u dup=%u expired=%u failed=%u gone=%u unknownEnds=%u held=%zu", msg.rows, g_rows, g_dup,
                g_expired, g_failed, g_gone, g_unknown, g_copies.size());
        g_drainApplied = true;
        if (g_drainHook) g_drainHook(msg.rows);
        return;
    default:
        return;
    }
}

void Tick() { SyncWorld(); }

uint64_t HoleHash(uint32_t id, const float (&place)[3]) {
    uint32_t bits[3];
    std::memcpy(bits, place, sizeof(bits));
    uint64_t h = 1469598103934665603ull;
    for (const uint32_t v : {id, bits[0], bits[1], bits[2]}) h = (h ^ v) * 1099511628211ull;
    return h;
}

uint32_t IdOfCopy(void* actor) {
    if (!actor) return 0;
    for (const auto& kv : g_copies)
        if (kv.second.actor.Is(actor)) return kv.first;
    return 0;
}

uint32_t FailedCopies() { return g_failed; }

bool DrainApplied() { return g_drainApplied; }

void SetBornHook(BornHook hook) { g_bornHook = hook; }

void SetDrainDoneHook(DrainDoneHook hook) { g_drainHook = hook; }

bool SubscribeGone(GoneHook hook) {
    for (GoneHook fn : g_goneSubs)
        if (fn == hook) return true;
    for (GoneHook& fn : g_goneSubs)
        if (!fn) {
            fn = hook;
            return true;
        }
    return false;
}

void DigestHeld(uint32_t& count, uint64_t& digest) {
    count = 0;
    digest = 0;
    for (const auto& kv : g_copies) {
        if (!kv.second.actor.Get()) continue;
        digest += HoleHash(kv.first, kv.second.at);
        ++count;
    }
}

void OnDisconnect() {
    if (g_rows != 0 || g_gone != 0)
        UE_LOGI("bury: this session this client made %u hole copy(ies) for the host's rows and ended %u (%u dup, %u failed, %u unknown end(s))", g_rows,
                g_gone, g_dup, g_failed, g_unknown);
    g_copies.clear();
    g_expiredIds.clear();
    g_rows = g_dup = g_expired = g_failed = g_gone = g_unknown = 0;
    g_unknownSaid = g_failSaid = g_drainApplied = false;
}

}  // namespace coop::bury_hole_client
