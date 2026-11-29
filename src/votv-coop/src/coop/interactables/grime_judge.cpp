// coop/interactables/grime_judge.cpp -- see coop/interactables/grime_judge.h.

#include "coop/interactables/grime_judge.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/intent_authority.h"
#include "coop/interactables/grime_decal_wire.h"
#include "coop/interactables/grime_decal_drain.h"
#include "coop/interactables/grime_decal_host.h"
#include "coop/net/intent_bucket.h"
#include "coop/net/intent_queue.h"
#include "coop/net/refusal_tally.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"  // PerSlotState
#include "coop/session/net_pump.h"      // IsInAnnouncedWorld: a client's own world load runs natively
#include "coop/world/weather_rain.h"

#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile_names.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/core/ufunction_hook.h"
#include "ue_wrap/devices/grime.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace coop::grime_judge {
namespace {

namespace E  = ue_wrap::engine;
namespace G  = ue_wrap::grime;
namespace HI = coop::hand_item;
namespace PU = ue_wrap::prop_use;

// ---- the game's own numbers, each with the line of the Blueprint dump it stands on ----------------------------------
// The look-at trace every hand verb reads through: mainPlayer.armLength, 200 (mainPlayer.cpp:33, set to 200 again with
// nothing equipped, :15086; a weapon's row sets its own, :14960, and a sponge is no weapon).
constexpr float kArmLengthCm = 200.0f;
// The sponge overlaps a sphere of this radius at the trace's hit (prop_sponge.cpp:134); the wall fixer one of 5, and
// repairs the nearest of what it holds (prop_wallfixer.cpp:134-157).
constexpr float kSpongeRadiusCm = 15.0f;
constexpr float kFixerRadiusCm = 5.0f;
// The pressure washer (prop_waterShooter_C) cleans with no stroke of its own: held down, its tick throws prop_sponge_p_C drops
// from its holder's camera at 5000 uu/s (prop_waterShooter dump, ReceiveTick), and a drop that hits overlaps a sphere of 20
// and calls cleansponge with `strength * (speed / 50000) / mass` (prop_sponge_p dump, lines 28-38). That is far below a
// soaped sponge's stroke, so the sponge's step bounds a drop too; only the reach differs: a drop lands where it flies.
// Provisional: the throw's range is not read from the game; the rig's spray stood 3 m off, and every grant logs its distance.
constexpr float kSprayRadiusCm = 20.0f;
constexpr float kSprayReachCm = 1500.0f;
// One call's fall of a sponge: grime_C::clean takes `Sub * cleanStrength * 1.2` (lines 220-222 of the grime_C dump); the sponge's Sub is
// getStrength * 4 (prop_sponge.cpp:134), and getStrength is the sponge's `strength` and double that with soap
// (prop_sponge.cpp:756-761). `strength` is read from the held class's default object (ue_wrap/actors/prop_use): 1.5 on the base
// sponge (prop_sponge.cpp:9), 3 on solto, 100 on mega, and no Blueprint writes it on an instance. The dump prints getStrength's
// output parameter and the property under one name; its bytecode returns the property: the block at @122 sets the out variable
// from the instance variable `strength`, the one at @48 from `strength * 2` when `soapAmount > 0` (the
// control-flow dump of prop_sponge's getStrength).
constexpr float kSpongeSoapFactor = 2.0f;
constexpr float kSpongeSubFactor = 4.0f;
constexpr float kCleanFactor = 1.2f;
// The wall fixer's fall is a flat 10 (grime_crack.cpp:875; its `concrete > 0` is the client's, which the host does not read).
constexpr float kFixerStepCm = 10.0f;
// The rain's call is clean(nullptr, 2, true) (daynightCycle.cpp:973): a fall of 2 * cleanStrength * 1.2.
constexpr float kRainSub = 2.0f;
// The rain's own test, repeated on the host's copy: a pass washes every grime decal within 10000 of the LOCAL camera
// (daynightCycle.cpp:1609), skips resistRain ones (:945), and a decal whose trace 2500 up from 25 ahead of it hits a
// WorldStatic object is roofed and left alone (:953-963); the pass runs from a 2 s looping timer (:1384), and each tick
// takes a random part of what is in range (:1620-1624), so a decal is washed at most once a period.
constexpr float kRainRadiusCm = 10000.0f;
constexpr float kRainRoofForwardCm = 25.0f;
constexpr float kRainRoofTraceCm = 2500.0f;
constexpr uint64_t kRainPeriodMs = 2000;
// Provisional: a per-key rain cadence forgives this much of the period (frame jitter, the transport's batching); no run has
// read it. A reach adds this beyond the tool's trace, its overlap and the decal's box (the pose allowance is the authority's
// own); the measure run's strokes stood 432 uu from the decal, and every grant logs that distance with the reach allowed, so
// the slack is read from the next run.
constexpr uint64_t kRainPeriodSlackMs = 250;
constexpr float kReachSlackCm = 100.0f;
// A fall that lands within this of the host's value minus the step is no cut: float arithmetic on both sides.
constexpr float kStepEps = 0.01f;

// A sender's asks run from one ordered queue at a bounded rate, sized per DECAL: a sponge stroke lowers every cleanable decal in
// its sphere, and each is an element of its own with an ask of its own. A stroke's decals, as measured: the client_sponge arm's
// layered spot queued at most 6 decals at once (its `grime-judge: queue peak=` line, read on the rig). The game's sponge loop
// strikes 4 a second (prop_sponge dump line 87; the measure run read 3.3 a second per decal), so a player stroking such a spot asks
// 4 x 6 = 24 a second. The budget is twice that, 48 a second with a burst of 48 (eight strokes of 6 at once), and a tick serves
// every head the bucket holds a token for, so the rate served is the budget's and no frame rate's. A human's sponge over a wider
// cluster is the reading still to take: the peak line says what any drill's strokes needed.
constexpr size_t kStrokeDecals = 6;
constexpr float kStrokesPerSecond = 4.0f;
constexpr float kAsksPerSecond = 2.0f * kStrokesPerSecond * static_cast<float>(kStrokeDecals);
constexpr coop::net::IntentBudget kBudget{kAsksPerSecond, kAsksPerSecond};
// The decals one sender may have queued; an ask of a decal already queued is folded into it. A second of strokes names at most 4
// strokes x 6 decals at each of 5 places (a sweep of the sponge along a wall) = 120, so 128: a client's frame hitch that delivers
// that second at once is queued whole, and only a rain pass's hundreds (answered with the host's value) pass it.
constexpr size_t kMaxPending = 128;
// How long a head waits for its sender's first pose before it is refused.
constexpr uint64_t kNoBodyBoundMs = 10000;

constexpr const wchar_t* kSpongeCls = L"prop_sponge_C";
constexpr const wchar_t* kFixerCls = L"prop_wallfixer_C";
constexpr const wchar_t* kSprayCls = L"prop_waterShooter_C";

Stats g_stats{};
coop::net::RefusalTally g_refusals{"grime_judge"};

bool ProbeLog() {
    static const bool s = ::coop::config::ResolveFlag(::coop::config_registry::rows::grime_log);
    return s;
}

uint64_t NowMs() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

// What a sender asked of one decal: the lowest value asked (a later ask of the decal lowers it) and the generation of the
// element's id the ask named.
struct Ask {
    float   value = 0.f;
    uint8_t gen = 0;
};

// One queued decal of one sender; its ask waits in the slot's map.
struct Item {
    uint16_t eid = 0;
    uint64_t waitSinceMs = 0;  // since when the head waits for its sender's body; 0 = not waiting
};

struct Slot {
    coop::net::IntentQueue<Item> queue;
    std::unordered_map<uint16_t, Ask> asked;
    uint64_t lastAskMs = 0;  // when this sender's previous ask arrived: the grime_log line's stroke cadence
    std::unordered_set<uint16_t> owed;   // decals the queue could not take: each is answered with the host's value
    uint64_t windowStartMs = 0;
    uint32_t windowAsks = 0;
    size_t   windowPeak = 0;
    size_t   windowOwed = 0;
    size_t   strokePeak = 0;  // the most decals queued at once since the last drill fence: the bound is sized from it
    uint32_t fenceOwed = 0;   // drill markers of this sender's strokes that wait for its queue to empty
};
coop::roster_ledger::PerSlotState<Slot> g_slots;

// The last rain grant per decal, so a decal is washed at most once in the rain's own period.
std::unordered_map<uint16_t, uint64_t> g_rainLast;

// The dev red arm of the rain route: its checks are skipped, so an ask the host's own weather would refuse is granted.
bool RainOpen() {
    static const bool s = ::coop::config::ResolveFlag(::coop::config_registry::rows::grime_rain_open);
    return s;
}

// The dev red arm of the tool route: every sponge is metered at the base sponge's strength, as it was before the held class's
// own was read, so a stronger kind's stroke is cut. Resolved once.
bool SpongeBase() {
    static const bool s = ::coop::config::ResolveFlag(::coop::config_registry::rows::grime_sponge_base);
    return s;
}

// The dev red arm of the generation check: an ask is judged whatever generation of its element's id it names.
bool GenIgnored() {
    static const bool s = ::coop::config::ResolveFlag(::coop::config_registry::rows::grime_gen_off);
    return s;
}

// The dev row of client_refused: every ask on a known decal is refused and answered with the host's value.
bool RefuseAll() {
    static const bool s = ::coop::config::ResolveFlag(::coop::config_registry::rows::grime_judge_refuse);
    return s;
}

// The `strength` of the sponge in `slot`'s hand, from its class's default object. False when the held class is not loaded on
// this peer or its default does not read.
bool HeldSpongeStrength(uint8_t slot, float& out) {
    const std::wstring held = SpongeBase() ? std::wstring(kSpongeCls) : HI::HeldClass(slot);
    void* const cls = ue_wrap::object_index::ClassByName(held.c_str());
    return cls && PU::ReadSpongeClassStrength(cls, out);
}

// What a route refused for, where the refusal has its own counter: a setting or a class value it could not read, or a decal no
// sponge can clean. Everything else a refused route counts is its route's own: no tool, reach, the rain.
enum class Cause : uint8_t { None, HeldStrength, DecalStrength, Uncleanable, CleanableUnread, Pose, RainSetting };

// One route's verdict: held or not, the fall it allows, the sender's measured distance and why it did not hold.
struct Route {
    bool        ok = false;
    float       step = 0.f;
    float       dist = -1.f;
    float       allowed = -1.f;  // the reach the authority allowed for it, its pose allowance included
    const char* why = nullptr;
    Cause       cause = Cause::None;  // set when the route refused for a reason with a counter of its own, not for reach or the weather
};

// The tool route: the verb's own tool in the sender's hand and the decal within the trace and overlap of it. A crack is the
// wall fixer's (a sponge's clean returns without a fall on it), every other decal the sponge's. The tool is any class that
// descends from the verb's (the cheat variant of the wall fixer, `prop_wallfixer_Child_C`, is a child of it with no override;
// a sponge's kinds each carry their own `strength`, which sets the step).
Route ToolRoute(coop::net::Session& s, uint8_t slot, void* decal, const ue_wrap::FVector& centre, float halfDiag,
                bool& inHand) {
    Route r;
    const bool crack = G::IsCrack(decal);
    // The pressure washer is no sponge: its drops are, and they fly from it, so it holds the sponge's route with its own reach.
    const bool spray = !crack && !HI::HeldClassIsA(slot, kSpongeCls) && HI::HeldClassIsA(slot, kSprayCls);
    inHand = spray || HI::HeldClassIsA(slot, crack ? kFixerCls : kSpongeCls);
    if (!inHand) { r.why = "no tool in hand"; return r; }
    if (!crack) {
        bool cleanable = false;
        if (!G::ReadIsCleanable(decal, cleanable)) {
            r.why = "the decal's isCleanable does not read";
            r.cause = Cause::CleanableUnread;
            return r;
        }
        if (!cleanable) {
            r.why = "a decal a sponge cannot clean";
            r.cause = Cause::Uncleanable;
            return r;
        }
    }
    const float overlap = crack ? kFixerRadiusCm : spray ? kSprayRadiusCm : kSpongeRadiusCm;
    const float reach = (spray ? kSprayReachCm : kArmLengthCm) + overlap + halfDiag + kReachSlackCm;
    const coop::element::IntentSubject subject =
        coop::element::IntentTarget::ForClientIntent(s, slot, reach).AuthorizeSegment(centre, centre);
    r.dist = subject.distUU;
    r.allowed = subject.reachUU;
    if (!subject) {
        r.why = coop::element::OutcomeName(subject.outcome);
        // The body was read a moment before (HasBody); a pose that fails to read here is its own cause, not a reach.
        if (subject.outcome == coop::element::IntentOutcome::NoBody) r.cause = Cause::Pose;
        return r;
    }
    float cleanStrength = 1.0f;
    if (!crack && !G::ReadCleanStrength(decal, cleanStrength)) {
        r.why = "the decal's strength does not read";
        r.cause = Cause::DecalStrength;
        return r;
    }
    float spongeStrength = 0.f;
    // A spray's drop is metered at the base sponge's strength (kSprayCls above), whatever the washer's class reads.
    void* const baseSponge = spray ? ue_wrap::object_index::ClassByName(kSpongeCls) : nullptr;
    const bool strengthRead = spray ? baseSponge && PU::ReadSpongeClassStrength(baseSponge, spongeStrength)
                                    : HeldSpongeStrength(slot, spongeStrength);
    if (!crack && !strengthRead) {
        r.why = "the held sponge's strength does not read";
        r.cause = Cause::HeldStrength;
        return r;
    }
    r.ok = true;
    // A sponge with soap is the strongest call it makes; the host does not read the client's soap.
    r.step = crack ? kFixerStepCm
                   : spongeStrength * kSpongeSoapFactor * kSpongeSubFactor * cleanStrength * kCleanFactor;
    return r;
}

enum class Roof : uint8_t { Clear, Roofed, Unread };

// The rain's roof test, as the game runs it: a trace up from a little ahead of the decal against WorldStatic.
Roof RoofOf(void* decal) {
    const ue_wrap::FVector fwd = E::GetActorForwardVector(decal);
    ue_wrap::FVector loc{};
    if (!E::TryGetActorLocation(decal, loc) || (fwd.X == 0.f && fwd.Y == 0.f && fwd.Z == 0.f)) return Roof::Unread;
    const ue_wrap::FVector from{loc.X + fwd.X * kRainRoofForwardCm, loc.Y + fwd.Y * kRainRoofForwardCm,
                                loc.Z + fwd.Z * kRainRoofForwardCm};
    const ue_wrap::FVector to{from.X, from.Y, from.Z + kRainRoofTraceCm};
    const uint8_t worldStatic = 0;
    ue_wrap::trace::Hit hit;
    if (!ue_wrap::trace::LineHitForObjects(decal, from, to, &worldStatic, 1, nullptr, 0, &hit)) return Roof::Unread;
    return hit.blocked ? Roof::Roofed : Roof::Clear;
}

// The rain route: the host is itself raining, and the decal is one the rain's pass would wash on the host's copy and the
// sender's body is within the rain's radius. `applicable` says the host rains, so a refusal names the rain.
Route RainRoute(coop::net::Session& s, uint8_t slot, uint16_t eid, void* decal,
                const ue_wrap::FVector& centre, bool& applicable) {
    Route r;
    bool found = false;
    const bool raining = coop::weather_rain::ReadLocalIsRaining(&found) && found;
    applicable = raining;
    if (!raining) { r.why = "the host is not raining"; return r; }
    // The rain's pass does nothing in winter: it returns when getSeason reads 2 (lines 1593-1597 of the daynightCycle dump),
    // which the gamemode's isWinter holds, Christmas included.
    bool winter = false;
    if (!G::ReadWinter(winter)) {
        r.why = "the season does not read";
        r.cause = Cause::RainSetting;
        return r;
    }
    if (winter) { r.why = "winter: the rain's pass cleans nothing"; return r; }
    bool resist = false;
    bool cleanable = false;
    float cleanStrength = 1.0f;
    if (!G::ReadResistRain(decal, resist) || !G::ReadIsCleanable(decal, cleanable) ||
        !G::ReadCleanStrength(decal, cleanStrength)) {
        r.why = "the decal's rain settings do not read";
        r.cause = Cause::RainSetting;
        return r;
    }
    if (resist) { r.why = "a decal the rain leaves alone"; return r; }
    if (!cleanable) { r.why = "a decal a clean cannot lower"; return r; }
    const Roof roof = RoofOf(decal);
    if (roof == Roof::Unread) {
        r.why = "the roof trace does not run";
        r.cause = Cause::RainSetting;
        return r;
    }
    if (roof == Roof::Roofed) { r.why = "a roofed decal"; return r; }
    const coop::element::IntentSubject subject =
        coop::element::IntentTarget::ForClientIntent(s, slot, kRainRadiusCm).AuthorizeSegment(centre, centre);
    r.dist = subject.distUU;
    r.allowed = subject.reachUU;
    if (!subject) { r.why = coop::element::OutcomeName(subject.outcome); return r; }
    const auto last = g_rainLast.find(eid);
    if (last != g_rainLast.end() && NowMs() - last->second + kRainPeriodSlackMs < kRainPeriodMs) {
        r.why = "washed by the rain a moment ago";
        return r;
    }
    r.ok = true;
    r.step = kRainSub * cleanStrength * kCleanFactor;
    return r;
}

void Refuse(uint8_t slot, const char* why) {
    g_refusals.Note(slot, why, coop::net::RefusalTally::Clock::now());
}

// False keeps the head at its sender's queue: the host has no body for the sender yet, so its reach cannot be measured,
// and the head waits for the body, up to a bound. Everything else is granted or refused, and consumed.
bool Execute(coop::net::Session& s, Slot& sl, Item& it, uint8_t slot) {
    const auto asked = sl.asked.find(it.eid);
    if (asked == sl.asked.end()) return true;  // every queued decal has its entry; nothing to judge without one
    const float value = asked->second.value;
    const auto consume = [&]() { sl.asked.erase(it.eid); return true; };

    // The decal's element may have ended, or its id been reissued, since the ask was queued.
    void* decal = coop::grime_decal_host::ActorOf(it.eid);
    float host = 0.f;
    if (!decal || (!GenIgnored() && coop::grime_decal_host::GenOf(it.eid) != asked->second.gen) ||
        !coop::grime_decal_host::ValueOf(it.eid, host)) {
        ++g_stats.refusedNodecal;
        Refuse(slot, "refused nodecal: an element the host no longer holds, or holds under another generation");
        return consume();
    }
    // A player who is not alive cleans nothing and is not answered: judged before reach and the routes, as the coffee and
    // woodchipper judges do.
    if (coop::players::Registry::Get().LifeOf(slot) != coop::players::PuppetLife::Alive) {
        ++g_stats.refusedDead;
        Refuse(slot, "refused dead: the sender's player is not alive");
        return consume();
    }
    // A stroke that reports zero is a decal's last, held on its client: zero is always judged, even where the host already
    // holds the decal near zero, so the decal the client holds at zero ends on the host too.
    if (value > 0.f && value >= host - kStepEps) {
        ++g_stats.already;
        return consume();
    }
    // A refused ask on a known decal is answered with the host's value, which raises the asker's optimistic copy back.
    const auto answerHost = [&]() { coop::grime_decal_host::AnswerAsker(slot, it.eid, host); };
    if (RefuseAll()) {
        Refuse(slot, "refused by the dev row grime_judge_refuse");
        answerHost();
        return consume();
    }
    if (!coop::element::IntentTarget::ForClientIntent(s, slot, kArmLengthCm).HasBody()) {
        const uint64_t now = NowMs();
        if (!it.waitSinceMs) it.waitSinceMs = now;
        if (now - it.waitSinceMs <= kNoBodyBoundMs) return false;
        ++g_stats.refusedNobody;
        Refuse(slot, "refused nobody: the sender took no pose in the wait");
        answerHost();
        return consume();
    }
    ue_wrap::FVector centre{};
    float halfDiag = 0.f;
    if (!G::ReadBox(decal, centre, halfDiag)) {
        ++g_stats.refusedBox;
        Refuse(slot, "refused box: the decal's box does not read");
        answerHost();
        return consume();
    }
    bool inHand = false;
    bool raining = false;
    const Route tool = ToolRoute(s, slot, decal, centre, halfDiag, inHand);
    // The rain's step never exceeds a tool's, so its roof trace runs only when the tool route did not hold.
    Route rain;
    if (!tool.ok || RainOpen()) rain = RainRoute(s, slot, it.eid, decal, centre, raining);
    if (RainOpen() && !rain.ok) {  // the red arm: the rain route skips its checks
        rain.ok = true;
        rain.step = kRainSub * kCleanFactor;
    }
    if (!tool.ok && !rain.ok) {
        // The reason is the route the sender was on: the tool in its hand, or the rain the host is in, else no tool.
        switch (tool.cause) {
        case Cause::DecalStrength:
            ++g_stats.refusedDecalStrength;
            Refuse(slot, "refused decal strength: the decal's cleanStrength does not read");
            break;
        case Cause::HeldStrength:
            ++g_stats.refusedStrength;
            Refuse(slot, "refused strength: the held sponge's class does not give its strength");
            break;
        case Cause::Uncleanable:
            ++g_stats.refusedUncleanable;
            Refuse(slot, "refused uncleanable: a decal no sponge can clean");
            break;
        case Cause::CleanableUnread:
            ++g_stats.refusedCleanableUnread;
            Refuse(slot, "refused cleanable unread: the decal's isCleanable does not read");
            break;
        case Cause::Pose:
            ++g_stats.refusedPose;
            Refuse(slot, "refused pose: the sender's pose did not read at the reach check");
            break;
        default:
            if (inHand) {
                ++g_stats.refusedReach;
                Refuse(slot, "refused reach: the decal lies beyond the tool's reach");
            } else if (raining && rain.cause == Cause::RainSetting) {
                ++g_stats.refusedRainSetting;
                Refuse(slot, "refused rain setting: a setting the rain's test reads does not read");
            } else if (raining) {
                ++g_stats.refusedRain;
                Refuse(slot, "refused rain: the host's rain would not wash that decal");
            } else {
                ++g_stats.refusedNotool;
                Refuse(slot, "refused notool: nothing in hand that cleans, and the host is not raining");
            }
            break;
        }
        if (ProbeLog())
            UE_LOGI("grime_judge: DENY slot=%u eid=%u asked %.2f of %.2f -- tool: %s (%.0f uu); rain: %s (%.0f uu)",
                    static_cast<unsigned>(slot), static_cast<unsigned>(it.eid), value, host, tool.why ? tool.why : "-", tool.dist,
                    rain.why ? rain.why : "-", rain.dist);
        answerHost();
        return consume();
    }
    const float step = std::max(tool.ok ? tool.step : 0.f, rain.ok ? rain.step : 0.f);
    const float floorValue = host - step;
    const bool cut = value < floorValue - kStepEps;
    const float granted = cut ? floorValue : value;
    if (tool.ok) ++g_stats.toolGrants;
    else { ++g_stats.rainGrants; g_rainLast[it.eid] = NowMs(); }
    if (cut) ++g_stats.clamped;
    if (granted <= 0.f) {
        // The game destroys one past zero (lines 236-241 of the grime_C dump); a stroke that reports zero is its last, so zero is the end.
        ++g_stats.ended;
        coop::grime_decal_host::GrantEnd(it.eid);
    } else {
        ++g_stats.granted;
        coop::grime_decal_host::GrantFall(it.eid, granted);
    }
    // The distance each grant was measured at, with the reach allowed for it: the first of a session's grants always, the rest
    // under grime_log, so the reach slack reads from any run.
    static uint32_t s_grantsSaid = 0;
    if (ProbeLog() || s_grantsSaid < 64) {
        ++s_grantsSaid;
        UE_LOGI("grime_judge: GRANT slot=%u eid=%u asked %.2f of %.2f -> %.2f%s (step %.2f; tool %.0f of %.0f uu, rain %.0f of "
                "%.0f uu)", static_cast<unsigned>(slot), static_cast<unsigned>(it.eid), value, host, granted, cut ? " cut" : "", step,
                tool.dist, tool.allowed, rain.dist, rain.allowed);
    }
    return consume();
}

// ---- the client's hold -----------------------------------------------------------------------
// A client never loses a decal the host keeps, whatever destroys it. What destroys a grime decal, in the Blueprint dumps:
// grime_C::clean at a process below zero (line 241 of the grime_C dump; called by prop_sponge, lines 136 and 261, and by
// the rain, daynightCycle line 973), wallFixer_fix (line 892 of the grime_crack dump; prop_wallfixer, line 157), and a
// gasoline decal's fuel burnt out (line 21 of the grime_gasoline dump, reached by fireDamage); the save slot's grime reset
// edits save data and no actor, and no other Blueprint holds a destroy of a grime decal. All three are the native
// K2_DestroyActor, which the script gate never sees, so the hold stands on the native function seam
// (ue_wrap/core/ufunction_hook), whose PRE can refuse a call with no result and no out parameter. It is armed for a client in
// a session and holds the destroy of any grime decal in an announced world, except the lane's own (the host's end applied
// here, a spill the lane removes: AllowDestroy). A destroy inside a clean or a wallFixer_fix is a player's or the
// rain's fall, which the host judges: the lane's POST asks zero for it. Any other is no ask, and the host's world decides:
// its own end of the decal reaches this peer as the kEnd of its element. The verb's frame is read from the scope the lane marks on the
// body (the script gate's RAII mark), never from a counter a fault could leave raised.
UE_FACT_FN(kRowK2Destroy, "grime_judge", L"Actor", L"K2_DestroyActor", Declared);

namespace UH = ue_wrap::ufunction_hook;
namespace sg = ue_wrap::script_gate;

std::atomic<coop::net::Session*> g_session{nullptr};
bool      g_seamSettled = false;
void*     g_seamFn = nullptr;
bool      g_seamArmed = false;
int       g_allow = 0;            // AllowDestroy scopes open: the lane's own destroys
uintptr_t g_verbBit = 0;          // the scope bit a clean or wallFixer_fix body carries
void*     g_heldInVerb = nullptr; // the decal whose destroy the PRE held inside a verb: the POST asks zero for it
const char g_verbOwner = 0;       // the address the scope bit is taken for

// The dev red arm of the hold: the client's destroy runs as the game wrote it, so the decal is gone before the host's word.
bool HoldOff() {
    static const bool s = ::coop::config::ResolveFlag(::coop::config_registry::rows::grime_hold_off);
    return s;
}

sg::Verdict OnDestroyPre(void* context, void* /*sourceObject*/, const uint8_t* /*parms*/) {
    if (g_allow > 0 || !G::IsGrime(context)) return sg::Verdict::Run;
    // A destroy of an object of a world this client has not announced ready is that world's load: it runs natively.
    if (!coop::net_pump::IsInAnnouncedWorld(context)) return sg::Verdict::Run;
    if (HoldOff()) {
        ++g_stats.heldOff;
        return sg::Verdict::Run;
    }
    void* const caller = UH::CurrentCallerFrame().function;
    const bool inVerb = caller && g_verbBit != 0 && (sg::ScopeBits(caller) & g_verbBit) != 0;
    if (inVerb) g_heldInVerb = context;
    if (++g_stats.held <= 8)
        UE_LOGI("grime_judge: held the destroy of decal %p (%s) (#%llu)%s", context,
                inVerb ? "inside a clean or a wall fixer's repair" : "by another path",
                static_cast<unsigned long long>(g_stats.held), inVerb ? " -- the host is asked to end it" : " -- the host's world decides");
    return sg::Verdict::Cancel;
}

// Puts the PRE on K2_DestroyActor, disarmed, once the Actor class is loaded: one attempt, since a patch that failed is
// not mended by trying it again (prop_lifecycle settles the same function the same way).
void SettleSeam() {
    if (g_seamSettled) return;
    void* const actorCls = ue_wrap::object_index::ClassByName(ue_wrap::profile::name::ActorClassName);
    if (!actorCls) return;
    g_seamSettled = true;
    g_verbBit = sg::ScopeBitFor(&g_verbOwner);
    const ue_wrap::facts::Resolved fn = ue_wrap::facts::ResolveOn(kRowK2Destroy, actorCls);
    if (!g_verbBit || !fn || !UH::InstallPreHook(fn, &OnDestroyPre, /*armed=*/false)) {
        UE_LOGE("grime_judge: the client's destroy hold is OFF -- the K2_DestroyActor pre hook (or its scope bit) did not go on (a "
                "full native hook table says so in its own line above): a client's last stroke destroys its decal and asks "
                "zero after the fact, and any other destroy of its decals is not held");
        return;
    }
    g_seamFn = fn.Fn();
    int patched = 0;
    UH::DebugForEachHook([](void* ctx, void*, bool) { ++*static_cast<int*>(ctx); }, &patched);
    UE_LOGI("grime_judge: the client's destroy hold is on K2_DestroyActor @ %p (%d native hook slot(s) in use with it)", g_seamFn,
            patched);
}

// The seam is armed for a client in a session and idle otherwise: no peer pays a PRE on every destroy of every actor
// outside it.
void ArmSeam(coop::net::Session& session) {
    if (!g_seamFn) return;
    const bool want = session.connected() && session.role() == coop::net::Role::Client;
    if (want == g_seamArmed) return;
    g_seamArmed = want;
    UH::SetArmed(g_seamFn, &OnDestroyPre, want);
}

}  // namespace

