// harness/autotest/autotest_prop_verb.cpp -- TEST-ONLY: the prop verb lane's chest and hive (coop/props/prop_verb_sync).
// Armed by prop_verb_drill on both peers (VOTVCOOP_CAN_DIR); the host drops a treasure chest and a bee box in front of
// itself and the client walks to them with the director. A verdict is an event; a bound passing is INVALID. Verdicts:
// `rig: VERDICT verb-chest|verb-hive|verb-race|verb-far PASS|FAIL|INVALID`.
//   chest  The host gives its chest the key and the gold; the client opens it and takes the gold, each asked once and run
//          nowhere on the copy: the host's lid open, its gold gone, its points up by 5000, the client's copy the same.
//          Red: prop_verb_gate_off (the copy runs them: FAIL at the first ungated run).
//   hive   The client puts bees in (granted, the bees gone from its hand, the host's hive with bees); the host fills the
//          hive; the client takes the honey with an empty jar (granted, the jar gone, the host's hive empty).
//   race   The client keeps its bees grant unrun (prop_verb_sync::dev::HoldGrants), so the hive stays reserved while it
//          asks again (refused as reserved) and forges the wrong answer to the grant (refused: it holds no such grant);
//          then the grant runs: one grant, the host's hive with bees. Reds: prop_verb_grant_twice (a second grant: FAIL),
//          prop_verb_holder_off (the forged answer ends the reservation, the true one finds none: no bees, FAIL).
//   far    The client walks 20 m away and forges the chest's open: refused out of reach, the host's lid shut. Red:
//          prop_verb_reach_off.

#include "harness/autotest.h"
#include "disc_drills.h"  // co-located private headers (src tree, not include/)
#include "gt_wait.h"
#include "harness/autotest/meet.h"
#include "harness/autotest/peer_signal.h"
#include "harness/session_runtime.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_hand.h"
#include "coop/dev/drill_props.h"
#include "coop/element/registry.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_verb_sync.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/actors/miner.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_nav.h"
#include "ue_wrap/world/economy.h"

#include <windows.h>

#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace harness::autotest::prop_verb_drill {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace PS = harness::autotest::peer_signal;
namespace RV = coop::rig_verdict;
namespace PV = coop::prop_verb_sync;
namespace M  = ue_wrap::miner;
using disc_drill::OnGameThread;

constexpr const char* kTagChest = "verb-chest";
constexpr const char* kTagHive = "verb-hive";
constexpr const char* kTagRace = "verb-race";
constexpr const char* kTagFar = "verb-far";
constexpr int kStepSec = 120;
constexpr int kWalkSec = 300;
constexpr float kReachCm = 120.f;      // the client's walk ends this near the props
constexpr float kAheadCm = 250.f;      // the props stand this far in front of the host
constexpr float kApartCm = 90.f;       // and this far to each side of that point
constexpr float kAwayCm = 2000.f;      // the far arm's client walks to a navmesh point this far from the chest
constexpr float kStopSlackCm = 300.f;  // a walk may stop this far short of its goal
constexpr float kMinAwayCm = 1500.f;   // and must end at least this far: past the judge's reach and its pads
constexpr uint8_t kChestKey = 1, kChestOpen = 2, kChestGold = 4;  // the chest's flags (PropVerbStatePayload)
constexpr uint8_t kHiveBees = 1, kHiveFull = 2;                   // the hive's
constexpr uint8_t kOpOpen = 1, kOpHoneyTaken = 7;                 // the asks the drill forges
constexpr int32_t kGoldPoints = 5000;

// ---- the helpers ----

void* PropOf(uint32_t eid) { return EL::LiveActorOfType(static_cast<EL::ElementId>(eid), EL::ElementType::Prop); }

bool Flag(void* o, const wchar_t* name) {
    int32_t off = -1;
    uint8_t mask = 0;
    return o && R::IsLive(o) && R::FindBoolProperty(R::ClassOf(o), name, off, mask) && off >= 0 &&
           (*(static_cast<uint8_t*>(o) + off) & mask) != 0;
}
int32_t Honey(void* o) {
    const int32_t off = o && R::IsLive(o) ? R::FindPropertyOffset(R::ClassOf(o), L"honey") : -1;
    return off >= 0 ? *reinterpret_cast<const int32_t*>(static_cast<const char*>(o) + off) : -1;
}

