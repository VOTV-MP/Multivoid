// coop/dev/chair_drill.cpp -- see coop/dev/chair_drill.h.
//
// A FAIL is decided on a seat or a body looked at for kLookMs. A bound on anything else only says INVALID.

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

#include <cstdint>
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
enum class Arm : uint8_t { Off, Sit, Join };

// Host to slot 1: kEid, then what to do: kPress a cushion, kLook at the host on one, kAskFar, kStand. Slot 1 to the host: kSat
// on a cushion, kSaw or kNot (kWhat) of the host's body, kUp each time it is off the sofa, kAsked, and kStuck at a step.
constexpr uint32_t kEnded = 1, kEid = 2, kPress = 3, kLook = 4, kAskFar = 5, kStand = 6, kSat = 7, kSaw = 8, kNot = 9, kUp = 10,
                   kAsked = 11, kStuck = 12;
constexpr const char* kWhat[] = {"is on its cushion", "is not seated on the sofa", "is on another cushion", "has no seat pose"};
constexpr uint64_t kBoundMs = 180000;
constexpr uint64_t kLookMs = 10000;
constexpr uint64_t kSteadyMs = 1500;
constexpr float kFarCm = 3000.f, kSlackCm = 15.f;

coop::net::Session* g_session = nullptr;
bool g_started = false, g_ended = false, g_wasOn = false;
int g_step = 0;
uint32_t g_markBase = 0, g_done = 0;
uint64_t g_stepAt = 0, g_steadyAt = 0;
CS::Seat g_seat;
ue_wrap::CachedObjRef g_sofa;

Arm CurrentArm() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::chair_drill);
        return v == "sit" ? Arm::Sit : v == "join" ? Arm::Join : Arm::Off;
    }();
    return arm;
}

void Go(int step) {
    g_step = step;
    g_stepAt = ::GetTickCount64();
    g_steadyAt = 0;
}
bool Past(uint64_t ms) { return ::GetTickCount64() - g_stepAt > ms; }

void Say(uint32_t word, uint32_t value = 0) {
    const uint32_t token = (word << 24) | (value & 0xFFFFFFu);
    if (g_session->role() == coop::net::Role::Host) DM::SendToSlot(*g_session, 1, DM::Tag::kChair, token);
    else DM::Send(*g_session, DM::Tag::kChair, token);
}

template <class... A>
void End(RV::Outcome o, const char* fmt, A... args) {
    RV::Say(kTag, o, fmt, args...);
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

void* On(void* me) {
    void* on = nullptr;
    return E::ReadMainPlayerSittingOn(me, on) ? on : nullptr;
}

// The cushion's own use, as a press on it runs it.
bool Press(void* me, int cushion) { return coop::director::CallWithPlayer(SB::At(g_sofa.Get(), cushion), L"actionOptionIndex", me); }

// A place to stand, before that cushion or `cm` from it.
bool Before(int cushion, float cm, FVector& at, FRotator& rot) {
    if (!SB::CapsuleAt(SB::At(g_sofa.Get(), cushion), at, rot)) return false;
    at = ue_wrap::root_frame::FromRootFrame({cm, 0.f, 60.f}, at, FRotator{0.f, rot.Yaw, 0.f});
    rot = FRotator{0.f, rot.Yaw + 180.f, 0.f};
    return true;
}

// What is wrong with the body of `slot`, which sits on that cushion (kWhat); 0 = nothing.
uint32_t Wrong(int slot, int cushion) {
    void* const sofa = g_sofa.Get();
    coop::RemotePlayer* const p = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(slot));
    void *const body = p && p->valid() ? p->actor() : nullptr, *parent = nullptr;
    FVector at{}, want{};
    FRotator rot{};
    bool pose = false;
    if (!body || !E::GetAttachParentActor(body, parent) || parent != sofa) return 1;
    if (!E::TryGetActorLocation(body, at) || !SB::BodyAt(SB::At(sofa, cushion), want, rot) || DG::Dist(at, want) > kSlackCm) return 2;
    return ue_wrap::puppet::GetOnAtv(body, pose) && pose ? 0u : 3u;
}

// The same for kSteadyMs on end, or wrong for kLookMs: true once it is settled, with the last thing wrong.
bool Settled(uint32_t wrong) {
    if (wrong) {
        g_steadyAt = 0;
        return Past(kLookMs);
    }
    if (!g_steadyAt) g_steadyAt = ::GetTickCount64();
    return ::GetTickCount64() - g_steadyAt > kSteadyMs;
}

void Wait(const char* what) {
    if (Past(kBoundMs)) End(RV::Outcome::Invalid, "%s", what);
}

bool GuestIn(coop::net::Session& s) {
    return s.IsSlotWorldReady(1) && coop::prop_snapshot::IsBracketClosed(1) && !coop::join_window_baseline::IsLateWindowOpen(1);
}

bool SendGuest(coop::net::Session& s, int cushion, float cm) {
    FVector at{};
    FRotator rot{};
    return Before(cushion, cm, at, rot) && coop::teleport_client::OrderToPose(s, 1, at, rot);
}

