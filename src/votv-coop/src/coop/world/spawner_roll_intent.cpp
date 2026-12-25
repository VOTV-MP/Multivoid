// coop/world/spawner_roll_intent.cpp -- see coop/world/spawner_roll_intent.h.

#include "coop/world/spawner_roll_intent.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/intent_authority.h"
#include "coop/net/intent_queue.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/level_visit.h"  // Visiting
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"  // PerSlotState
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/world/spawn_authority.h"

#include "ue_wrap/actors/ambient_creature.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/class_ready.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/core/ufunction_hook.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <utility>
#include <vector>

namespace coop::spawner_roll_intent {
namespace {

namespace AC = ue_wrap::ambient_creature;
namespace E = ue_wrap::engine;
namespace R = ue_wrap::reflection;
namespace SG = ue_wrap::script_gate;
namespace UH = ue_wrap::ufunction_hook;
using Payload = coop::net::SpawnerRollIntentPayload;

// A spawner makes its thing with BeginDeferredActorSpawnFromClass and FinishSpawningActor, both called from its own
// graph.
UE_FACT_FN(kRowBeginDeferred, "spawner_roll_intent", L"GameplayStatics", L"BeginDeferredActorSpawnFromClass", Declared);

// The products, indexed by coop::net::RollProduct: the class whose graph bears it, and the class born.
struct Product {
    const wchar_t* spawner;
    const wchar_t* cls;
};
constexpr Product kProducts[] = {
    {L"ticker_susHoleSpawner_C", L"susDirtHole_C"},
};
constexpr size_t kProductCount = std::size(kProducts);

// The spawner's ring around its camera (100 to 500 m), the trace's own height window (10 m either way of the rolled
// point) and the host's tolerance for where its trace meets the ground against where the client's did.
constexpr float kRingNearUU = 10000.f;
constexpr float kRingFarUU = 50000.f;
constexpr float kGrassToleranceUU = 200.f;
// The rolls a guest's game holds until its world is announced.
constexpr size_t kOutbox = 4;
// A player's queue, and the holes the host made for it that may stand. The spawner's own pace is one roll in 300 to
// 600 s.
constexpr size_t kMaxPending = 4;
constexpr size_t kMaxStanding = 4;
constexpr coop::net::IntentBudget kBudget{2.0f, 1.0f / 300.0f};

uint64_t NowMs() {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
            .count());
}

bool Finite3(float a, float b, float c, float bound) {
    return std::isfinite(a) && std::isfinite(b) && std::isfinite(c) && std::fabs(a) <= bound && std::fabs(b) <= bound &&
           std::fabs(c) <= bound;
}

// The totals the drill reads.
Counters g_counters;

// ---- CLIENT ----

// A refused roll, and the spawner that rolled it: it is of the world that was current then, or it is gone with it.
struct Waiting {
    Payload payload{};
    ue_wrap::CachedObjRef spawner;
};
std::vector<Waiting> g_outbox;
bool g_lostSaid = false;

// The products' names as the engine holds them, made when the hook installs: a spawn that bears none of them costs name
// compares alone.
struct Names {
    R::FName spawner{};
    R::FName cls{};
};
Names g_names[kProductCount];

int32_t g_classOff = -1;  // ActorClass in the call's parameters
int32_t g_xformOff = -1;  // SpawnTransform
bool g_hooked = false;
bool g_armed = false;  // the hook calls back only while a client session runs: every Blueprint spawn passes this native
void* g_hookFn = nullptr;

bool SameName(const R::FName& a, const R::FName& b) {
    return a.ComparisonIndex == b.ComparisonIndex && a.Number == b.Number;
}

// The product this call bears, by its class first and then the calling object's; kProductCount when it is none.
size_t ProductOf(void* source, void* cls) {
    const R::FName& born = R::NameOf(cls);
    for (size_t i = 0; i < kProductCount; ++i) {
        if (!SameName(born, g_names[i].cls)) continue;
        return source && SameName(R::NameOf(R::ClassOf(source)), g_names[i].spawner) ? i : kProductCount;
    }
    return kProductCount;
}

// Inside BeginDeferredActorSpawnFromClass, for every spawn in the game.
SG::Verdict OnRoll(void* /*context*/, void* source, const uint8_t* parms) {
    if (!coop::spawn_authority::IsActiveClientSession()) return SG::Verdict::Run;
    void* const cls = UH::ReadParam<void*>(parms, g_classOff, nullptr);
    if (!cls) return SG::Verdict::Run;
    const size_t product = ProductOf(source, cls);
    // A visited map lies in this same world and the host holds no such map: what is rolled there is the visitor's.
    if (product == kProductCount || coop::level_visit::Visiting()) return SG::Verdict::Run;
    ++g_counters.rolled;
    if (g_outbox.size() >= kOutbox) {
        ++g_counters.lost;
        if (!g_lostSaid) {
            g_lostSaid = true;
            UE_LOGW("[SPAWNER-ROLL] %zu rolls already wait for the world: this one is lost (said once)", kOutbox);
        }
        return SG::Verdict::Cancel;
    }
    const ue_wrap::FTransform at = UH::ReadParam<ue_wrap::FTransform>(parms, g_xformOff, {});
    Waiting w;
    w.payload.x = at.TX;
    w.payload.y = at.TY;
    w.payload.z = at.TZ;
    w.payload.product = static_cast<uint8_t>(product);
    w.spawner.Set(source);
    g_outbox.push_back(std::move(w));
    return SG::Verdict::Cancel;
}

void ClientTick(coop::net::Session& s) {
    if (g_outbox.empty()) return;
    if (!coop::net_pump::HasAnnouncedWorldReady() ||
        coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle || !s.connected())
        return;
    // The drill's red arm: the birth is refused as ever and its word is never sent, so the host makes nothing.
    static const bool s_redNoIntent =
        coop::config::ResolveEnum(coop::config_registry::rows::spawner_roll_red) == "no_intent";
    for (auto it = g_outbox.begin(); it != g_outbox.end();) {
        // A roll of a world the join's load discarded is gone with it.
        if (!s_redNoIntent && it->spawner.Alive()) {
            const Payload& p = it->payload;
            if (!s.SendReliable(coop::net::ReliableKind::SpawnerRollIntent, &p, sizeof(p))) break;
            ++g_counters.sent;
            UE_LOGI("[SPAWNER-ROLL] this player's spawner rolled a %ls at (%.0f %.0f %.0f) -- the host makes it",
                    kProducts[p.product].cls, p.x, p.y, p.z);
        }
        it = g_outbox.erase(it);
    }
}

// ---- HOST ----

struct Standing {
    void*   obj = nullptr;
    int32_t index = -1;
};

// One client: its queued intents with their bucket, the holes made for it that still stand, and what was said of it.
// All of it clears with the occupant.
struct Slot {
    coop::net::IntentQueue<Payload> queue;
    std::vector<Standing> standing;
    uint32_t said = 0;     // a bit per Reason, said once for this occupant
    bool waitSaid = false;
};
coop::roster_ledger::PerSlotState<Slot> g_slots;

void Refuse(Reason why, int slot, const Payload& p, const char* more) {
    ++g_counters.refused[why];
    if (slot < 1 || slot >= coop::players::kMaxPeers) return;
    Slot& sl = g_slots[slot];
    if (sl.said & (1u << why)) return;
    sl.said |= 1u << why;
    UE_LOGI("[SPAWNER-ROLL] DENY slot=%d product=%u at (%.0f %.0f %.0f) -- %s%s%s (said once for this player)", slot,
            p.product, p.x, p.y, p.z, ReasonName(why), more ? ": " : "", more ? more : "");
}

// False keeps the intent at its sender's queue head: the host has no body for the sender yet, so the ring cannot be
// measured, and the intent waits for it. Everything else is made or refused, and consumed.
bool Execute(coop::net::Session& s, const Payload& p, int slot) {
    Slot& sl = g_slots[slot];
    const ue_wrap::FVector named{p.x, p.y, p.z};
    // The point's distance from the body: the outer bound and the pose pad are the authority's, over the degenerate
    // segment (start == end) that a single point is; the inner bound is the measured distance.
    const coop::element::IntentSubject subject =
        coop::element::IntentTarget::ForClientIntent(s, static_cast<uint8_t>(slot), kRingFarUU)
            .AuthorizeSegment(named, named);
    if (subject.outcome == coop::element::IntentOutcome::NoBody) {
        if (!sl.waitSaid) {
            sl.waitSaid = true;
            UE_LOGI("[SPAWNER-ROLL] slot %d's intents wait: the host has no body for it yet", slot);
        }
        return false;
    }
    sl.waitSaid = false;
    if (!subject) {
        Refuse(kTooFar, slot, p, coop::element::OutcomeName(subject.outcome));
        return true;
    }
    // The drill's red arm: the ring's inner bound is not judged, so a point beside its player goes on to the trace.
    static const bool s_redNearAccepted =
        coop::config::ResolveEnum(coop::config_registry::rows::spawner_roll_red) == "out_of_ring_accepted";
    if (subject.distUU < kRingNearUU && !s_redNearAccepted) {
        Refuse(kTooNear, slot, p, nullptr);
        return true;
    }
    if (sl.standing.size() >= kMaxStanding) {
        Refuse(kStanding, slot, p, nullptr);
        return true;
    }
    // The spawner's own test of a spot, run here on the named point: grass, at the height the client named.
    ue_wrap::FVector at{};
    ue_wrap::FRotator rot{};
    if (!AC::HoleSpot(named, at, rot) || std::fabs(at.Z - p.z) > kGrassToleranceUU) {
        Refuse(kNoGrass, slot, p, nullptr);
        return true;
    }
    void* hole = AC::SpawnFixture(false, at, rot);
    if (!hole) {
        Refuse(kNotMade, slot, p, nullptr);
        return true;
    }
    sl.standing.push_back(Standing{hole, R::InternalIndexOf(hole)});
    ++g_counters.made;
    UE_LOGI("[SPAWNER-ROLL] slot %d's hole made at (%.0f %.0f %.0f), %.0f m from its player (%zu stand for it)", slot,
            at.X, at.Y, at.Z, subject.distUU / 100.f, sl.standing.size());
    return true;
}

void HostTick(coop::net::Session& s) {
    for (int slot = 1; slot < coop::players::kMaxPeers; ++slot) {
        g_slots[slot].queue.Serve(kBudget, NowMs, [&](const Payload& p) {
            return Execute(s, p, slot) ? coop::net::Served::Done : coop::net::Served::Wait;
        });
    }
}

}  // namespace