bool PressAction(void* o, uint8_t action) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(o), L"actionOptionIndex"));
    if (!f.valid()) return false;
    f.Set<void*>(L"player", coop::players::Registry::Get().Local());
    f.Set<uint8_t>(L"action", action);
    return ue_wrap::Call(o, f);
}
bool PressUsedOn(void* o) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(o), L"playerUsedOn"));
    if (!f.valid()) return false;
    f.Set<void*>(L"player", coop::players::Registry::Get().Local());
    return ue_wrap::Call(o, f);
}

// What the local hand holds: its hold name, and its actor.
struct Hand {
    std::wstring name;
    void* actor = nullptr;
};
Hand ReadHand() {
    Hand h;
    void* const me = coop::players::Registry::Get().Local();
    if (me) M::ReadHold(me, h.name, h.actor);
    return h;
}

int32_t Points() {
    int32_t p = -1;
    ue_wrap::economy::ReadPoints(&p);
    return p;
}

float Dist3(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

void Decide(const char* tag, RV::Outcome o, const char* fmt, ...) {
    char text[352] = {};
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(text, sizeof(text), fmt, args);
    va_end(args);
    PS::Mark("end", std::string(1, o == RV::Outcome::Pass ? 'P' : o == RV::Outcome::Fail ? 'F' : 'I') + " " + text);
    RV::Say(tag, o, "%s", text);
}

// The other peer's signal `name`, unless the run ended first (the other peer said its verdict). False then, and on a
// bound, which says INVALID for both peers.
bool Await(const char* tag, const char* name, int seconds, std::string& text) {
    bool have = false, ended = false;
    std::string end;
    PS::WaitFor(name, seconds, [&] {
        have = PS::Peek(name, text);
        ended = !have && PS::Peek("end", end);
        return have || ended;
    });
    if (!have && !ended) PS::Mark("end", std::string("I no '") + name + "' from the other peer (" + tag + ")");
    return have;
}

// HOST: a prop of `cls` dropped on the floor `side` cm beside the point in front of the host, and its element id.
bool Drop(const wchar_t* cls, float side, uint32_t& eid) {
    void* actor = nullptr;
    bool spawned = false;
    OnGameThread([&] {
        void* const me = coop::players::Registry::Get().Local();
        void* const c = ue_wrap::item_spawn::LoadedClass(cls);
        ue_wrap::FVector at{};
        if (!me || !c || !E::TryGetActorLocation(me, at)) return;
        const ue_wrap::FVector fwd = E::GetActorForwardVector(me);
        const float x = at.X + fwd.X * kAheadCm - fwd.Y * side, y = at.Y + fwd.Y * kAheadCm + fwd.X * side;
        spawned = coop::dev::drill_props::DropOnFloor(me, c, nullptr, x, y, at.Z, 400.f, 50.f, 20.f, &actor) ==
                      coop::dev::drill_props::Drop::Spawned && actor;
    });
    if (!spawned) return false;
    return WaitGT("the dropped prop enrolled", 30, [&] {
        const EL::ElementId e = actor && R::IsLive(actor) ? EL::Registry::Get().EidForActor(actor) : EL::kInvalidId;
        if (e != EL::kInvalidId) eid = static_cast<uint32_t>(e);
        return e != EL::kInvalidId;
    });
}

bool ClientPuppetUp() {
    return WaitGT("the client's puppet on the host", 120, [] {
        coop::RemotePlayer* rp = coop::players::Registry::Get().Puppet(1);
        ue_wrap::FVector eye{};
        return rp && rp->valid() && rp->TryGetEyePosition(eye);
    });
}

// HOST: the client stands, a chest and a hive are dropped in front of the host and announced as `placed`; the client's
// copies are `copy`.
bool HostStart(const char* tag, uint32_t& chest, uint32_t& hive) {
    if (!disc_drill::HostWorldUp()) return false;
    if (!PS::Await("client_ready", 480)) return false;
    if (!WaitGT("the client's slot world-ready", 120, [] { return harness::session_runtime::Session().IsSlotWorldReady(1); })) return false;
    if (!PS::Await("client_near", kStepSec)) return false;
    if (!ClientPuppetUp()) return false;
    if (!Drop(L"prop_treasureChest_C", kApartCm, chest) || !Drop(L"prop_beebox_C", -kApartCm, hive)) {
        Decide(tag, RV::Outcome::Invalid, "the chest or the bee box could not be dropped on the floor");
        return false;
    }
    UE_LOGI("prop-verb-drill: HOST dropped chest eid %u and hive eid %u", chest, hive);
    PS::Mark("placed", std::to_string(chest) + " " + std::to_string(hive));
    std::string text;
    return Await(tag, "copy", kStepSec, text);
}

// CLIENT: walks to the host, takes the props' eids and their copies, and, when `walkTo`, to the point between them.
bool ClientStart(const char* tag, bool walkTo, uint32_t& chest, uint32_t& hive) {
    if (!disc_drill::HostPuppetUp() || !disc_drill::ClientJoined()) return false;
    PS::Mark("client_ready");
    if (!meet::WalkToHost(tag, 300.f)) return false;
    PS::Mark("client_near");
    std::string text;
    if (!Await(tag, "placed", kStepSec, text)) return false;
    unsigned long c = 0, h = 0;
    if (sscanf_s(text.c_str(), "%lu %lu", &c, &h) != 2) {
        Decide(tag, RV::Outcome::Invalid, "the host's word '%s' does not parse", text.c_str());
        return false;
    }
    chest = static_cast<uint32_t>(c);
    hive = static_cast<uint32_t>(h);
    if (!WaitGT("the copies of the chest and the hive", 60, [&] { return PropOf(chest) && PropOf(hive); })) {
        PS::Mark("end", "I the copies of the chest and the hive did not come");
        return false;
    }
    if (walkTo) {
        ue_wrap::FVector a{}, b{};
        bool read = false;
        OnGameThread([&] { read = E::TryGetActorLocation(PropOf(chest), a) && E::TryGetActorLocation(PropOf(hive), b); });
        if (!read) {
            Decide(tag, RV::Outcome::Invalid, "the copies could not be placed for the walk");
            return false;
        }
        const ue_wrap::FVector mid{(a.X + b.X) / 2.f, (a.Y + b.Y) / 2.f, (a.Z + b.Z) / 2.f};
        if (!meet::WalkToPoint(tag, mid, kReachCm, "the chest and the hive")) {
            PS::Mark("end", "I the walk to the chest and the hive did not arrive");
            return false;
        }
    }
    PS::Mark("copy");
    return true;
}

// CLIENT: a verb pressed on its copy, as the use key ends it, and what the lane did with it: asked once and run nowhere.
// FAIL when it ran on the copy ungated; INVALID when it asked other than once. True when it was asked once.
bool PressAsked(const char* tag, const char* what, void* copy, bool usedOn, uint8_t action) {
    PV::Counts c0, c1;
    bool ran = false;
    OnGameThread([&] {
        c0 = PV::Read();
        ran = copy && (usedOn ? PressUsedOn(copy) : PressAction(copy, action));
        c1 = PV::Read();
    });
    if (!ran) {
        Decide(tag, RV::Outcome::Invalid, "the %s could not be run on the client's copy", what);
        return false;
    }
    if (c1.gateRan > c0.gateRan) {
        Decide(tag, RV::Outcome::Fail, "the client's %s ran on its copy ungated: it is asked of the host", what);
        return false;
    }
    if (c1.asked - c0.asked != 1) {
        Decide(tag, RV::Outcome::Invalid, "the %s asked the host %u times: the lane's gate missed it", what, c1.asked - c0.asked);
        return false;
    }
    return true;
}

}  // namespace

