// coop/player/hit_intent.cpp -- see coop/player/hit_intent.h.

#include "coop/player/hit_intent.h"

#include "coop/creatures/hit_target_creature.h"
#include "coop/element/element.h"
#include "coop/net/intent_queue.h"
#include "coop/player/hand_item.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hit_judge.h"
#include "coop/player/players_registry.h"
#include "coop/player/puppet_drive.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster_ledger.h"
#include "coop/props/gun_sync.h"
#include "coop/props/hit_target_prop.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/obj_keyed_cache.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/hit_result.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/weapon_catalog.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>

namespace coop::hit_intent {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace sg = ue_wrap::script_gate;
using ue_wrap::FVector;

UE_FACT_FN(kRowAddDamage, "hit_intent", nullptr, L"addDamage", AnyClass);
constexpr int kTag = 0x43484954;  // 'CHIT'

std::atomic<coop::net::Session*> g_session{nullptr};
coop::net::Session* LoadSession() { return g_session.load(std::memory_order_acquire); }

float Dist(const FVector& a, const FVector& b) {
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// ---- client ---------------------------------------------------------------------------------------------------

bool g_paramsWarned = false;

// A parameter's storage in the call: the caller's, for an out or reference parameter, else the frame's own slot.
const uint8_t* ParamBytes(const sg::Call& c, int32_t offset) {
    if (offset < 0 || !c.locals) return nullptr;
    const uint8_t* out = sg::OutParamPtr(c, offset);
    return out ? out : c.locals + offset;
}

// Where addDamage's parameters sit in one class's function. The watch is on every class's addDamage, and the
// functions of the creature families and of the prop classes that declare their own alternate, so each is held on
// its own.
struct ParamLayout {
    int32_t actor = -1, damage = -1, impact = -1, hit = -1, hitSize = -1;
};

const ParamLayout& LayoutOf(void* function) {
    static ue_wrap::ObjKeyedCache<ParamLayout, 16> sLayouts;
    if (const ParamLayout* held = sLayouts.Find(function)) return *held;
    ParamLayout l;
    l.actor = R::FindParamOffset(function, L"actor");
    l.damage = R::FindParamOffset(function, L"damage");
    l.impact = R::FindParamOffset(function, L"impact");
    l.hit = R::FindParamOffset(function, L"hit");
    l.hitSize = R::FindParamSize(function, L"hit");
    return sLayouts.Insert(function, l);
}

// The point the swing struck: the call's `hit` parameter's impact point, else the mirror's own location.
FVector HitPoint(const sg::Call& c, const ParamLayout& layout) {
    const uint8_t* bytes = ParamBytes(c, layout.hit);
    ue_wrap::hit_result::Hit hit;
    if (bytes && layout.hitSize > 0 && ue_wrap::hit_result::Parse(bytes, layout.hitSize, &hit)) {
        const FVector& p = hit.location;
        if (std::isfinite(p.X) && std::isfinite(p.Y) && std::isfinite(p.Z) && (p.X != 0.f || p.Y != 0.f || p.Z != 0.f))
            return p;
    }
    FVector at{};
    E::TryGetActorLocation(c.object, at);
    return at;
}

sg::Verdict OnAddDamagePre(const sg::Call& c) {
    coop::net::Session* s = LoadSession();
    if (!s || !s->connected()) return sg::Verdict::Run;
    // A copy of another player's crossbow bolt (coop/props/gun_sync) is owned by a gun, and deals no damage on any
    // peer: the shooter's own bolt's hit is the one this lane carries.
    {
        const ParamLayout& layout = LayoutOf(c.function);
        const uint8_t* bytes = ParamBytes(c, layout.actor);
        void* const damager = bytes ? *reinterpret_cast<void* const*>(bytes) : nullptr;
        if (damager && coop::gun_sync::IsCopyDamager(damager)) return sg::Verdict::Cancel;
    }
    if (s->role() != coop::net::Role::Client) return sg::Verdict::Run;
    // The targets are asked in turn; a claim has read the swing as this machine's own player's, and hands it back.
    Swing swing;
    bool byProp = false;
    uint32_t eid = coop::hit_target_creature::ClientClaim(c, swing);
    if (eid == coop::element::kInvalidId) {
        eid = coop::hit_target_prop::ClientClaim(c, swing);
        byProp = true;
    }
    if (eid == coop::element::kInvalidId) return sg::Verdict::Run;
    if (eid == kClaimedUnsent) return sg::Verdict::Cancel;

    coop::net::HitIntentPayload p{};
    p.targetEid = eid;
    p.verb = coop::net::kHitVerbAddDamage;
    p.seq = swing.seq;
    p.damage = swing.damage;
    p.hitLoc[0] = swing.hitLoc.X;
    p.hitLoc[1] = swing.hitLoc.Y;
    p.hitLoc[2] = swing.hitLoc.Z;
    p.impact[0] = swing.impact.X;
    p.impact[1] = swing.impact.Y;
    p.impact[2] = swing.impact.Z;

    if (!s->SendReliableToSlot(0, coop::net::ReliableKind::HitIntent, &p, sizeof(p))) {
        UE_LOGW("creature_hit_intent: the hit on target %u was not sent", p.targetEid);
        if (byProp) coop::hit_target_prop::NoteUnsent(c.object);   // the minted record ends, so the next swing mints again
        return sg::Verdict::Cancel;
    }
    if (!byProp) return sg::Verdict::Cancel;
    // A swing at a prop runs on the copy, as a throw does: the host's election of the swinger decides whose it is.
    coop::hit_target_prop::NoteSent(eid, swing.damage, swing.seq);
    return sg::Verdict::Run;
}

// ---- host -----------------------------------------------------------------------------------------------------

// A sender's intents run in arrival order from a bounded queue at a bounded rate (remover_request's shape). The budget
// bounds a client's swing rate; the held item's own reload is not read.
constexpr coop::net::IntentBudget kBudget{4.0f, 2.0f};
constexpr size_t kMaxPending = 8;
// A fun gun's hits (a hit sent while the sender holds one) run from their own queue: a shotgun's pellets and an
// automatic's rate come many to a second, each judged as a swing is and capped at the gun's own damage.
constexpr coop::net::IntentBudget kGunBudget{24.0f, 20.0f};
constexpr size_t kGunMaxPending = 32;

// An intent with the sender's eye and its unit aim vector as the host held them when the intent arrived: it is judged
// against the pose the swing was made at, not the pose of the tick that serves it.
struct Queued {
    coop::net::HitIntentPayload req;
    FVector eye{};
    FVector aim{};
    bool haveEye = false;
};

// One refusal reason of one sender: counted, said on its first.
struct Reason {
    const char* why = nullptr;
    uint32_t count = 0;
};
constexpr int kMaxReasons = 24;   // the serve's own six and the judge's eleven, with room

struct Slot {
    coop::net::IntentQueue<Queued> queue;
    coop::net::IntentQueue<Queued> gunQueue;
    Reason reasons[kMaxReasons];
};
coop::roster_ledger::PerSlotState<Slot> g_slots;
uint32_t g_applied = 0;
ue_wrap::ObjKeyedCache<bool, 24> g_appliedSaid;   // the classes whose first applied hit has been said

// `facing` is the measured facing cosine when the refusal is the facing bound's, else NaN; the reason's first line
// carries it, so the bound's margin reads off the log.
bool Refuse(int slot, const char* why, float facing = std::nanf("")) {
    if (slot < 1 || slot >= coop::players::kMaxPeers) return false;
    Slot& sl = g_slots[slot];
    for (Reason& r : sl.reasons) {
        if (r.why && std::strcmp(r.why, why) != 0) continue;
        if (!r.why) {
            r.why = why;
            if (std::isfinite(facing))
                UE_LOGI("creature_hit_intent: slot=%d refused %s facing=%.3f (the bound is %.3f)", slot, why, facing,
                        coop::hit_judge::kFacingCosine);
            else
                UE_LOGI("creature_hit_intent: slot=%d refused %s", slot, why);
        }
        ++r.count;
        return false;
    }
    return false;
}

// True when the intent was served; false when it was refused (counted, and said once per reason).
bool Serve(coop::net::Session& s, int slot, const Queued& q) {
    const coop::net::HitIntentPayload& p = q.req;
    if (!s.IsSlotWorldReady(slot)) return Refuse(slot, "slot not world-ready");
    if (!q.haveEye) return Refuse(slot, "no eye");
    if (p.verb != coop::net::kHitVerbAddDamage) return Refuse(slot, "unjudged verb");
    // The element's type picks the target: a creature of a parked family, else a prop.
    void* target = coop::hit_target_creature::HostTarget(p.targetEid);
    const bool isCreature = target != nullptr;
    if (!target) target = coop::hit_target_prop::HostTarget(p.targetEid);
    if (!target) return Refuse(slot, "not a hit target");

    const FVector hitLoc{p.hitLoc[0], p.hitLoc[1], p.hitLoc[2]};
    float damage = 0.f;
    const char* why = nullptr;
    if (!coop::hit_judge::JudgeHit(slot, q.eye, q.aim, hitLoc, target, p.damage, damage, why)) {
        if (!isCreature) coop::hit_target_prop::OnRefused(p.targetEid);   // the copy the swinger shoved is converged
        const bool notFacing = std::strcmp(why, "not facing") == 0;
        return Refuse(slot, why, notFacing ? coop::hit_judge::FacingCosine(q.aim, q.eye, hitLoc) : std::nanf(""));
    }

    coop::net::HitIntentPayload judged = p;
    judged.damage = damage;
    if (!isCreature) {
        const char* applyWhy = nullptr;
        if (!coop::hit_target_prop::HostApply(p.targetEid, static_cast<uint8_t>(slot), judged, applyWhy)) {
            coop::hit_target_prop::OnRefused(p.targetEid);
            return Refuse(slot, applyWhy);
        }
        return true;
    }

    // The first applied hit of a class says what it measured; the rest are counted (g_applied). Read before the
    // hit, which may kill the creature.
    void* const cls = R::ClassOf(target);
    const bool say = !g_appliedSaid.Find(cls);
    float reach = 0.f, away = 0.f, facing = 0.f;
    std::wstring name;
    if (say) {
        FVector at{};
        E::TryGetActorLocation(target, at);
        reach = Dist(q.eye, hitLoc);
        away = Dist(hitLoc, at);
        facing = coop::hit_judge::FacingCosine(q.aim, q.eye, hitLoc);
        name = R::ClassNameOf(target);
    }
    if (!coop::hit_target_creature::HostApply(p.targetEid, judged)) return Refuse(slot, "addDamage did not run");
    ++g_applied;
    if (say) {
        g_appliedSaid.Insert(cls, true);
        UE_LOGI("creature_hit_intent: slot=%d creature=%ls damage=%.1f reach=%.0f target=%.0f facing=%.3f applied "
                "(first of its class; the rest are counted)", slot, name.c_str(), damage, reach, away, facing);
    }
    return true;
}

void ServeQueues(coop::net::Session& s) {
    // The weapon table is built once the host's session runs, not on a client's first hit: its build finds the table
    // by walking every object.
    static bool sWeaponsReady = false;
    if (!sWeaponsReady) sWeaponsReady = ue_wrap::weapon_catalog::Ready();
    for (int slot = 1; slot < coop::players::kMaxPeers; ++slot) {
        g_slots[slot].queue.Serve(kBudget, coop::net::NowMs, [&](const Queued& q) {
            Serve(s, slot, q);
            return coop::net::Served::Done;
        });
        // A gun's hits come many at once: as many as its budget allows in a tick.
        for (int n = 0; n < 8 && !g_slots[slot].gunQueue.empty(); ++n) {
            const size_t before = g_slots[slot].gunQueue.size();
            g_slots[slot].gunQueue.Serve(kGunBudget, coop::net::NowMs, [&](const Queued& q) {
                Serve(s, slot, q);
                return coop::net::Served::Done;
            });
            if (g_slots[slot].gunQueue.size() == before) break;   // out of budget this tick
        }
    }
}

// ---- the watch's settle --------------------------------------------------------------------------------------

enum class Reg : uint8_t { Pending, Registered, Refused };
Reg  g_reg = Reg::Pending;
bool g_settled = false;

}  // namespace

bool ReadLocalSwing(const sg::Call& c, Swing& out) {
    const ParamLayout& layout = LayoutOf(c.function);
    const uint8_t* actorAt = ParamBytes(c, layout.actor);
    const uint8_t* damageAt = ParamBytes(c, layout.damage);
    const uint8_t* impactAt = ParamBytes(c, layout.impact);
    if (!actorAt || !damageAt || !impactAt) {
        if (!g_paramsWarned) {
            g_paramsWarned = true;
            UE_LOGW("creature_hit_intent: the addDamage parameters did not resolve -- a client's hit on a host "
                    "entity is not sent");
        }
        return false;
    }
    // Only this machine's own player authors a hit here, whoever called: the drill's reflected call too.
    void* actor = nullptr;
    std::memcpy(&actor, actorAt, sizeof(actor));
    if (!coop::players::Registry::Get().IsLocal(actor)) return false;

    out.hitLoc = HitPoint(c, layout);
    std::memcpy(&out.damage, damageAt, sizeof(out.damage));
    std::memcpy(&out.impact, impactAt, sizeof(out.impact));
    return true;
}

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (!session || g_reg != Reg::Pending) return;
    // A client cancels the hit by this watch; on the host it only refuses a bolt copy's damage (coop/props/gun_sync).
    // The gate refuses a watch it cannot keep for the process.
    g_reg = sg::WatchName(kRowAddDamage, kTag, &OnAddDamagePre, nullptr) ? Reg::Registered : Reg::Refused;
}