bool RoofClear(void* decal) { return decal && RoofOf(decal) == Roof::Clear; }

Stats GetStats() { return g_stats; }

AllowDestroy::AllowDestroy() { ++g_allow; }
AllowDestroy::~AllowDestroy() { --g_allow; }

uintptr_t OpenVerb() {
    g_heldInVerb = nullptr;
    return g_verbBit;
}

bool TakeHeld(void* decal) {
    const bool held = g_heldInVerb != nullptr && g_heldInVerb == decal;
    if (held) g_heldInVerb = nullptr;
    return held;
}

bool HoldIsOff() { return g_seamSettled && !g_seamFn; }


// The decals a sender's queue could not take, answered with the host's value, a few a tick: a refusal of a known decal is never
// silent, so the asker's lowered copy is raised back, and a decal refused again before its answer is one answer (a set).
constexpr size_t kOwedPerTick = 32;

void AnswerOwed(uint8_t slot, Slot& sl) {
    size_t sent = 0;
    for (auto it = sl.owed.begin(); it != sl.owed.end() && sent < kOwedPerTick;) {
        float host = 0.f;
        if (coop::grime_decal_host::ValueOf(*it, host)) {
            coop::grime_decal_host::AnswerAsker(slot, *it, host);
            ++sent;
        }
        it = sl.owed.erase(it);
    }
}