// ---- chest ----

void RunChestHost() {
    uint32_t chest = 0, hive = 0;
    if (!HostStart(kTagChest, chest, hive)) return;
    int32_t points0 = -1;
    bool seeded = false;
    OnGameThread([&] {
        points0 = Points();
        seeded = PV::dev::Seed(PropOf(chest), kChestKey | kChestGold, 0);
    });
    if (!seeded || points0 < 0) {
        Decide(kTagChest, RV::Outcome::Invalid, "the host's chest could not be given its key and gold (points %d)", points0);
        return;
    }
    PS::Mark("seeded");
    std::string text;
    if (!Await(kTagChest, "done", kStepSec, text)) return;
    bool open = false, gold = true;
    int32_t points1 = -1;
    PV::Counts c;
    if (!WaitGT("the host's chest open and its gold gone", kStepSec, [&] {
            void* const p = PropOf(chest);
            open = Flag(p, L"opened");
            gold = Flag(p, L"hasGold");
            points1 = Points();
            return open && !gold;
        }, false)) {
        Decide(kTagChest, RV::Outcome::Fail, "the host's chest reads open=%d gold=%d after the client's open and take", open ? 1 : 0, gold ? 1 : 0);
        return;
    }
    OnGameThread([&] { c = PV::Read(); });
    if (points1 != points0 + kGoldPoints) {
        Decide(kTagChest, RV::Outcome::Fail, "the shared balance went %d -> %d for the client's gold (wanted +%d)", points0, points1, kGoldPoints);
        return;
    }
    Decide(kTagChest, RV::Outcome::Pass, "the client's open and take were asked once each and run on the host (%u ran): the lid open, the gold gone, "
           "the points %d -> %d, and %s", c.ran, points0, points1, text.c_str());
    UE_LOGI("prop-verb-drill: CHEST DONE on host");
}