void Tick() {
    if (!g_settled && g_reg != Reg::Pending) {
        if (g_reg == Reg::Registered) sg::ResolvePendingNames();
        if (g_reg == Reg::Registered && sg::NameWatchLive(kRowAddDamage, kTag)) {
            g_settled = true;
            UE_LOGI("creature_hit_intent: the watch on addDamage is live");
        } else if (g_reg == Reg::Refused || sg::NameWatchSettled(kRowAddDamage, kTag)) {
            g_settled = true;
            UE_LOGE("creature_hit_intent: the watch on addDamage is dead -- a client's hit on a host entity reaches "
                    "the host's copy by no route");
        }
    }
    coop::net::Session* s = LoadSession();
    if (s && s->running() && s->role() == coop::net::Role::Host) ServeQueues(*s);
}

void OnIntent(int senderSlot, const coop::net::HitIntentPayload& payload) {
    coop::net::Session* s = LoadSession();
    if (!s || s->role() != coop::net::Role::Host) {
        UE_LOGW("creature_hit_intent: HitIntent received on a non-host -- dropping");
        return;
    }
    // Slot 0 is the host, whose own swings never arrive over the wire.
    if (senderSlot < 1 || senderSlot >= coop::players::kMaxPeers) return;
    const bool gun = coop::hand_item::HeldClassIsA(static_cast<uint8_t>(senderSlot), L"prop_funGun_C");
    coop::net::IntentQueue<Queued>& queue = gun ? g_slots[senderSlot].gunQueue : g_slots[senderSlot].queue;
    const size_t cap = gun ? kGunMaxPending : kMaxPending;
    // A full queue refuses before anything is read: a flood must not pay the eye read per message.
    if (queue.size() >= cap) {
        Refuse(senderSlot, "queue full");
        return;
    }
    Queued q;
    q.req = payload;
    // Only a puppet that has had its first pose has an eye: before it, it stands at its spawn point. The aim is the
    // newest the stream carried, not the interpolated one, which trails it.
    coop::RemotePlayer& rp = coop::puppet_drive::Puppet(senderSlot);
    q.haveEye = rp.valid() && rp.HasPose() && rp.TryGetEyePosition(q.eye);
    if (q.haveEye) q.aim = rp.GetLatestAimDirection();
    queue.Push(std::move(q), cap);   // room was checked above
}

void OnDisconnect() {
    coop::hit_target_creature::OnDisconnect();
    coop::hit_target_prop::OnDisconnect();
    g_paramsWarned = false;
    g_appliedSaid.Clear();
}

uint32_t AppliedCount() { return g_applied; }

uint32_t RefusedCount(int slot, const char* reason) {
    if (slot < 1 || slot >= coop::players::kMaxPeers || !reason) return 0;
    for (const Reason& r : g_slots[slot].reasons)
        if (r.why && std::strcmp(r.why, reason) == 0) return r.count;
    return 0;
}

}  // namespace coop::hit_intent