// What one sender asked in a window of the rain's own period: how many asks, and the most decals its queue held at once. A
// rain pass washes a random share of every decal near the client's camera in one tick, so a window may pass the queue's cap, and
// the asks past it are counted as answered unqueued.
constexpr uint64_t kWindowMs = kRainPeriodMs;

void SayWindow(uint8_t slot, Slot& sl, uint64_t now) {
    if (!sl.windowStartMs) sl.windowStartMs = now;
    sl.windowPeak = std::max(sl.windowPeak, sl.asked.size());
    if (now - sl.windowStartMs < kWindowMs) return;
    if (sl.windowAsks >= 4)
        UE_LOGI("grime_judge: slot %u asked %u time(s) in the last %llu ms; its queue held at most %zu decal(s) (cap %zu), %zu "
                "answered unqueued", static_cast<unsigned>(slot), sl.windowAsks, static_cast<unsigned long long>(now - sl.windowStartMs),
                sl.windowPeak, kMaxPending, sl.windowOwed);
    sl.windowStartMs = now;
    sl.windowAsks = 0;
    sl.windowPeak = sl.asked.size();
    sl.windowOwed = 0;
}

// A sender's asks are all judged: nothing queued, nothing coalesced into a queued ask, no answer owed.
bool Drained(const Slot& sl) { return sl.queue.empty() && sl.asked.empty() && sl.owed.empty(); }