void* Lay(const FVector& at) {
    namespace CR = ue_wrap::class_resolve;
    void* const cls = CR::ResolveClass(kSofa, CR::AnyFamily(), CR::Load::Immediate).cls;
    void* const a = cls ? E::BeginDeferredSpawn(cls, at, FRotator{}) : nullptr;
    if (!a) return nullptr;
    ue_wrap::spawner_stamp::Stamp(cls, a);
    return E::FinishDeferredSpawn(a, at, FRotator{}) ? a : nullptr;
}

void HostTick(coop::net::Session& s) {
    void* const me = coop::players::Registry::Get().Local();
    if (!me) return;
    if (const auto stuck = Heard(kStuck); !stuck.empty())
        return End(RV::Outcome::Invalid, "slot 1 could not go on at its step %u (the host's %d)", stuck[0], g_step);
    if (const auto wrong = Heard(kNot); !wrong.empty())
        return End(RV::Outcome::Fail, "slot 1 sees the host, who sits, and its body %s", kWhat[wrong[0] & 3u]);
    const bool join = CurrentArm() == Arm::Join;
    FVector at{};
    FRotator rot{};
    switch (g_step) {
    case 0: {
        if (!coop::host_world_settle::Settled() || (!join && !GuestIn(s))) return;
        if (join && s.IsSlotWorldReady(1)) return End(RV::Outcome::Invalid, "slot 1 was in before the host sat");
        if (!E::TryGetActorLocation(me, at)) return;
        FVector spot{};
        if (!DG::FindSpot(me, at, 300.f, kSofa, 1000.f, "CHAIR-DRILL", spot)) return End(RV::Outcome::Invalid, "no open ground near the host");
        void* const sofa = Lay({spot.X, spot.Y, spot.Z + 40.f});
        if (!sofa) return End(RV::Outcome::Invalid, "no sofa could be laid");
        g_sofa.Set(sofa);
        return Go(1);
    }
    case 1: {
        const auto eid = coop::prop_element_tracker::GetPropElementIdForActor(g_sofa.Get());
        if (eid == coop::element::kInvalidId || eid == 0u || !Past(3000)) return Wait("the sofa got no element id");
        g_seat.eid = static_cast<uint32_t>(eid);
        if (!SB::At(g_sofa.Get(), 2)) return End(RV::Outcome::Invalid, "the sofa has not three cushions");
        if (!Before(1, 170.f, at, rot) || !coop::teleport_client::ApplyLocally({at.X, at.Y, at.Z, 0.f, rot.Yaw, 0.f}))
            return End(RV::Outcome::Invalid, "the host could not go to the sofa");
        return Go(join ? 20 : 2);
    }
    case 2:
        if (!Past(500)) return;
        if (!SendGuest(s, 0, 170.f)) return End(RV::Outcome::Invalid, "slot 1 could not be sent to the sofa");
        Say(kEid, g_seat.eid);
        Say(kPress, 0);
        return Go(3);
    case 3: {
        if (Heard(kSat).empty()) return Wait("slot 1 did not sit");
        const uint32_t wrong = Wrong(1, 0);
        if (!Settled(wrong)) return;
        if (wrong) return End(RV::Outcome::Fail, "slot 1 sits, and the host sees its body: it %s", kWhat[wrong]);
        if (!Press(me, 0)) return End(RV::Outcome::Invalid, "the host's press did not run");
        return Go(4);
    }
    case 4:
        if (!Past(kSteadyMs)) return;
        if (On(me)) return End(RV::Outcome::Fail, "the host sat down on slot 1's cushion");
        if (!Press(me, 1)) return End(RV::Outcome::Invalid, "the host's second press did not run");
        return Go(5);
    case 5:
        if (On(me) != g_sofa.Get() || !Past(kSteadyMs)) return Past(kLookMs) ? End(RV::Outcome::Fail, "the host could not sit beside slot 1") : void();
        Say(kLook, 1);
        return Go(join ? 21 : 6);
    case 6:
        if (Heard(kSaw).empty()) return Wait("slot 1 said nothing of the host's body");
        ue_wrap::atv_passenger_seat::Unsit(me);
        g_done = static_cast<uint32_t>(Heard(kUp).size());
        Say(kStand);
        return Go(7);
    case 7: {
        if (Heard(kUp).size() == g_done) return Wait("slot 1 did not stand");
        const bool seated = Wrong(1, 0) != 1 || CS::SeatOf(1).eid;
        if (!Settled(seated ? 1u : 0u)) return;
        if (seated) return End(RV::Outcome::Fail, "slot 1 stands, and the host still sees it seated");
        if (!SendGuest(s, 2, kFarCm)) return End(RV::Outcome::Invalid, "slot 1 could not be sent away");
        return Go(8);
    }
    case 8:
        if (!Past(3000)) return;
        Say(kAskFar, 2);
        return Go(9);
    case 9:   // the ask came before this word on the same stream
        if (Heard(kAsked).empty()) return Wait("slot 1 asked nothing");
        if (CS::SeatOf(1).eid) return End(RV::Outcome::Fail, "the host seated slot 1 from %.0f m away", kFarCm / 100.f);
        if (!SendGuest(s, 2, 170.f)) return End(RV::Outcome::Invalid, "slot 1 could not be sent back");
        return Go(10);
    case 10:
        if (!Past(3000)) return;
        Say(kPress, 2);
        return Go(11);
    case 11: {
        if (Heard(kSat).size() < 2) return Wait("slot 1 did not sit again");
        const uint32_t wrong = Wrong(1, 2);
        if (!Settled(wrong)) return;
        if (wrong) return End(RV::Outcome::Fail, "slot 1 sits on the third cushion, and the host sees its body: it %s", kWhat[wrong]);
        g_done = static_cast<uint32_t>(Heard(kUp).size());
        // The game's strong hand: a sofa is heavy, and a plain one only drags it from the spot it looks at.
        const bool strong = ue_wrap::field_io::WriteBoolProperty(me, L"hulkMode", true);
        const bool held = strong && ue_wrap::player_grab::PickUpIntoHand(me, g_sofa.Get());
        ue_wrap::field_io::WriteBoolProperty(me, L"hulkMode", false);
        if (!held || !coop::prop_hold::HeldByOther(g_sofa.Get(), 1))
            return End(RV::Outcome::Invalid, "the host could not take the sofa in hand (strong=%d held=%d)", strong ? 1 : 0, held ? 1 : 0);
        return Go(12);
    }
    case 12:
        if (Heard(kUp).size() == g_done) {
            if (!Past(kLookMs)) return;
            return End(RV::Outcome::Fail, "the host has the sofa in hand and slot 1 still sits on it");
        }
        coop::director::CallOnPlayer(me, L"dropGrabObject");
        return End(RV::Outcome::Pass, "both saw each other on a cushion of their own; a taken one, a far ask and a sofa in hand were refused");
    case 20:   // the join arm: the host sits alone
        if (!Past(500)) return;
        if (!Press(me, 1)) return End(RV::Outcome::Invalid, "the host's press did not run");
        return Go(22);
    case 22:
        if (!Past(kSteadyMs)) return;
        if (On(me) != g_sofa.Get() || s.IsSlotWorldReady(1)) return End(RV::Outcome::Invalid, "the host did not sit before slot 1 was in");
        return Go(23);
    case 23:
        if (!GuestIn(s)) return Wait("slot 1 did not come in");
        Say(kEid, g_seat.eid);
        Say(kLook, 1);
        return Go(21);
    case 21:
        if (Heard(kSaw).empty()) return Wait("slot 1 said nothing of the host's body");
        return End(RV::Outcome::Pass, "slot 1 joined and saw the host on its cushion");
    default:
        return;
    }
}