const char* ReasonName(Reason why) {
    switch (why) {
        case kMalformed: return "the intent does not name a product and a finite point in the world";
        case kQueueFull: return "the sender's queue is full";
        case kTooNear: return "the point is nearer than the spawner's ring";
        case kTooFar: return "the point is beyond the spawner's ring";
        case kStanding: return "the sender's holes already stand at the cap";
        case kNoGrass: return "the host's trace finds no grass there";
        case kNotMade: return "the thing did not spawn";
        case kReasonCount: break;
    }
    return "?";
}

namespace {

// A posted task of the group's ready: GameplayStatics is listed, so the row resolves or never will.
void InstallSpawnHook() {
    if (g_hooked) return;
    for (size_t i = 0; i < kProductCount; ++i)
        g_names[i] = {ue_wrap::fname_utils::StringToFName(kProducts[i].spawner),
                      ue_wrap::fname_utils::StringToFName(kProducts[i].cls)};
    const ue_wrap::facts::Resolved fn = ue_wrap::facts::Resolve(kRowBeginDeferred);
    g_classOff = fn ? R::FindParamOffset(fn.Fn(), L"ActorClass") : -1;
    g_xformOff = fn ? R::FindParamOffset(fn.Fn(), L"SpawnTransform") : -1;
    if (g_classOff >= 0 && g_xformOff >= 0 && UH::InstallPreHook(fn, &OnRoll, /*armed=*/false)) {
        g_outbox.reserve(kOutbox);
        g_hooked = true;
        g_hookFn = fn.Fn();
        UE_LOGI("[SPAWNER-ROLL] watching BeginDeferredActorSpawnFromClass (a client's roll is refused and goes to the "
                "host)");
    } else {
        UE_LOGE("[SPAWNER-ROLL] BeginDeferredActorSpawnFromClass is not hooked (the row, its parameters or the hook "
                "was refused) -- a client's spawners bear their own");
    }
}

// The class is listed (in the index's drain, where nothing is created): the install is posted. A native class is never
// unlisted and a Func patch has no unpatch, so the group has no gone.
bool OnStaticsReady(void* /*ctx*/, void* const* /*classes*/) {
    ue_wrap::game_thread::Post([] { InstallSpawnHook(); });
    return true;
}

}  // namespace