void RunChestClient() {
    uint32_t chest = 0, hive = 0;
    if (!ClientStart(kTagChest, true, chest, hive)) return;
    std::string text;
    if (!Await(kTagChest, "seeded", kStepSec, text)) return;
    if (!WaitGT("the host's key and gold on the client's copy", kStepSec, [&] {
            void* const p = PropOf(chest);
            return Flag(p, L"hasKey") && Flag(p, L"hasGold");
        }))
        return;
    if (!PressAsked(kTagChest, "open", PropOf(chest), false, 4)) return;
    if (!WaitGT("the host's open lid on the client's copy", kStepSec, [&] { return Flag(PropOf(chest), L"opened"); })) {
        PS::Mark("end", "I the client's copy never took the host's open");
        return;
    }
    if (!PressAsked(kTagChest, "take of the gold", PropOf(chest), false, 7)) return;
    if (!WaitGT("the host's taken gold on the client's copy", kStepSec, [&] { return !Flag(PropOf(chest), L"hasGold"); })) {
        PS::Mark("end", "I the client's copy never took the host's taken gold");
        return;
    }
    PS::Mark("done", "the client's copy took both: open, no gold");
    UE_LOGI("prop-verb-drill: CHEST DONE on client");
}

// ---- hive ----

namespace {

// CLIENT: the hold `name` of class `cls` in its hand, pressed on the hive, granted and run: the item gone. False ends the run.
bool GiveToHive(const char* tag, uint32_t hive, const wchar_t* name, const wchar_t* cls, const char* what) {
    bool took = false;
    ue_wrap::CachedObjRef item;
    OnGameThread([&] {
        took = coop::dev::drill_hand::TakeIntoHandNow(name, cls);
        const Hand h = ReadHand();
        if (h.actor) item.Set(h.actor);
    });
    if (!took || !item.Raw()) {
        Decide(tag, RV::Outcome::Invalid, "the client's hand could not take %s", what);
        return false;
    }
    PV::Counts c0;
    OnGameThread([&] { c0 = PV::Read(); });
    if (!PressAsked(tag, what, PropOf(hive), true, 0)) return false;
    if (!WaitGT("the host's grant run on the client's copy", kStepSec, [&] { return PV::Read().grantsRun > c0.grantsRun; })) {
        Decide(tag, RV::Outcome::Fail, "the host never granted %s with it in the client's hand", what);
        return false;
    }
    bool gone = false;
    OnGameThread([&] { gone = !item.Alive(); });
    if (!gone) {
        Decide(tag, RV::Outcome::Fail, "the grant ran and %s stayed in the client's hand", what);
        return false;
    }
    return true;
}

}  // namespace

