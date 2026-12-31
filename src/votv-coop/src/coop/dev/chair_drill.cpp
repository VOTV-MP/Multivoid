// coop/dev/chair_drill.cpp -- see coop/dev/chair_drill.h.
//
// A look is decided by a reading that has not changed for kSteadyMs, right or wrong alike; "no body or no prop yet" is
// waited out. A bound on anything only says INVALID.

#include "coop/dev/chair_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/aimed_grab.h"
#include "coop/dev/drill_ground.h"
#include "coop/dev/drill_marker.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/chair_seat.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_element_tracker.h"
#include "coop/props/prop_hold.h"
#include "coop/props/prop_snapshot.h"
#include "coop/save/join_window_baseline.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/session/teleport_client.h"

#include "ue_wrap/actors/player_grab.h"
#include "ue_wrap/actors/puppet.h"
#include "ue_wrap/actors/spawner_stamp.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/root_frame.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/devices/atv_passenger_seat.h"
#include "ue_wrap/devices/sit_box.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_mainplayer.h"

#include <windows.h>

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace coop::dev::chair_drill {
namespace {

namespace CS = coop::chair_seat;
namespace DG = coop::dev::drill_ground;
namespace DM = coop::dev::drill_marker;
namespace E  = ue_wrap::engine;
namespace RV = coop::rig_verdict;
namespace SB = ue_wrap::sit_box;
using ue_wrap::FRotator;
using ue_wrap::FVector;

constexpr const char* kTag = "chair";
constexpr const wchar_t* kSofa = L"prop_sitCouchL_C";

// A token is a word in the top byte and a value below it. Host to slot 1: the sofa's id, then what to do, one at a time.
// Slot 1 to the host: its reds first, then the answers; kUp also at each time it gets off the sofa.
enum Word : uint32_t { kEnded = 1, kReds, kEid, kPress, kLook, kFar, kBurst, kStandAsk, kStand, kReport, kSat, kSaw, kUp,
                       kStill, kAsked, kStuck, kWords };

// What is wrong with a sitter's body. kNotYet: no body or no prop yet, which is waited out.
constexpr uint32_t kNotYet = 0xFFu;
constexpr const char* kWhat[] = {"is on its cushion", "is not seated on the sofa", "is on another cushion", "has no seat pose"};
constexpr uint64_t kBoundMs = 180000;
constexpr uint64_t kSteadyMs = 1500;
constexpr float kBeforeCm = 170.f, kThereCm = 100.f, kSlackCm = 15.f;

// The checks, in the order the host reaches them, and the reds each one can show. tell and show break the later looks too.
enum class Check : uint8_t { Alone, JoinSee, GuestSit, Taken, Beside, GuestSees, StandSeen, FarAsk, Burst, Third, Hand, Count };
constexpr uint32_t kBlind = CS::dev::kTell | CS::dev::kShow;
constexpr uint32_t kShows[static_cast<int>(Check::Count)] = {
    0, CS::dev::kJoin | CS::dev::kBind | kBlind, kBlind, CS::dev::kTaken, 0, kBlind, CS::dev::kStand, CS::dev::kReach,
    CS::dev::kPace, CS::dev::kBox | kBlind, CS::dev::kHand | CS::dev::kTell};

enum class Step : int { Lay, Rest, Alone, Join, Arrive, GuestSit, Stand, Taken, Unseat, Beside, Sees, BothUp, FarRest,
                        FarAsk, Burst, BurstUp, Third, Hand, Answer };

coop::net::Session* g_session = nullptr;
bool g_started = false, g_ended = false;
int g_step = 0;               // the host's Step
bool g_sent = false;          // the step's one action is done
uint32_t g_markBase = 0;
uint64_t g_stepAt = 0, g_steadyAt = 0;
uint32_t g_reading = 0;
uint32_t g_taken[kWords] = {};   // how many of each word the host has consumed
uint32_t g_guestReds = 0, g_seen = 0;
CS::Seat g_seat;                 // the near sofa's id; its box is not used
uint32_t g_farEid = 0;
ue_wrap::CachedObjRef g_sofa, g_far;
DG::Settle g_settle;
FVector g_goal{};               // where the body being walked to the sofa was sent

bool g_wasOn = false, g_redsSent = false, g_stuck = false;   // the guest's
uint32_t g_next = 0, g_running = ~0u, g_eid = 0;            // which of the host's words the guest is on

bool Armed() {
    return coop::config::ResolveEnum(::coop::config_registry::rows::chair_drill) == "on";
}

void Go(int step) {
    g_step = step;
    g_stepAt = ::GetTickCount64();
    g_steadyAt = 0;
    g_sent = false;
}
void Go(Step step) { Go(static_cast<int>(step)); }
bool Past(uint64_t ms) { return ::GetTickCount64() - g_stepAt > ms; }

void Say(uint32_t word, uint32_t value = 0) {
    const uint32_t token = (word << 24) | (value & 0xFFFFFFu);
    if (g_session->role() == coop::net::Role::Host) DM::SendToSlot(*g_session, 1, DM::Tag::kChair, token);
    else DM::Send(*g_session, DM::Tag::kChair, token);
}

void End(RV::Outcome o, const char* fmt, ...) {
    char text[352] = {};
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(text, sizeof(text), fmt, args);
    va_end(args);
    RV::Say(kTag, o, "%s", text);
    Say(kEnded);
    g_ended = true;
}

std::vector<uint32_t> Heard(uint32_t word) {
    std::vector<uint32_t> all;
    const uint32_t n = DM::Count(DM::Tag::kChair) - g_markBase;
    for (uint32_t k = 0; k < n; ++k) {
        const uint32_t t = DM::TokenAt(DM::Tag::kChair, g_markBase + k);
        if ((t >> 24) == word) all.push_back(t & 0xFFFFFFu);
    }
    return all;
}

// HOST: the next unread word of `word`, if it has arrived.
bool Take(uint32_t word, uint32_t& value) {
    const std::vector<uint32_t> all = Heard(word);
    if (all.size() <= g_taken[word]) return false;
    value = all[g_taken[word]++];
    return true;
}
// HOST: what has arrived of `word` so far is read.
void Skip(uint32_t word) { g_taken[word] = static_cast<uint32_t>(Heard(word).size()); }

std::string Names(uint32_t mask) {
    std::string names;
    for (int i = 0; i < CS::dev::kRedWords; ++i) {
        if (!(mask & (1u << i))) continue;
        if (!names.empty()) names += ", ";
        names += CS::dev::RedWord(i);
    }
    return names;
}

// HOST: one check's answer; false once the run has ended. A FAIL no armed red can show ends it at once, so without a red
// the first FAIL does. An armed red's FAIL is noted, and the run ends when every armed red has been seen, or at the last
// check that could show one and did not.
bool Judge(Check c, bool ok, const char* fmt, ...) {
    char text[256] = {};
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(text, sizeof(text), fmt, args);
    va_end(args);
    const uint32_t armed = CS::dev::ArmedReds() | g_guestReds;
    const int at = static_cast<int>(c);
    if (!ok && !(armed & kShows[at])) {   // no red at all, or a fault no armed red accounts for
        End(RV::Outcome::Fail, "%s", text);
        return false;
    }
    if (!armed) return true;
    if (!ok) {
        g_seen |= armed & kShows[at];
        UE_LOGI("[CHAIR-DRILL] a red run notes a FAIL: %s", text);
        if (!(armed & ~g_seen)) {
            End(RV::Outcome::Fail, "every red was seen (%s); the last: %s", Names(armed).c_str(), text);
            return false;
        }
    }
    for (int i = 0; i < CS::dev::kRedWords; ++i) {
        const uint32_t bit = 1u << i;
        if (!(armed & bit) || (g_seen & bit)) continue;
        bool later = false;
        for (int k = at + 1; k < static_cast<int>(Check::Count); ++k) later = later || (kShows[k] & bit);
        if (!later) {
            End(RV::Outcome::Invalid, "the red '%s' was not seen", CS::dev::RedWord(i));
            return false;
        }
    }
    return true;
}

void* On(void* me) {
    void* on = nullptr;
    return E::ReadMainPlayerSittingOn(me, on) ? on : nullptr;
}

// The cushion's own use, as a press on it runs it.
bool Press(void* me, int cushion) { return coop::director::CallWithPlayer(SB::At(g_sofa.Get(), cushion), L"actionOptionIndex", me); }

// A place to stand before that cushion.
bool Before(int cushion, FVector& at, FRotator& rot) {
    if (!SB::CapsuleAt(SB::At(g_sofa.Get(), cushion), at, rot)) return false;
    at = ue_wrap::root_frame::FromRootFrame({kBeforeCm, 0.f, 60.f}, at, FRotator{0.f, rot.Yaw, 0.f});
    rot = FRotator{0.f, rot.Yaw + 180.f, 0.f};
    return true;
}

// The same, over floor measured clear.
bool BeforeOnGround(void* me, int cushion, FVector& at, FRotator& rot) {
    FVector floor{};
    return Before(cushion, at, rot) && DG::ClearFloorAt(me, at, 40.f, "CHAIR-DRILL", floor);
}

float Flat(const FVector& a, const FVector& b) { return DG::Dist({a.X, a.Y, 0.f}, {b.X, b.Y, 0.f}); }

void* Body(int slot) {
    coop::RemotePlayer* const p = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(slot));
    return p && p->valid() ? p->actor() : nullptr;
}

// What is wrong with the body of `slot`, which sits on that cushion (kWhat); 0 = nothing, kNotYet = nothing to look at.
uint32_t Wrong(int slot, int cushion) {
    void* const sofa = g_sofa.Get();
    void* const body = Body(slot);
    void* parent = nullptr;
    FVector at{}, want{};
    FRotator rot{};
    bool pose = false;
    if (!body || !sofa) return kNotYet;
    if (!E::GetAttachParentActor(body, parent) || parent != sofa) return 1;
    if (!E::TryGetActorLocation(body, at) || !SB::BodyAt(SB::At(sofa, cushion), want, rot) || DG::Dist(at, want) > kSlackCm) return 2;
    return ue_wrap::puppet::GetOnAtv(body, pose) && pose ? 0u : 3u;
}
const char* What(uint32_t wrong) { return kWhat[wrong & 3u]; }

// The presser's own sit: 0 on the near sofa, 1 off it.
uint32_t OwnSeat(void* me) { return !g_sofa.Get() ? kNotYet : On(me) == g_sofa.Get() ? 0u : 1u; }

// True once `reading` has not changed for kSteadyMs.
bool Settled(uint32_t reading) {
    if (reading == kNotYet) {
        g_steadyAt = 0;
        return false;
    }
    if (!g_steadyAt || reading != g_reading) {
        g_reading = reading;
        g_steadyAt = ::GetTickCount64();
        return false;
    }
    return ::GetTickCount64() - g_steadyAt > kSteadyMs;
}

void Wait(const char* what) {
    if (Past(kBoundMs)) End(RV::Outcome::Invalid, "%s", what);
}

bool GuestIn(coop::net::Session& s) {
    return s.IsSlotWorldReady(1) && coop::prop_snapshot::IsBracketClosed(1) && !coop::join_window_baseline::IsLateWindowOpen(1);
}

void* Lay(const FVector& at) {
    namespace CR = ue_wrap::class_resolve;
    void* const cls = CR::ResolveClass(kSofa, CR::AnyFamily(), CR::Load::Immediate).cls;
    void* const a = cls ? E::BeginDeferredSpawn(cls, at, FRotator{}) : nullptr;
    if (!a) return nullptr;
    ue_wrap::spawner_stamp::Stamp(cls, a);
    return E::FinishDeferredSpawn(a, at, FRotator{}) ? a : nullptr;
}

// A sofa on open ground round `around`.
void* LayNear(void* me, const FVector& around) {
    FVector spot{};
    if (!DG::FindSpot(me, around, 300.f, kSofa, 1000.f, "CHAIR-DRILL", spot)) return nullptr;
    return Lay({spot.X, spot.Y, spot.Z + 40.f});
}

// The element id of a laid sofa that has come to rest, else 0.
uint32_t RestedEid(void* sofa) {
    const auto eid = coop::prop_element_tracker::GetPropElementIdForActor(sofa);
    FVector at{};
    if (eid == coop::element::kInvalidId || eid == 0u || !E::TryGetActorLocation(sofa, at) ||
        !DG::Stable(g_settle, at, DG::Quiet(sofa)))
        return 0u;
    return static_cast<uint32_t>(eid);
}

void HostTick(coop::net::Session& s) {
    void* const me = coop::players::Registry::Get().Local();
    if (!me) return;
    if (const auto stuck = Heard(kStuck); !stuck.empty())
        return End(RV::Outcome::Invalid, "slot 1 could not go on at its word %u (the host's step %d)", stuck[0], g_step);
    if (const auto reds = Heard(kReds); !reds.empty()) g_guestReds = reds[0];
    FVector at{};
    FRotator rot{};
    uint32_t v = 0;
    switch (static_cast<Step>(g_step)) {
    case Step::Lay: {
        if (!coop::host_world_settle::Settled()) return Wait("the host's world did not settle");
        if (s.IsSlotWorldReady(1)) return End(RV::Outcome::Invalid, "slot 1 was in before the host had sat");
        if (!E::TryGetActorLocation(me, at)) return;
        void* const sofa = LayNear(me, at);
        if (!sofa) return End(RV::Outcome::Invalid, "no sofa could be laid near the host");
        g_sofa.Set(sofa);
        DG::Restart(g_settle);
        return Go(Step::Rest);
    }
    case Step::Rest: {
        const uint32_t eid = g_sofa.Get() ? RestedEid(g_sofa.Get()) : 0u;
        if (!eid) return Wait("the sofa got no element id or did not rest");
        g_seat.eid = eid;
        if (!SB::At(g_sofa.Get(), 2)) return End(RV::Outcome::Invalid, "the sofa has not three cushions");
        if (!BeforeOnGround(me, 1, at, rot) || !coop::teleport_client::ApplyLocally({at.X, at.Y, at.Z, 0.f, rot.Yaw, 0.f}))
            return End(RV::Outcome::Invalid, "the host could not go to the sofa");
        g_goal = at;
        return Go(Step::Alone);
    }
    case Step::Alone:   // the host alone
        if (s.IsSlotWorldReady(1)) return End(RV::Outcome::Invalid, "slot 1 was in before the host had sat");
        if (!g_sent) {
            FVector here{};
            if (!E::TryGetActorLocation(me, here) || Flat(here, g_goal) > kThereCm) return Wait("the host did not arrive");
            if (!Press(me, 1)) return End(RV::Outcome::Invalid, "the host's press did not run");
            g_sent = true;
            return;
        }
        if (!Settled(OwnSeat(me))) return Wait("the host's own sit did not settle");
        if (!Judge(Check::Alone, g_reading == 0, "the host, alone, was not left on its seat")) return;
        return Go(Step::Join);
    case Step::Join:
        if (!g_sent) {
            if (!GuestIn(s)) return Wait("slot 1 did not come in");
            Say(kEid, g_seat.eid);
            Say(kLook, 1);
            g_sent = true;
            return;
        }
        if (!Take(kSaw, v)) return Wait("slot 1 said nothing of the host's body");
        if (!Judge(Check::JoinSee, v == 0, "slot 1 joins and sees the host, who sits, and its body %s", What(v))) return;
        if (!BeforeOnGround(me, 0, g_goal, rot) || !coop::teleport_client::OrderToPose(s, 1, g_goal, rot))
            return End(RV::Outcome::Invalid, "slot 1 could not be sent beside the sofa");
        return Go(Step::Arrive);
    case Step::Arrive: {   // the host's own puppet of slot 1 is beside the sofa: reach is judged on that body
        void* const body = Body(1);
        FVector here{};
        if (!body || !E::TryGetActorLocation(body, here) || Flat(here, g_goal) > kThereCm)
            return Wait("slot 1 did not arrive beside the sofa");
        Say(kPress, 0);
        return Go(Step::GuestSit);
    }
    case Step::GuestSit: {
        if (!g_sent) {
            if (!Take(kSat, v)) return Wait("slot 1 did not sit");
            g_sent = true;
        }
        if (!Settled(Wrong(1, 0))) return Wait("no settled look at slot 1's body");
        if (!Judge(Check::GuestSit, g_reading == 0, "slot 1 sits, and the host sees its body: it %s", What(g_reading))) return;
        ue_wrap::atv_passenger_seat::Unsit(me);
        return Go(Step::Stand);
    }
    case Step::Stand:
        if (!Settled(On(me) ? 1u : 0u)) return Wait("the host did not stand");
        if (g_reading) return End(RV::Outcome::Invalid, "the host could not stand up");
        if (!Press(me, 0)) return End(RV::Outcome::Invalid, "the host's press on slot 1's cushion did not run");
        return Go(Step::Taken);
    case Step::Taken:
        if (!Settled(On(me) ? 1u : 0u)) return Wait("the host's press did not settle");
        if (!Judge(Check::Taken, g_reading == 0, "the host sat down on slot 1's cushion")) return;
        if (g_reading) {
            ue_wrap::atv_passenger_seat::Unsit(me);
            return Go(Step::Unseat);
        }
        if (!Press(me, 1)) return End(RV::Outcome::Invalid, "the host's second press did not run");
        return Go(Step::Beside);
    case Step::Unseat:
        if (!Settled(On(me) ? 1u : 0u)) return Wait("the host did not stand");
        if (g_reading) return End(RV::Outcome::Invalid, "the host could not stand up");
        if (!Press(me, 1)) return End(RV::Outcome::Invalid, "the host's second press did not run");
        return Go(Step::Beside);
    case Step::Beside:
        if (!Settled(OwnSeat(me))) return Wait("the host's sit beside slot 1 did not settle");
        if (!Judge(Check::Beside, g_reading == 0, "the host could not sit beside slot 1")) return;
        Say(kLook, 1);
        return Go(Step::Sees);
    case Step::Sees:
        if (!Take(kSaw, v)) return Wait("slot 1 said nothing of the host's body");
        if (!Judge(Check::GuestSees, v == 0, "slot 1 sees the host, who sits, and its body %s", What(v))) return;
        ue_wrap::atv_passenger_seat::Unsit(me);
        Skip(kUp);
        Say(kStand);
        return Go(Step::BothUp);
    case Step::BothUp: {
        if (!g_sent) {
            if (!Take(kUp, v)) return Wait("slot 1 did not stand");
            g_sent = true;
        }
        const uint32_t wrong = Wrong(1, 0);
        const uint32_t seated = wrong == kNotYet ? kNotYet : (wrong != 1 || CS::SeatOf(1).eid) ? 1u : 0u;
        if (!Settled(seated)) return Wait("no settled look at slot 1 standing");
        if (!Judge(Check::StandSeen, g_reading == 0, "slot 1 stands, and the host still sees it seated")) return;
        if (!g_sofa.Get() || !E::TryGetActorLocation(g_sofa.Get(), at)) return End(RV::Outcome::Invalid, "the sofa is gone");
        void* const other = LayNear(me, at);
        if (!other) return End(RV::Outcome::Invalid, "no second sofa could be laid far off");
        g_far.Set(other);
        DG::Restart(g_settle);
        return Go(Step::FarRest);
    }
    case Step::FarRest:
        g_farEid = g_far.Get() ? RestedEid(g_far.Get()) : 0u;
        if (!g_farEid) return Wait("the second sofa got no element id or did not rest");
        if (!SB::At(g_far.Get(), 2)) return End(RV::Outcome::Invalid, "the second sofa has not three cushions");
        Say(kFar, g_farEid);
        return Go(Step::FarAsk);
    case Step::FarAsk: {   // the ask came before this word on the same stream
        if (!Take(kAsked, v)) return Wait("slot 1 asked nothing");
        void* const body = Body(1);
        FVector sitter{}, sofa{};
        if (!body || !g_far.Get() || !E::TryGetActorLocation(body, sitter) || !E::TryGetActorLocation(g_far.Get(), sofa))
            return End(RV::Outcome::Invalid, "no distance to the second sofa");
        if (!Judge(Check::FarAsk, !(CS::SeatOf(1) == CS::Seat{g_farEid, 2}), "the host seated slot 1 from %.0f m away",
                   Flat(sitter, sofa) / 100.f))
            return;
        Say(kBurst);
        return Go(Step::Burst);
    }
    case Step::Burst: {
        if (!g_sent) {
            if (!Take(kAsked, v)) return Wait("slot 1 sent no burst");
            g_sent = true;
        }
        const CS::Seat now = CS::SeatOf(1);
        if (!Settled((now.eid << 8) | now.box)) return Wait("slot 1's seat did not settle after the burst");
        if (!Judge(Check::Burst, now == CS::Seat{g_seat.eid, 2},
                   "after ten asks in one tick the host has slot 1 on eid=%u, cushion %u, not the third cushion", now.eid,
                   static_cast<unsigned>(now.box)))
            return;
        Say(kStandAsk, now.box);
        return Go(Step::BurstUp);
    }
    case Step::BurstUp:
        if (!Settled(CS::SeatOf(1).eid ? 1u : 0u)) return Wait("slot 1's stand did not settle");
        if (g_reading) return End(RV::Outcome::Invalid, "slot 1's stand after the burst was not taken");
        Say(kPress, 2);
        return Go(Step::Third);
    case Step::Third: {
        if (!g_sent) {
            if (!Take(kSat, v)) return Wait("slot 1 did not sit again");
            g_sent = true;
        }
        if (!Settled(Wrong(1, 2))) return Wait("no settled look at slot 1's body");
        if (!Judge(Check::Third, g_reading == 0, "slot 1 sits on the third cushion, and the host sees its body: it %s",
                   What(g_reading)))
            return;
        // The game's strong hand: a sofa is heavy, and a plain one only drags it from the spot it looks at.
        const bool strong = ue_wrap::field_io::WriteBoolProperty(me, L"hulkMode", true);
        const bool held = strong && ue_wrap::player_grab::PickUpIntoHand(me, g_sofa.Get());
        ue_wrap::field_io::WriteBoolProperty(me, L"hulkMode", false);
        if (!held || !coop::prop_hold::HeldByOther(g_sofa.Get(), 1))
            return End(RV::Outcome::Invalid, "the host could not take the sofa in hand (strong=%d held=%d)", strong ? 1 : 0, held ? 1 : 0);
        return Go(Step::Hand);
    }
    case Step::Hand:   // the host's own table has settled before slot 1 is asked
        if (!Settled(CS::SeatOf(1).eid ? 1u : 0u)) return Wait("slot 1's seat did not settle with the sofa in hand");
        Skip(kUp);
        Skip(kStill);
        Say(kReport);
        return Go(Step::Answer);
    case Step::Answer: {
        const bool up = Take(kUp, v);
        if (!up && !Take(kStill, v)) return Wait("slot 1 did not say whether it still sits");
        coop::director::CallOnPlayer(me, L"dropGrabObject");
        if (!Judge(Check::Hand, up, "the host has the sofa in hand and slot 1 still sits on it")) return;
        return End(RV::Outcome::Pass, "both saw each other on a cushion of their own; a taken one, a far ask and a sofa in hand were refused");
    }
    }
}

void Stuck(uint32_t word, const char* what) {
    UE_LOGW("[CHAIR-DRILL] [C] word %u: %s", word, what);
    Say(kStuck, word);
    g_stuck = true;
}

// The guest does the host's words one at a time, in their order.
void ClientTick() {
    if (g_stuck || !coop::net_pump::HasAnnouncedWorldReady() ||
        coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle)
        return;
    void* const me = coop::players::Registry::Get().Local();
    if (!me) return;
    if (!g_redsSent) {
        g_redsSent = true;
        Say(kReds, CS::dev::ArmedReds());
    }
    const bool on = On(me) != nullptr;
    if (g_wasOn && !on) Say(kUp);
    g_wasOn = on;
    if (g_next >= DM::Count(DM::Tag::kChair) - g_markBase) return;
    const uint32_t token = DM::TokenAt(DM::Tag::kChair, g_markBase + g_next);
    const uint32_t word = token >> 24, value = token & 0xFFFFFFu;
    if (g_running != g_next) {
        g_running = g_next;
        Go(0);
    }
    switch (word) {
    case kEid: {
        void* const copy = coop::element::LivePropActor(static_cast<coop::element::ElementId>(value));
        if (!copy || !SB::At(copy, 2)) {
            if (Past(kBoundMs / 2)) Stuck(word, "it has no copy of the sofa");
            return;
        }
        g_sofa.Set(copy);
        g_eid = value;
        break;
    }
    case kLook: {
        if (!Settled(Wrong(0, static_cast<int>(value)))) {
            if (Past(kBoundMs)) Stuck(word, "no settled look at the host's body");
            return;
        }
        UE_LOGI("[CHAIR-DRILL] [C] the host's body %s", What(g_reading));
        Say(kSaw, g_reading);
        break;
    }
    case kPress:
        if (!g_sent) {
            if (!Press(me, static_cast<int>(value))) return Stuck(word, "the press did not run");
            g_sent = true;
            return;
        }
        if (!Settled(OwnSeat(me))) {
            if (Past(kBoundMs)) Stuck(word, "the press did not settle");
            return;
        }
        if (g_reading) return Stuck(word, "the press did not seat it");
        Say(kSat, value);
        break;
    case kStand:
        ue_wrap::atv_passenger_seat::Unsit(me);
        break;
    case kFar:
        if (!CS::dev::Ask({value, 2})) return Stuck(word, "the far ask was not sent");
        Say(kAsked);
        break;
    case kBurst: {
        bool sent = true;
        for (int i = 0; i < 9; ++i) sent = CS::dev::Ask({g_eid, 0}) && sent;
        sent = CS::dev::Ask({g_eid, 2}) && sent;
        if (!sent) return Stuck(word, "the burst was not sent");
        Say(kAsked);
        break;
    }
    case kStandAsk:
        if (!CS::dev::Ask({g_eid, static_cast<uint8_t>(value)}, /*stand=*/true)) return Stuck(word, "the stand was not sent");
        break;
    case kReport:
        if (!Settled(on ? 1u : 0u)) {
            if (Past(kBoundMs)) Stuck(word, "its own sit did not settle");
            return;
        }
        Say(g_reading ? kStill : kUp);
        break;
    default:
        break;
    }
    ++g_next;
}

}  // namespace

void Tick(coop::net::Session* session) {
    static const bool armed = Armed();
    if (!session || !armed || g_ended) return;
    g_session = session;
    if (!g_started) {
        g_started = true;
        DM::Enable();
        g_markBase = DM::Count(DM::Tag::kChair);
        Go(0);
    }
    if (!Heard(kEnded).empty()) {
        g_ended = true;
        return;
    }
    if (session->role() == coop::net::Role::Host) HostTick(*session);
    else if (coop::players::Registry::Get().LocalPeerId() == 1) ClientTick();
}

}  // namespace coop::dev::chair_drill