void Install(coop::net::Session* session) {
    if (!session || session->role() != coop::net::Role::Client) return;
    static ue_wrap::class_ready::Group* s_group = nullptr;
    static const wchar_t* const kNames[] = {L"GameplayStatics"};
    if (!s_group) s_group = ue_wrap::class_ready::Watch(kNames, 1, &OnStaticsReady, nullptr, nullptr);
    if (g_hooked && !g_armed) g_armed = UH::SetArmed(g_hookFn, &OnRoll, true);
}

void Tick(coop::net::Session& session) {
    if (!session.running()) return;
    if (session.role() == coop::net::Role::Host) HostTick(session);
    else if (session.role() == coop::net::Role::Client) ClientTick(session);
}

void OnIntent(coop::net::Session& session, int senderSlot, const uint8_t* payload, size_t len) {
    if (session.role() != coop::net::Role::Host) return;
    ++g_counters.received;
    Payload p{};
    const bool whole = payload && len == sizeof(p);
    if (whole) std::memcpy(&p, payload, sizeof(p));
    if (!whole || senderSlot < 1 || senderSlot >= coop::players::kMaxPeers || p.product >= kProductCount || p.pad[0] ||
        p.pad[1] || p.pad[2] || !Finite3(p.x, p.y, p.z, coop::net::kMaxCoord)) {
        Refuse(kMalformed, senderSlot, p, nullptr);
        return;
    }
    Payload copy = p;
    if (!g_slots[senderSlot].queue.Push(std::move(copy), kMaxPending)) Refuse(kQueueFull, senderSlot, p, nullptr);
}