void RunHiveHost() {
    uint32_t chest = 0, hive = 0;
    if (!HostStart(kTagHive, chest, hive)) return;
    PS::Mark("go");
    std::string text;
    if (!Await(kTagHive, "bees", kStepSec, text)) return;
    if (!WaitGT("the host's hive with bees", kStepSec, [&] { return Flag(PropOf(hive), L"hasBees"); }, false)) {
        Decide(kTagHive, RV::Outcome::Fail, "the client's bees were granted and went from its hand, and the host's hive has none");
        return;
    }
    bool seeded = false;
    OnGameThread([&] { seeded = PV::dev::Seed(PropOf(hive), kHiveBees | kHiveFull, 100); });
    if (!seeded) {
        Decide(kTagHive, RV::Outcome::Invalid, "the host's hive could not be filled");
        return;
    }
    PS::Mark("full");
    if (!Await(kTagHive, "honey", kStepSec, text)) return;
    bool full = true;
    int32_t honey = -1;
    if (!WaitGT("the host's hive emptied", kStepSec, [&] {
            void* const p = PropOf(hive);
            full = Flag(p, L"full");
            honey = Honey(p);
            return !full && honey == 0;
        }, false)) {
        Decide(kTagHive, RV::Outcome::Fail, "the client's honey was granted and its jar went, and the host's hive reads full=%d honey=%d", full ? 1 : 0, honey);
        return;
    }
    PV::Counts c;
    OnGameThread([&] { c = PV::Read(); });
    Decide(kTagHive, RV::Outcome::Pass, "the bees and the honey were each granted once and confirmed (%u granted, %u confirmed): the host's hive took "
           "the bees and was emptied", c.granted, c.confirmed);
    UE_LOGI("prop-verb-drill: HIVE DONE on host");
}

void RunHiveClient() {
    uint32_t chest = 0, hive = 0;
    if (!ClientStart(kTagHive, true, chest, hive)) return;
    std::string text;
    if (!Await(kTagHive, "go", kStepSec, text)) return;
    if (!GiveToHive(kTagHive, hive, L"bhive", L"prop_C", "the bees")) return;
    PS::Mark("bees");
    if (!Await(kTagHive, "full", kStepSec, text)) return;
    if (!WaitGT("the host's full hive on the client's copy", kStepSec, [&] { return Flag(PropOf(hive), L"full"); })) return;
    if (!GiveToHive(kTagHive, hive, L"cleanjar", L"prop_cleanjar_C", "the empty jar")) return;
    PS::Mark("honey");
    UE_LOGI("prop-verb-drill: HIVE DONE on client");
}

// ---- race ----

void RunRaceHost() {
    uint32_t chest = 0, hive = 0;
    if (!HostStart(kTagRace, chest, hive)) return;
    PV::Counts c0;
    OnGameThread([&] { c0 = PV::Read(); });
    PS::Mark("go");
    std::string text;
    if (!Await(kTagRace, "raced", kWalkSec, text)) return;
    const int reserved = static_cast<int>(PV::Why::Reserved), notHolder = static_cast<int>(PV::Why::NotHolder);
    // The kept grant ran on the client just before `raced`: its answer, or the host's refusal of it, is a moment away.
    WaitGT("the host's hive with bees", 30, [&] { return Flag(PropOf(hive), L"hasBees"); }, false);
    PV::Counts c;
    bool bees = false;
    OnGameThread([&] {
        c = PV::Read();
        bees = Flag(PropOf(hive), L"hasBees");
    });
    const uint32_t grants = c.granted - c0.granted, asReserved = c.refusedBy[reserved] - c0.refusedBy[reserved],
                   asNotHolder = c.refusedBy[notHolder] - c0.refusedBy[notHolder];
    if (grants != 1) {
        Decide(kTagRace, RV::Outcome::Fail, "the host granted the reserved hive %u times to two asks (%u refused as reserved)", grants,
               asReserved);
        return;
    }
    if (!bees) {
        Decide(kTagRace, RV::Outcome::Fail, "the one grant ran on the client and the host's hive has no bees (%u answers refused as no "
               "holder, %u confirmed)", asNotHolder, c.confirmed - c0.confirmed);
        return;
    }
    if (asReserved < 1 || asNotHolder < 1) {
        Decide(kTagRace, RV::Outcome::Fail, "the second ask and the wrong answer were not both refused (%u as reserved, %u as no "
               "holder)", asReserved, asNotHolder);
        return;
    }
    Decide(kTagRace, RV::Outcome::Pass, "while the hive was reserved a second ask was refused as reserved and a wrong answer as no "
           "holder; the one grant ran and the host's hive took the bees (1 granted, %u confirmed)", c.confirmed - c0.confirmed);
    UE_LOGI("prop-verb-drill: RACE DONE on host");
}