void SayFences(uint8_t slot, Slot& sl) {
    UE_LOGI("grime-judge: queue peak=%zu slot=%u (cap %zu)", sl.strokePeak, static_cast<unsigned>(slot), kMaxPending);
    sl.strokePeak = 0;
    for (; sl.fenceOwed > 0; --sl.fenceOwed) {
        ++g_stats.fences;
        UE_LOGI("grime-judge: fence slot=%u", static_cast<unsigned>(slot));
    }
}

void Tick(coop::net::Session& session) {
    SettleSeam();
    ArmSeam(session);
    g_refusals.Flush(coop::net::RefusalTally::Clock::now());
    if (!session.running() || session.role() != coop::net::Role::Host) return;
    const uint64_t now = NowMs();
    for (uint8_t slot = 1; slot < coop::net::kMaxPeers; ++slot) {
        Slot& sl = g_slots[slot];
        // Every head the bucket holds a token for, not one a tick: the budget's rate does not fall with the host's frame rate. Source
        // serves every queued command of a tick the same way and clamps the excess to a count: the commandsToRun loop and
        // sv_maxusrcmdprocessticks of reference/source-sdk-2013/src/game/server/player.cpp:3392-3414; here the bucket is the clamp.
        // A head that waits (its sender's body is unread) or a dry bucket leaves the queue as it was, which ends the loop.
        for (size_t before = sl.queue.size(); !sl.queue.empty();) {
            sl.queue.Serve(kBudget, NowMs, [&](Item& it) {
                return Execute(session, sl, it, slot) ? coop::net::Served::Done : coop::net::Served::Wait;
            });
            if (sl.queue.size() == before) break;
            before = sl.queue.size();
        }
        if (!sl.owed.empty()) AnswerOwed(slot, sl);
        if (sl.fenceOwed > 0 && Drained(sl)) SayFences(slot, sl);
        SayWindow(slot, sl, now);
    }
}