void OnHoleEnded(void* obj, int32_t index) {
    for (int slot = 1; slot < coop::players::kMaxPeers; ++slot) {
        std::vector<Standing>& v = g_slots[slot].standing;
        for (auto it = v.begin(); it != v.end(); ++it) {
            if (it->obj != obj || it->index != index) continue;
            v.erase(it);
            break;
        }
    }
}

void OnDisconnect() {
    uint64_t refused = 0;
    for (const uint64_t n : g_counters.refused) refused += n;
    if (g_counters.rolled || g_counters.sent || g_counters.received || g_counters.made || refused)
        UE_LOGI("[SPAWNER-ROLL] session end -- rolled=%llu lost=%llu sent=%llu received=%llu made=%llu refused=%llu",
                static_cast<unsigned long long>(g_counters.rolled), static_cast<unsigned long long>(g_counters.lost),
                static_cast<unsigned long long>(g_counters.sent), static_cast<unsigned long long>(g_counters.received),
                static_cast<unsigned long long>(g_counters.made), static_cast<unsigned long long>(refused));
    g_counters = Counters{};
    g_lostSaid = false;
    if (g_armed && UH::SetArmed(g_hookFn, &OnRoll, false)) g_armed = false;
    g_outbox.clear();
    for (int slot = 1; slot < coop::players::kMaxPeers; ++slot) g_slots[slot] = Slot{};
}

Counters Read() { return g_counters; }

}  // namespace coop::spawner_roll_intent
