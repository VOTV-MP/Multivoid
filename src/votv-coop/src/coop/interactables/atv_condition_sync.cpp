// coop/interactables/atv_condition_sync.cpp -- see header for the lane's contract (authority
// split, last-expressed edges, defer guard). This file is the policy; ue_wrap/devices/
// atv_condition owns the layout and the dispatch.

#include "coop/interactables/atv_condition_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/interactables/atv_drill_events.h"
#include "coop/interactables/atv_host_sync.h"
#include "coop/interactables/atv_sync_internal.h"
#include "coop/net/wire_key_util.h"
#include "coop/net/protocol.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/devices/atv.h"
#include "ue_wrap/devices/atv_condition.h"

#include <atomic>
#include <cmath>
#include <cstring>
#include <string>

namespace coop::atv_condition_sync {

namespace AC = ue_wrap::atv_condition;

namespace {

// The wire block is the contiguous tail of AtvStatePayload -- pinned here so the memcpy-based
// idle gate cannot drift from the struct silently.
constexpr size_t kCondOff = offsetof(coop::net::AtvStatePayload, tiresDurability);
constexpr size_t kCondBytes = sizeof(coop::net::AtvStatePayload) - kCondOff;
static_assert(kCondBytes == 72, "the condition block must be 72 bytes (and AtvEntry::lastSentCond with it)");

// Change-edge quanta -- purely visual, not correctness bounds. Dirt domain is
// 0..1 (a 1% step is invisible in the shader lerp); health domain 0..100 drives smoke
// freq/color.
constexpr float kDirtEps = 0.01f;
constexpr float kHealthEps = 0.5f;
constexpr uint64_t kPresenceTellMs = 1000;

std::atomic<unsigned long long> g_applied{0}, g_updTires{0}, g_updDirt{0}, g_updSpare{0},
    g_updHealth{0}, g_presenceSkipped{0}, g_deferred{0}, g_invalid{0};

void PayloadToSnapshot(const coop::net::AtvStatePayload& p, AC::Snapshot& s) {
    for (int i = 0; i < 4; ++i) {
        s.dur[i]  = p.tiresDurability[i];
        s.dirt[i] = p.tiresDirt[i];
        s.fixes[i] = p.tiresFixes[i];
        s.types[i] = p.tiresTypes[i];
    }
    s.bodyDirt = p.bodyDirt;
    s.spareDur = p.spareDurability;
    s.spareDirt = p.spareDirt;
    s.fuel = p.fuel;
    s.health = p.health;
    s.mask = p.tiresMask;
    s.hasSpare = p.hasSpare != 0;
    s.spareFixes = p.spareFixes;
}

// Fuel and health are the host's copy's (atv_host_sync.h). HOST taking a client syncer's block: the lower of the host's
// copy and the block, and only when the block acks the ATV's current state sequence, so a block sent before the syncer
// applied the host's last state cannot undo it; any other block leaves both as the host's copy has them. CLIENT taking a
// host block: the block's values unless the open-request gate of the ATV is shut, and the block's sequence is then the
// newest this client applied. Returns whether the host's copy lost fuel or health to the block.
// The gate is MTA's sync time context (CElement.cpp:1281-1305, bumped on a server-side write as in FixVehicle,
// CStaticFunctionDefinitions.cpp:5585-5589, a stale report dropped as in CUnoccupiedVehicleSync.cpp:285). It differs on two
// counts: MTA's driver owns the vehicle's health (CVehiclePuresyncPacket.cpp:151-171) where here the host owns the absolute,
// since a fuel can or a toolbox is an act on an item judged by the host; and the context here is a u32 in serial arithmetic
// that drops only the vitals of a block, not the whole packet.
bool ApplyVitalsRule(void* actor, const std::wstring& key, bool fromHost, const coop::net::AtvStatePayload& p,
                     AC::Snapshot& in) {
    namespace H = coop::atv_host_sync;
    const float curFuel = ue_wrap::atv::GetFuel(actor), curHealth = ue_wrap::atv::GetHealth(actor);
    const float blockFuel = in.fuel;
    namespace DE = coop::atv_drill_events;
    if (fromHost) {
        if (H::VitalsGated(key)) {
            in.fuel = curFuel;
            in.health = curHealth;
        } else {
            H::NoteAppliedStateSeq(key, p.ackSeq);
        }
        DE::Note(DE::kBlock, 1, 0, 0, curFuel, in.fuel, blockFuel);
        return false;
    }
    // Red atv_ack_off: a block's vitals are taken whatever state it acknowledges.
    static const bool s_ackOff = coop::config::ResolveEnum(::coop::config_registry::rows::atv_gate_drill) == "atv_ack_off";
    const bool acked = s_ackOff || p.ackSeq == H::CurrentStateSeq(key);
    if (acked) {
        in.fuel = std::fmin(curFuel, in.fuel);
        in.health = std::fmin(curHealth, in.health);
    } else {
        in.fuel = curFuel;
        in.health = curHealth;
    }
    DE::Note(DE::kBlock, 0, acked ? 1 : 0, 0, curFuel, in.fuel, blockFuel);
    return in.fuel < curFuel || in.health < curHealth;
}

// HOST, after a client's block lowered the copy's fuel or health: the game's own tick calls checkIfRunout for a copy that
// burns, and a copy nobody drives burns nothing. Only a fuel or health at 0 can change `empty` or `brokenn`, so the call runs
// only there, and those marks, which are the host's state and which no block carries, are published at that edge, and then
// only: a state goes out when the marks changed, not for every burn.
void RunoutEdge(void* actor, const std::wstring& key) {
    namespace H = coop::atv_host_sync;
    if (ue_wrap::atv::GetFuel(actor) > 0.f && ue_wrap::atv::GetHealth(actor) > 0.f) return;
    H::Vitals before;
    const bool read = H::ReadVitals(actor, before);
    ue_wrap::atv::CheckIfRunout(actor);
    if (read) H::PublishIfChanged(key, actor, before);
}

// The charge follows fuel's rule (ApplyVitalsRule): only the driver's copy drains by driving, so the host takes a client
// syncer's lower charge under the same ack, and a client takes the host's block unless its gate is shut. A block never fits
// a battery nor takes one out: both sides must hold one. The game repaints it (the back lights) only where it runs flat or
// comes back.
void ApplyCharge(void* actor, const std::wstring& key, bool fromHost, const coop::net::AtvStatePayload& p) {
    namespace H = coop::atv_host_sync;
    namespace A = ue_wrap::atv;
    const float cur = A::BatteryResolved() ? A::GetBattery(actor) : A::kNoBattery;
    if (cur < 0.f || !std::isfinite(p.battery) || p.battery < 0.f) return;
    const float block = A::ClampCharge(p.battery);
    float now = cur;
    if (fromHost) {
        if (!H::VitalsGated(key)) now = block;
    } else if (p.ackSeq == H::CurrentStateSeq(key)) {
        now = std::fmin(cur, block);
    }
    if (now == cur || !A::SetBattery(actor, now)) return;
    if ((now > 0.f) != (cur > 0.f)) A::CallUpdBattery(actor);
}

bool DirtGroupChanged(const AC::Snapshot& in, const AC::Snapshot& expressed) {
    if (std::memcmp(in.fixes, expressed.fixes, sizeof(in.fixes)) != 0) return true;
    for (int i = 0; i < 4; ++i)
        if (std::fabs(in.dirt[i] - expressed.dirt[i]) > kDirtEps) return true;
    return std::fabs(in.bodyDirt - expressed.bodyDirt) > kDirtEps;
}

// HOST, a client syncer's block: which wheels are on and whether the box holds a spare is the host's word. A part the
// syncer's copy does not show as the host's does keeps the host's own scalars, since the block's are of another part (a wheel
// fitted here would take the bare socket's durability), and the syncer is told by a stamp, at most once in kPresenceTellMs,
// until a block agrees (TakeHostParts).
void PresenceRule(coop::atv_sync::AtvEntry& e, AC::Snapshot& in, const AC::Snapshot& mine) {
    // The part drills' red `tell_off`: the syncer is not told.
    static const bool s_red = coop::config::ResolveEnum(::coop::config_registry::rows::atv_part_red) == "tell_off";
    if (in.mask == mine.mask && in.hasSpare == mine.hasSpare) return;
    for (int i = 0; i < 4; ++i) {
        if (!((in.mask ^ mine.mask) & (1u << i))) continue;
        in.dur[i] = mine.dur[i];
        in.dirt[i] = mine.dirt[i];
        in.fixes[i] = mine.fixes[i];
    }
    if (in.hasSpare != mine.hasSpare) {
        in.spareDur = mine.spareDur;
        in.spareDirt = mine.spareDirt;
        in.spareFixes = mine.spareFixes;
    }
    const uint64_t now = coop::atv_sync::NowMs();
    if (s_red || now < e.presenceTellMs) return;
    e.presenceTellMs = now + kPresenceTellMs;
    e.stampDue = true;
}

}  // namespace

void TakeHostParts(coop::atv_sync::AtvEntry& e, const coop::net::AtvStatePayload& p) {
    if (!p.tiresValid || (!AC::Resolved() && !AC::Resolve())) return;
    AC::Snapshot s;
    bool skip = true;
    if (!AC::Read(e.actor, s)) return;
    const uint8_t maskWas = s.mask, turned = s.mask ^ p.tiresMask;
    const bool spareTurned = s.hasSpare != (p.hasSpare != 0);
    if (!turned && !spareTurned) return;
    if (!AC::ReadSkipTireUpdate(e.actor, skip) || skip) return;  // the reducer would not run: the next stamp tries again
    // Only a part that came or went takes the block's scalars: the wear of the others is this machine's to author.
    for (int i = 0; i < 4; ++i) {
        if (!(turned & (1u << i))) continue;
        if (!std::isfinite(p.tiresDurability[i]) || !std::isfinite(p.tiresDirt[i])) return;
        s.dur[i] = p.tiresDurability[i];
        s.dirt[i] = p.tiresDirt[i];
        s.fixes[i] = p.tiresFixes[i];
    }
    if (spareTurned) {
        if (!std::isfinite(p.spareDurability) || !std::isfinite(p.spareDirt)) return;
        s.hasSpare = p.hasSpare != 0;
        s.spareDur = p.spareDurability;
        s.spareDirt = p.spareDirt;
        s.spareFixes = p.spareFixes;
    }
    s.mask = p.tiresMask;
    if (!AC::WriteAccumulators(e.actor, s) || !AC::WritePresence(e.actor, s.mask, s.hasSpare)) return;
    if (spareTurned) AC::CallVerb(e.actor, AC::Verb::UpdSpareTire);
    if (turned) AC::CallVerb(e.actor, AC::Verb::UpdTires);
    e.condExpressedSeeded = false;  // the next block applied to this copy seeds its baseline from the actor again
    UE_LOGI("atv_condition: the parts of the ATV this machine syncs are the host's now (mask %02X -> %02X, spare %d)",
            maskWas, s.mask, s.hasSpare ? 1 : 0);
}

// Up to the next tenth: an idle ATV under its solar panel or its lights sends a block every few seconds and not every
// tick, and a syncer's block never takes from the host's copy more than was spent.
float WireCharge(void* actor) {
    const float v = ue_wrap::atv::GetBattery(actor);
    return v < 0.f ? ue_wrap::atv::kNoBattery : std::ceil(ue_wrap::atv::ClampCharge(v) * 10.f) / 10.f;
}

void FillPayload(void* actor, coop::net::AtvStatePayload& p) {
    // p arrives memset(0) from ReadPayload -- tiresValid is already 0, which IS the honest
    // "producer carried nothing" value. Only a COMPLETE read flips it.
    if (!AC::Resolved() && !AC::Resolve()) {
        static bool warned = false;
        if (!warned) { warned = true;
            UE_LOGW("atv_condition: fill with unresolved layout -- payloads ship tiresValid=0 "
                    "this session (receivers keep their local state)"); }
        return;
    }
    AC::Snapshot s;
    if (!AC::Read(actor, s)) {
        static bool warned = false;
        if (!warned) { warned = true;
            UE_LOGW("atv_condition: actor read failed at fill (array head unreadable) -- "
                    "shipping tiresValid=0 for it"); }
        return;
    }
    for (int i = 0; i < 4; ++i) {
        p.tiresDurability[i] = s.dur[i];
        p.tiresDirt[i]  = s.dirt[i];
        p.tiresFixes[i] = s.fixes[i];
        p.tiresTypes[i] = s.types[i];
    }
    p.bodyDirt = s.bodyDirt;
    p.spareDurability = s.spareDur;
    p.spareDirt = s.spareDirt;
    p.fuel = s.fuel;
    p.health = s.health;
    p.battery = WireCharge(actor);
    p.tiresMask = s.mask;
    p.hasSpare = s.hasSpare ? 1 : 0;
    p.spareFixes = s.spareFixes;
    p.tiresValid = 1;
}

void ApplyPayload(coop::atv_sync::AtvEntry& e, const coop::net::AtvStatePayload& p, bool fromHost) {
    using coop::atv_sync::AtvEntry;
    if (!p.tiresValid) {
        g_invalid.fetch_add(1, std::memory_order_relaxed);
        return;  // the producer could not read; keeping local state IS the contract
    }
    if (!AC::Resolved() && !AC::Resolve()) return;  // fill already warned once
    void* actor = e.actor;
    if (!actor) return;
    const std::wstring key = coop::net::StringFromWireKey(p.key);

    // Seed the last-expressed baseline FROM THE ACTOR: first apply for this
    // entry, or the entry repointed to a new actor after an index rebuild. A save-loaded
    // joiner whose world already matches the host thus fires NO verb on its first packet.
    if (!e.condExpressedSeeded || e.condExpressedActor != actor) {
        AC::Snapshot seeded;
        if (!AC::Read(actor, seeded)) {
            // Cannot establish a baseline -> writing accumulators is still safe (values,
            // no verbs), but no verb may fire against an unknown rig state. Retry next apply.
            // Say so once -- a permanently unreadable receiver actor must not
            // look healthy in the counters.
            static bool warned = false;
            if (!warned) { warned = true;
                UE_LOGW("atv_condition: receiver actor unreadable at seed -- values-only "
                        "applies until it reads (no verbs will fire)"); }
            AC::Snapshot in;
            PayloadToSnapshot(p, in);
            const bool fell = ApplyVitalsRule(actor, key, fromHost, p, in);
            ApplyCharge(actor, key, fromHost, p);
            AC::WriteAccumulators(actor, in);
            if (fell) RunoutEdge(actor, key);
            g_applied.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        e.condExpressed = seeded;
        e.condExpressedSeeded = true;
        e.condExpressedActor = actor;
    }

    AC::Snapshot in;
    PayloadToSnapshot(p, in);

    // The 13 floats reach engine fields and the HOST SAVE raw, and a NaN
    // would ALSO disable this lane's own edges forever (fabs(NaN-x)>eps is false) -- values
    // poison while no verb re-derives. Non-finite is the same symmetric garbage filter the
    // rest of the wire uses: refuse the BLOCK as tiresValid=0 does, keep the packet's pose half.
    {
        const float* fs[] = { &in.dur[0], &in.dur[1], &in.dur[2], &in.dur[3],
                              &in.dirt[0], &in.dirt[1], &in.dirt[2], &in.dirt[3],
                              &in.bodyDirt, &in.spareDur, &in.spareDirt, &in.fuel, &in.health };
        for (const float* f : fs) {
            if (!std::isfinite(*f)) {
                g_invalid.fetch_add(1, std::memory_order_relaxed);
                static bool warned = false;
                if (!warned) { warned = true;
                    UE_LOGW("atv_condition: non-finite float in a condition block "
                            "-- block refused (counted as invalid)"); }
                return;
            }
        }
    }
    // CLIENT-SCOPED domain clamps. Per the standing rule the
    // HOST may cheat and we relay it -- so a bound on the host's own values would be a bug;
    // only a client syncer's values are clamped to the game's own domains before they can
    // reach the host's persisted fields; the re-send to the other clients is built from the
    // host's copy after that (atv_sync.cpp). Health reaches -1 in the game.
    if (!fromHost) {
        auto c01  = [](float& v) { if (v < 0.f) v = 0.f; else if (v > 1.f)   v = 1.f; };
        auto c100 = [](float& v) { if (v < 0.f) v = 0.f; else if (v > 100.f) v = 100.f; };
        for (int i = 0; i < 4; ++i) {
            c100(in.dur[i]); c01(in.dirt[i]);
            if (in.fixes[i] < -1) in.fixes[i] = -1; else if (in.fixes[i] > 3) in.fixes[i] = 3;  // the game's own range, as the part lane bounds it
        }
        c01(in.bodyDirt); c100(in.spareDur); c01(in.spareDirt); c100(in.fuel);
        if (in.health < -1.f) in.health = -1.f; else if (in.health > 100.f) in.health = 100.f;
    }
    const bool vitalFell = ApplyVitalsRule(actor, key, fromHost, p, in);
    ApplyCharge(actor, key, fromHost, p);

    const AC::Snapshot& ex = e.condExpressed;
    // Presence is the host's: every block a client receives carries the host's own copy's, whoever syncs the ATV.
    static const bool s_ejectRed = coop::config::ResolveFlag(coop::config_registry::rows::atv_eject_red);
    const bool applyPresence = fromHost != s_ejectRed;  // red arm: the rule inverted

    // Change groups vs the EXPRESSED baseline, over the WRITTEN set only (presence
    // terms leave the groups entirely when presence is not applied, else updTires would refire
    // at 20 Hz until the syncer's copy shows the host's parts).
    // A copy can change without the baseline (its own game's body, TakeHostParts), so presence that is applied is held
    // against the copy itself too, and either difference is an edge.
    uint8_t haveMask = ex.mask;
    bool haveSpare = ex.hasSpare;
    AC::Snapshot have;
    // [dev] atv_eject_after_red: presence is held against the baseline alone.
    static const std::string s_after = coop::config::ResolveEnum(coop::config_registry::rows::atv_eject_after_red);
    static const bool s_copyRed = s_after == "copy" || s_after == "both";
    if (AC::Read(actor, have)) {
        if (!s_copyRed) {
            haveMask = have.mask;
            haveSpare = have.hasSpare;
        }
        if (!applyPresence && (in.mask != haveMask || in.hasSpare != haveSpare)) {
            const auto n = g_presenceSkipped.fetch_add(1, std::memory_order_relaxed) + 1;
            if (n == 1 || n % 100 == 0)
                UE_LOGI("atv_condition: a client syncer's copy does not show the host's parts yet (mask %02X vs %02X "
                        "here, spare %d vs %d) -- the host's stand and a stamp tells it, x%llu",
                        in.mask, haveMask, in.hasSpare ? 1 : 0, haveSpare ? 1 : 0, n);
        }
        if (!fromHost) PresenceRule(e, in, have);
    }
    const bool maskDiffers = in.mask != ex.mask || in.mask != haveMask;
    const bool spareDiffers = in.hasSpare != ex.hasSpare || in.hasSpare != haveSpare;
    const bool presenceDiffers = maskDiffers || spareDiffers;
    const bool typesDiffer = std::memcmp(in.types, ex.types, sizeof(in.types)) != 0;
    const bool groupTires = applyPresence && (maskDiffers || typesDiffer);
    const bool groupDirt = DirtGroupChanged(in, ex);
    const bool groupSpare = (applyPresence && spareDiffers) ||
                            in.spareFixes != ex.spareFixes ||
                            std::fabs(in.spareDirt - ex.spareDirt) > kDirtEps;
    const bool groupHealth = std::fabs(in.health - ex.health) > kHealthEps;

    // Fields first, always: values are cheap truth; verbs are the gated part.
    AC::WriteAccumulators(actor, in);
    if (applyPresence && presenceDiffers)
        AC::WritePresence(actor, in.mask, in.hasSpare);
    if (vitalFell) RunoutEdge(actor, key);   // the host's copy lost fuel or health to a client's block
    g_applied.fetch_add(1, std::memory_order_relaxed);

    if (!(groupTires || groupDirt || groupSpare || groupHealth)) return;

    // The defer guard: skipTireUpdate is measured writer-less and default-FALSE,
    // but if some future external writer sets it, the reducers no-op silently -- so defer
    // rather than dispatch into a no-op, and retry on the next apply (the expressed baseline
    // has not advanced, so the same edges recompute).
    bool skip = true;
    if (!AC::ReadSkipTireUpdate(actor, skip)) skip = true;
    if (skip) {
        const auto n = g_deferred.fetch_add(1, std::memory_order_relaxed) + 1;
        if (n == 1)
            UE_LOGW("atv_condition: skipTireUpdate reads TRUE at apply -- verbs deferred "
                    "(measured writer-less; an external writer exists if you see this)");
        return;  // the expressed baseline did not advance, so the same edges recompute next apply
    }

    // Verb order: spare first (chains updDirt), tires second (also chains updDirt), bare
    // updDirt only when neither heavy verb ran. Expression advances per group WITH its verb.
    bool dirtExpressed = false;
    if (groupSpare) {
        if (AC::CallVerb(actor, AC::Verb::UpdSpareTire)) {
            g_updSpare.fetch_add(1, std::memory_order_relaxed);
            // hasSpare is PRESENCE -- advancing its expression on a
            // non-host packet (groupSpare can fire via fixes/dirt alone) records a value
            // that was never WRITTEN, and the host's later legitimate edge then compares
            // equal and never lands. Advance presence expression only when presence applied.
            if (applyPresence) e.condExpressed.hasSpare = in.hasSpare;
            e.condExpressed.spareFixes = in.spareFixes;
            e.condExpressed.spareDirt = in.spareDirt;
            e.condExpressed.spareDur = in.spareDur;
            dirtExpressed = true;  // updSpareTire ends in updDirt (measured)
        }
    }
    if (groupTires) {
        // Capture the FROM value before advancing: `ex` references e.condExpressed, so
        // logging after the advance printed "0B -> 0B" (caught in run B-solo, 19:26:59).
        const uint8_t maskWas = haveMask;
        if (AC::CallVerb(actor, AC::Verb::UpdTires)) {
            g_updTires.fetch_add(1, std::memory_order_relaxed);
            e.condExpressed.mask = in.mask;
            std::memcpy(e.condExpressed.types, in.types, sizeof(in.types));
            dirtExpressed = true;  // updTires contains updDirt (measured)
            UE_LOGI("atv_condition: updTires dispatched (mask %02X -> %02X) -- presence edge "
                    "from the host's own copy", maskWas, in.mask);
        }
    }
    if (groupDirt && !dirtExpressed) {
        if (AC::CallVerb(actor, AC::Verb::UpdDirt)) {
            g_updDirt.fetch_add(1, std::memory_order_relaxed);
            dirtExpressed = true;
        }
    }
    if (dirtExpressed) {
        std::memcpy(e.condExpressed.fixes, in.fixes, sizeof(in.fixes));
        std::memcpy(e.condExpressed.dirt, in.dirt, sizeof(in.dirt));
        e.condExpressed.bodyDirt = in.bodyDirt;
    }
    if (groupHealth) {
        if (AC::CallVerb(actor, AC::Verb::UpdHealth)) {
            g_updHealth.fetch_add(1, std::memory_order_relaxed);
            e.condExpressed.health = in.health;
        }
    }
    // fuel and the spare/tire durabilities have no verb: no expression to advance (values
    // were written above; nothing derives from them at apply time).
}

bool CondChangedSinceLastSend(const coop::atv_sync::AtvEntry& e,
                              const coop::net::AtvStatePayload& p) {
    if (!e.haveLastSentCond) return true;
    return std::memcmp(e.lastSentCond,
                       reinterpret_cast<const uint8_t*>(&p) + kCondOff, kCondBytes) != 0;
}

void NoteSent(coop::atv_sync::AtvEntry& e, const coop::net::AtvStatePayload& p) {
    std::memcpy(e.lastSentCond, reinterpret_cast<const uint8_t*>(&p) + kCondOff, kCondBytes);
    e.haveLastSentCond = true;
}

Counters ReadCounters() {
    Counters c;
    c.applied = g_applied.load();
    c.updTiresCalled = g_updTires.load();
    c.updDirtCalled = g_updDirt.load();
    c.updSpareCalled = g_updSpare.load();
    c.updHealthCalled = g_updHealth.load();
    c.presenceSkippedDiffering = g_presenceSkipped.load();
    c.deferred = g_deferred.load();
    c.invalidBlocks = g_invalid.load();
    return c;
}

}  // namespace coop::atv_condition_sync