void Stuck(const char* what) {
    UE_LOGW("[CHAIR-DRILL] [C] step %d: %s", g_step, what);
    Say(kStuck, static_cast<uint32_t>(g_step));
    Go(99);
}

void ClientTick() {
    if (g_step == 99 || !coop::net_pump::HasAnnouncedWorldReady() ||
        coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle)
        return;
    void* const me = coop::players::Registry::Get().Local();
    const auto eids = Heard(kEid);
    if (!me || eids.empty()) return;
    if (!g_sofa.Get()) {
        void* const copy = coop::element::LivePropActor(static_cast<coop::element::ElementId>(eids[0]));
        if (copy && SB::At(copy, 2)) g_sofa.Set(copy);
        else if (Past(kBoundMs / 2)) Stuck("it has no copy of the sofa");
        return;
    }
    const bool on = On(me) != nullptr;
    if (g_wasOn && !on) Say(kUp);
    g_wasOn = on;
    const auto presses = Heard(kPress), looks = Heard(kLook);
    static size_t s_pressed = 0;
    static bool s_looked = false, s_asked = false, s_stood = false;
    switch (g_step) {
    case 0:
        if (presses.size() > s_pressed) return Go(1);
        if (!looks.empty() && !s_looked) return Go(3);
        if (!Heard(kAskFar).empty() && !s_asked) {
            s_asked = true;
            if (!CS::dev::Ask({eids[0], 2})) return Stuck("the ask was not sent");
            Say(kAsked);
        }
        if (!Heard(kStand).empty() && !s_stood) {
            s_stood = true;
            ue_wrap::atv_passenger_seat::Unsit(me);
        }
        return;
    case 1:   // it stands before the cushion by now
        if (!Past(3000)) return;
        if (!Press(me, static_cast<int>(presses[s_pressed]))) return Stuck("the press did not run");
        return Go(2);
    case 2:
        if (!on) return Past(kLookMs) ? Stuck("the press did not seat it") : void();
        Say(kSat, presses[s_pressed++]);
        return Go(0);
    case 3: {
        const uint32_t wrong = Wrong(0, static_cast<int>(looks[0]));
        if (!Settled(wrong)) return;
        s_looked = true;
        UE_LOGI("[CHAIR-DRILL] [C] the host's body %s", kWhat[wrong]);
        Say(wrong ? kNot : kSaw, wrong);
        return Go(0);
    }
    default:
        return;
    }
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (!session || CurrentArm() == Arm::Off || g_ended) return;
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