void OnAsk(coop::net::Session& session, const coop::net::GrimeChange& change, uint8_t senderSlot) {
    if (session.role() != coop::net::Role::Host) return;
    if (senderSlot < 1 || senderSlot >= coop::net::kMaxPeers) return;
    ++g_stats.asked;
    ++g_slots[senderSlot].windowAsks;
    if (ProbeLog()) {
        // The measure of a real stroke: the gap since the sender's previous ask (a sponge's overlap that touched several
        // decals asks each in one burst, so a gap near 0 is the same stroke).
        const uint64_t now = NowMs();
        Slot& from = g_slots[senderSlot];
        UE_LOGI("grime_judge: ask slot=%u eid=%u value %.2f, %llu ms after its previous ask", static_cast<unsigned>(senderSlot),
                static_cast<unsigned>(change.eid), change.value,
                static_cast<unsigned long long>(from.lastAskMs ? now - from.lastAskMs : 0));
        from.lastAskMs = now;
    }
    // An ask for an element the host does not hold, that the sender holds no bind of, or under another generation of its
    // id is no ask of a decal this sender knows: refused unanswered and counted. It never creates state.
    if (!coop::grime_decal_host::Has(change.eid)) {
        ++g_stats.refusedNodecal;
        Refuse(senderSlot, "refused nodecal: an element the host does not hold");
        return;
    }
    if (!coop::grime_decal_drain::Holds(senderSlot, change.eid)) {
        ++g_stats.refusedUnbound;
        Refuse(senderSlot, "refused unbound: a decal the sender holds no bind of");
        return;
    }
    if (!GenIgnored() && coop::grime_decal_host::GenOf(change.eid) != change.gen) {
        ++g_stats.refusedGen;
        Refuse(senderSlot, "refused gen: another generation of the element's id");
        return;
    }
    Slot& sl = g_slots[senderSlot];
    const auto queued = sl.asked.find(change.eid);
    if (queued != sl.asked.end()) {
        // A later ask of a queued decal is its newer value: the lowest stands, and the one queue entry serves it.
        queued->second.value = std::min(queued->second.value, change.value);
        ++g_stats.coalesced;
        return;
    }
    if (!sl.queue.Push(Item{change.eid, 0}, kMaxPending)) {
        ++g_stats.refusedQueue;
        Refuse(senderSlot, "refused queue: the sender has the most decals queued it may");
        // Its copy of the decal stands lowered: the decal is owed the host's value.
        sl.owed.insert(change.eid);
        ++sl.windowOwed;
        return;
    }
    sl.asked.emplace(change.eid, Ask{change.value, change.gen});
    sl.strokePeak = std::max(sl.strokePeak, sl.asked.size());
}

