// coop/player/hit_intent.cpp -- see coop/player/hit_intent.h.

#include "coop/player/hit_intent.h"

#include "coop/building/hit_target_building.h"
#include "coop/creatures/hit_target_creature.h"
#include "coop/element/element.h"
#include "coop/net/intent_queue.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hit_judge.h"
#include "coop/player/players_registry.h"
#include "coop/player/puppet_drive.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster_ledger.h"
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

// Set once at the shots' install, before the watch can fire a client's call.
ShotRouter g_shotRouter = nullptr;
uint32_t   g_sent = 0;   // [dev] the intents this client sent

float Dist(const FVector& a, const FVector& b) {
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// What an intent's element id names, in the order the targets are asked: a parked creature, a prop, a building piece (a health
// wall or a nail).
enum class TargetKind : uint8_t { Creature, Prop, Piece };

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

// The call's verdict, the intent sent when it is this player's hit.
sg::Verdict Claim(coop::net::Session* s, const sg::Call& c) {
    // A gun's hit is the shots' to send and to answer for: the swing claims below would make a melee intent of it.
    if (g_shotRouter) {
        sg::Verdict verdict = sg::Verdict::Run;
        if (g_shotRouter(c, verdict)) return verdict;
    }
    // The targets are asked in turn; a claim has read the swing as this machine's own player's, and hands it back.
    Swing swing;
    TargetKind kind = TargetKind::Creature;
    uint32_t eid = coop::hit_target_creature::ClientClaim(c, swing, /*swung=*/true);
    if (eid == coop::element::kInvalidId) {
        eid = coop::hit_target_prop::ClientClaim(c, swing, /*swung=*/true);
        kind = TargetKind::Prop;
    }
    if (eid == coop::element::kInvalidId) {
        eid = coop::hit_target_building::ClientClaim(c, swing);
        kind = TargetKind::Piece;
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
        // The minted record ends, so the next swing mints again.
        if (kind == TargetKind::Prop && swing.seq != 0) coop::hit_target_prop::NoteUnsent(c.object);
        return sg::Verdict::Cancel;
    }
    ++g_sent;
    if (kind != TargetKind::Prop) return sg::Verdict::Cancel;
    // A swing at a prop runs on the copy, as a throw does: the host's election of the swinger decides whose it is.
    coop::hit_target_prop::NoteSent(eid, swing.damage, swing.seq);
    return sg::Verdict::Run;
}

sg::Verdict OnAddDamagePre(const sg::Call& c) {
    coop::net::Session* s = LoadSession();
    if (!s || !s->connected() || s->role() != coop::net::Role::Client) return sg::Verdict::Run;
    const sg::Verdict verdict = Claim(s, c);
    if (verdict == sg::Verdict::Run) coop::hit_target_prop::SpareCopy(c);   // whoever hits it, a gun too
    return verdict;
}

// ---- host -----------------------------------------------------------------------------------------------------

// A sender's intents run in arrival order from a bounded queue at a bounded rate (remover_request's shape). The budget
// bounds a client's swing rate; the held item's own reload is not read.
constexpr coop::net::IntentBudget kBudget{4.0f, 2.0f};
constexpr size_t kMaxPending = 8;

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
constexpr int kMaxReasons = 24;   // the serve's own six and the judge's twelve, with room

struct Slot {
    coop::net::IntentQueue<Queued> queue;
    Reason reasons[kMaxReasons];
};
coop::roster_ledger::PerSlotState<Slot> g_slots;
uint32_t g_applied = 0;
ue_wrap::ObjKeyedCache<bool, 24> g_appliedSaid;   // the classes whose first applied hit has been said

// [dev] The drill's observer of each intent served, and the reason the last refusal gave (the wrapper that calls Serve reads it).
dev::ServedObserver g_observer = nullptr;
const char*         g_lastReason = nullptr;

// `facing` is the measured facing cosine when the refusal is the facing bound's, else NaN; the reason's first line
// carries it, so the bound's margin reads off the log.
bool Refuse(int slot, const char* why, float facing = std::nanf("")) {
    g_lastReason = why;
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
    // The element's type picks the target: a creature of a parked family, else a prop, else a health wall or a nail.
    TargetKind kind = TargetKind::Creature;
    void* target = coop::hit_target_creature::HostTarget(p.targetEid);
    if (!target) {
        target = coop::hit_target_prop::HostTarget(p.targetEid);
        kind = TargetKind::Prop;
    }
    if (!target) {
        target = coop::hit_target_building::HostTarget(p.targetEid);
        kind = TargetKind::Piece;
    }
    if (!target) return Refuse(slot, "not a hit target");

    const FVector hitLoc{p.hitLoc[0], p.hitLoc[1], p.hitLoc[2]};
    float damage = 0.f;
    const char* why = nullptr;
    // A wall's origin can lie metres from the point struck, so a piece is judged by the swing's own line, not by the origin;
    // a tall pillar's origin is at its foot, so it is judged by its body.
    const coop::hit_judge::OnTargetFn onTarget =
        kind == TargetKind::Piece ? &coop::hit_judge::OnPiece
        : kind == TargetKind::Creature && coop::hit_target_creature::JudgedByBody(target) ? &coop::hit_judge::NearBody
                                                                                           : &coop::hit_judge::NearOrigin;
    if (!coop::hit_judge::JudgeHit(slot, q.eye, q.aim, hitLoc, target, onTarget, p.damage, damage, why)) {
        // The copy the swinger shoved is converged.
        if (kind == TargetKind::Prop) coop::hit_target_prop::OnRefused(p.targetEid);
        const bool notFacing = std::strcmp(why, "not facing") == 0;
        return Refuse(slot, why, notFacing ? coop::hit_judge::FacingCosine(q.aim, q.eye, hitLoc) : std::nanf(""));
    }

    coop::net::HitIntentPayload judged = p;
    judged.damage = damage;
    if (kind == TargetKind::Prop) {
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
    const bool applied = kind == TargetKind::Piece ? coop::hit_target_building::HostApply(p.targetEid, judged)
                                                  : coop::hit_target_creature::HostApply(p.targetEid, judged, slot);
    if (!applied) return Refuse(slot, "addDamage did not run");
    ++g_applied;
    if (say) {
        g_appliedSaid.Insert(cls, true);
        UE_LOGI("creature_hit_intent: slot=%d %s=%ls damage=%.1f reach=%.0f target=%.0f facing=%.3f applied "
                "(first of its class; the rest are counted)", slot, kind == TargetKind::Piece ? "piece" : "creature",
                name.c_str(), damage, reach, away, facing);
    }
    return true;
}

void ServeQueues(coop::net::Session& s) {
    // The weapon table is built once the host's session runs, not on a client's first hit: its build reads the whole
    // table.
    static bool sWeaponsReady = false;
    if (!sWeaponsReady) sWeaponsReady = ue_wrap::weapon_catalog::Ready();
    for (int slot = 1; slot < coop::players::kMaxPeers; ++slot) {
        g_slots[slot].queue.Serve(kBudget, coop::net::NowMs, [&](const Queued& q) {
            g_lastReason = nullptr;
            const bool served = Serve(s, slot, q);
            if (g_observer) g_observer(q.req.targetEid, served, served ? nullptr : g_lastReason);
            return coop::net::Served::Done;
        });
    }
}

// ---- the watch's settle --------------------------------------------------------------------------------------

enum class Reg : uint8_t { Pending, Registered, Refused };
Reg  g_reg = Reg::Pending;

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

void SetShotRouter(ShotRouter router) { g_shotRouter = router; }

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (!session || session->role() != coop::net::Role::Client || g_reg != Reg::Pending) return;
    // A client cancels the hit by this watch; the gate refuses a watch it cannot keep for the process.
    g_reg = sg::WatchName(kRowAddDamage, kTag, &OnAddDamagePre, nullptr) ? Reg::Registered : Reg::Refused;
    if (g_reg == Reg::Registered && sg::NameWatchLive(kRowAddDamage, kTag))
        UE_LOGI("creature_hit_intent: the watch on addDamage is registered");
    else
        UE_LOGE("creature_hit_intent: the watch on addDamage is dead -- a client's hit on a host entity reaches "
                "the host's copy by no route");
}

void Tick() {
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
    // A full queue refuses before anything is read: a flood must not pay the eye read per message.
    if (g_slots[senderSlot].queue.size() >= kMaxPending) {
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
    g_slots[senderSlot].queue.Push(std::move(q), kMaxPending);   // room was checked above
}

void OnDisconnect() {
    coop::hit_target_creature::OnDisconnect();
    coop::hit_target_prop::OnDisconnect();
    coop::hit_target_building::OnDisconnect();
    g_paramsWarned = false;
    g_appliedSaid.Clear();
}

uint32_t AppliedCount() { return g_applied; }

namespace dev {
void SetServedObserver(ServedObserver fn) { g_observer = fn; }
uint32_t SentCount() { return g_sent; }
}  // namespace dev

uint32_t RefusedCount(int slot, const char* reason) {
    if (slot < 1 || slot >= coop::players::kMaxPeers || !reason) return 0;
    for (const Reason& r : g_slots[slot].reasons)
        if (r.why && std::strcmp(r.why, reason) == 0) return r.count;
    return 0;
}

}  // namespace coop::hit_intent