void RunRaceClient() {
    uint32_t chest = 0, hive = 0;
    if (!ClientStart(kTagRace, true, chest, hive)) return;
    std::string text;
    if (!Await(kTagRace, "go", kStepSec, text)) return;
    bool took = false, pressed = false;
    PV::Counts c0;
    OnGameThread([&] {
        PV::dev::HoldGrants(true);
        took = coop::dev::drill_hand::TakeIntoHandNow(L"bhive", L"prop_C");
        c0 = PV::Read();
    });
    const auto release = [] { OnGameThread([] { PV::dev::HoldGrants(false); }); };
    // The hand's item reaches the host by the hand lane; an ask before it lands is refused as no item, so ask until held.
    bool kept = false;
    for (int i = 0; took && !kept && i < 10; ++i) {
        OnGameThread([&] { pressed = PressUsedOn(PropOf(hive)); });
        if (!pressed) break;
        kept = WaitGT("the host's bees grant, kept unrun", 3, [&] { return PV::Read().grantsHeld > c0.grantsHeld; }, false);
    }
    if (!kept) {
        release();
        Decide(kTagRace, RV::Outcome::Invalid, "the host granted no bees to a held hive (took=%d pressed=%d)", took ? 1 : 0, pressed ? 1 : 0);
        return;
    }
    uint32_t r1 = 0;
    OnGameThread([&] {
        r1 = PV::Read().received;
        pressed = PressUsedOn(PropOf(hive));
    });
    if (!pressed || !WaitGT("the host's answer to the second ask", kStepSec, [&] { return PV::Read().received > r1; })) {
        release();
        Decide(kTagRace, RV::Outcome::Invalid, "the second ask got no answer from the host");
        return;
    }
    uint32_t r2 = 0;
    bool forged = false;
    OnGameThread([&] {
        r2 = PV::Read().received;
        forged = PV::dev::ForgeAsk(PropOf(hive), kOpHoneyTaken);
    });
    if (!forged) {
        release();
        Decide(kTagRace, RV::Outcome::Invalid, "the wrong answer could not be sent");
        return;
    }
    // Refused, the host answers with its state; taken (the red), nothing may come back. The host's counts decide.
    WaitGT("the host's answer to the wrong answer", 10, [&] { return PV::Read().received > r2; }, false);
    release();
    PS::Mark("raced");
    UE_LOGI("prop-verb-drill: RACE DONE on client");
}

// ---- far ----