void OnStrokesMarker(uint8_t senderSlot) {
    if (senderSlot < 1 || senderSlot >= coop::net::kMaxPeers) return;
    Slot& sl = g_slots[senderSlot];
    ++sl.fenceOwed;
    if (Drained(sl)) SayFences(senderSlot, sl);   // no ask came, or every one is judged: the fence stands at once
}

void OnDisconnect() {
    const Stats& t = g_stats;
    if (t.asked || t.held || t.heldOff)
        UE_LOGI("grime_judge: session end -- asked=%llu coalesced=%llu granted=%llu cut=%llu ended=%llu (tool=%llu rain=%llu) "
                "already=%llu refused: queue=%llu nodecal=%llu nobody=%llu reach=%llu notool=%llu rain=%llu; "
                "dead=%llu strength=%llu decalstrength=%llu uncleanable=%llu box=%llu rainsetting=%llu cleanableunread=%llu pose=%llu; "
                "client destroys held=%llu left to run=%llu",
                static_cast<unsigned long long>(t.asked), static_cast<unsigned long long>(t.coalesced),
                static_cast<unsigned long long>(t.granted), static_cast<unsigned long long>(t.clamped),
                static_cast<unsigned long long>(t.ended), static_cast<unsigned long long>(t.toolGrants),
                static_cast<unsigned long long>(t.rainGrants), static_cast<unsigned long long>(t.already),
                static_cast<unsigned long long>(t.refusedQueue),
                static_cast<unsigned long long>(t.refusedNodecal), static_cast<unsigned long long>(t.refusedNobody),
                static_cast<unsigned long long>(t.refusedReach), static_cast<unsigned long long>(t.refusedNotool),
                static_cast<unsigned long long>(t.refusedRain), static_cast<unsigned long long>(t.refusedDead),
                static_cast<unsigned long long>(t.refusedStrength), static_cast<unsigned long long>(t.refusedDecalStrength),
                static_cast<unsigned long long>(t.refusedUncleanable), static_cast<unsigned long long>(t.refusedBox),
                static_cast<unsigned long long>(t.refusedRainSetting), static_cast<unsigned long long>(t.refusedCleanableUnread),
                static_cast<unsigned long long>(t.refusedPose),
                static_cast<unsigned long long>(t.held),
                static_cast<unsigned long long>(t.heldOff));
    g_stats = Stats{};
    for (uint8_t slot = 1; slot < coop::net::kMaxPeers; ++slot) g_slots[slot].fenceOwed = 0;
    g_rainLast.clear();
    g_refusals.Clear();
    coop::grime_decal_wire::Clear();
    g_heldInVerb = nullptr;   // a verb the session ended inside holds nothing for the next; Tick disarms the seam
}

}  // namespace coop::grime_judge