void RunFarHost() {
    uint32_t chest = 0, hive = 0;
    if (!HostStart(kTagFar, chest, hive)) return;
    ue_wrap::FVector chestAt{};
    bool placed = false, seeded = false;
    PV::Counts c0;
    OnGameThread([&] {
        void* const p = PropOf(chest);
        placed = p && E::TryGetActorLocation(p, chestAt);
        seeded = PV::dev::Seed(p, kChestKey, 0);
        c0 = PV::Read();
    });
    if (!placed || !seeded) {
        Decide(kTagFar, RV::Outcome::Invalid, "the host's chest could not be placed or given its key");
        return;
    }
    PS::Mark("go");
    std::string walked;
    if (!Await(kTagFar, "away", kWalkSec, walked)) return;
    float puppetCm = 0.f;
    if (!WaitGT("the client's puppet far from the chest", kStepSec, [&] {
            coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(1);
            ue_wrap::FVector at{};
            if (!rp || !rp->valid() || !rp->GetActor() || !E::TryGetActorLocation(rp->GetActor(), at)) return false;
            puppetCm = Dist3(at, chestAt);
            return puppetCm >= kMinAwayCm;
        })) {
        PS::Mark("end", "I the client's puppet did not reach the far place on the host");
        return;
    }
    PS::Mark("far");
    std::string text;
    if (!Await(kTagFar, "forged", kStepSec, text)) return;
    const int away = static_cast<int>(PV::Why::OutOfReach);
    if (!WaitGT("the host's judgement of the far open", kStepSec, [&] {
            return PV::Read().refusedBy[away] > c0.refusedBy[away] || Flag(PropOf(chest), L"opened");
        }))
        return;
    if (Flag(PropOf(chest), L"opened")) {
        Decide(kTagFar, RV::Outcome::Fail, "an open forged %.0f cm from the chest opened the host's lid", puppetCm);
        return;
    }
    Decide(kTagFar, RV::Outcome::Pass, "an open forged %.0f cm from the chest was refused out of reach and the host's lid stayed shut", puppetCm);
    UE_LOGI("prop-verb-drill: FAR DONE on host");
}

void RunFarClient() {
    uint32_t chest = 0, hive = 0;
    if (!ClientStart(kTagFar, false, chest, hive)) return;
    std::string text;
    if (!Await(kTagFar, "go", kStepSec, text)) return;
    ue_wrap::FVector at{}, goal{};
    bool read = false, found = false;
    OnGameThread([&] {
        void* const me = coop::players::Registry::Get().Local();
        read = me && E::TryGetActorLocation(PropOf(chest), at);
        const float dir[4][2] = {{1.f, 0.f}, {-1.f, 0.f}, {0.f, 1.f}, {0.f, -1.f}};
        for (const auto& d : dir) {
            ue_wrap::FVector p{};
            if (read && !found && E::ProjectToNav(me, {at.X + d[0] * kAwayCm, at.Y + d[1] * kAwayCm, at.Z}, {1000.f, 1000.f, 20000.f}, &p) &&
                Dist3(p, at) >= kMinAwayCm + kStopSlackCm) {
                goal = p;
                found = true;
            }
        }
    });
    if (!read || !found) {
        Decide(kTagFar, RV::Outcome::Invalid, "no navmesh point at least %.0f cm from the chest to walk this client to", kMinAwayCm + kStopSlackCm);
        return;
    }
    if (!meet::WalkToPoint(kTagFar, goal, kReachCm, "away from the chest")) {
        Decide(kTagFar, RV::Outcome::Invalid, "the walk away from the chest did not arrive");
        return;
    }
    PS::Mark("away");
    if (!Await(kTagFar, "far", kStepSec, text)) return;
    bool forged = false;
    OnGameThread([&] { forged = PV::dev::ForgeAsk(PropOf(chest), kOpOpen); });
    if (!forged) {
        Decide(kTagFar, RV::Outcome::Invalid, "the forged open could not be sent");
        return;
    }
    PS::Mark("forged");
    UE_LOGI("prop-verb-drill: FAR DONE on client");
}

}  // namespace harness::autotest::prop_verb_drill

namespace harness::autotest {

DWORD WINAPI PropVerbDrillThread(LPVOID /*arg*/) {
    namespace D = prop_verb_drill;
    const std::string arm = coop::config::ResolveEnum(coop::config_registry::rows::prop_verb_drill);
    const char* const tag = arm == "hive" ? D::kTagHive : arm == "race" ? D::kTagRace : arm == "far" ? D::kTagFar : D::kTagChest;
    if (!peer_signal::Begin(tag)) return 0;
    const bool client = IsClientRole();
    if (arm == "hive") {
        if (client) D::RunHiveClient(); else D::RunHiveHost();
    } else if (arm == "race") {
        if (client) D::RunRaceClient(); else D::RunRaceHost();
    } else if (arm == "far") {
        if (client) D::RunFarClient(); else D::RunFarHost();
    } else {
        if (client) D::RunChestClient(); else D::RunChestHost();
    }
    return 0;
}

}  // namespace harness::autotest
