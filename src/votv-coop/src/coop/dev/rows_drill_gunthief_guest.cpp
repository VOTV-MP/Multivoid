// coop/dev/rows_drill_gunthief_guest.cpp -- the creature rows' drill's gun-thief step: the guest's turns, and the hand
// and the event's tick both sides use. The guest judges what it alone can see: whether its own game bears a thief,
// whether its copy of the gun goes with its copy of the thief, and what its hand holds. The host's parts are
// rows_drill_gunthief.cpp's. See coop/dev/rows_drill.h.

#include "rows_drill_gunthief.h"  // the held gun on a walk (src-local)
#include "rows_drill_internal.h"  // what the halves share (src-local)

#include "coop/creatures/npc_mirror_brain.h"
#include "coop/dev/director/aimed_grab.h"  // the E grab
#include "coop/dev/drill_hand.h"
#include "coop/player/player_damage.h"
#include "coop/session/teleport_client.h"
#include "coop/world/shared_births.h"

#include "harness/autotest/meet.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/world/daynightcycle.h"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace coop::dev::rows_drill::detail {
namespace {

namespace PS = harness::autotest::peer_signal;
namespace PD = coop::player_damage;
namespace NB = coop::npc_mirror_brain;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace GP = gun_thief_places;
using ue_wrap::FVector;

constexpr float kBesideCm = 150.f;  // the gun this near the thief goes with it
constexpr float kLeftCm = 1000.f;   // and this far from where it lay has left the place
constexpr int   kReads = 3;         // in a row

// `judge` on the game thread every 100 ms until it answers: empty keeps waiting. A copy that hit this player answers
// at once; the bound only says INVALID.
template <class Judge>
std::string Until(const char* missing, int seconds, Judge judge) {
    for (int i = 0; i < seconds * 10; ++i) {
        std::string out;
        if (!TU::OnGT([&] {
                out = PD::MirrorHitCount() != 0 ? std::string("FAIL the guest was hit by a copy") : judge();
            }))
            return "INVALID a read task faulted";
        if (!out.empty()) return out;
        ::Sleep(100);
    }
    return std::string("INVALID ") + missing;
}

// The actor this player's hand holds, or null. Game thread.
void* InHand() {
    E::MainPlayerGrabState state{};
    void* const me = Me();
    if (!me || !E::ReadMainPlayerGrabState(me, state)) return nullptr;
    return state.holdingActor && R::IsLive(state.holdingActor) ? state.holdingActor : nullptr;
}

float Flat(const FVector& a, const FVector& b) { return std::hypot(a.X - b.X, a.Y - b.Y); }

// The copy's gun copy: exactly one, with a place. Game thread.
bool GunAt(FVector& out) {
    const std::vector<void*> guns = InstancesOf(kGunCls);
    return guns.size() == 1 && E::TryGetActorLocation(guns[0], out);
}

std::string GunStands(std::istringstream& args) {
    FVector spot{};
    if (!(args >> spot.X >> spot.Y >> spot.Z)) return "INVALID the gun's place does not parse";
    return Until("the guest never had the gun's copy where the host stood it", 60, [&] {
        FVector at{};
        return std::string(GunAt(at) && Flat(at, spot) <= 300.f ? "ok" : "");
    });
}

std::string NoneHere() {
    return Until("the guest still has a gun or a thief", 60, [] {
        return std::string(InstancesOf(kThiefCls).empty() && InstancesOf(kGunCls).empty() ? "ok" : "");
    });
}

// The day and hour event_arirStealsGun_C asks for before it rolls.
std::string Night() {
    return Until("the guest's clock never read a night from day 24 on", 120, [] {
        int32_t hour = 0, minute = 0, day = 0;
        const bool read = ue_wrap::daynightcycle::ReadTimeZ(hour, minute, day);
        const bool night = read && day >= 24 && (hour >= 18 || hour <= 6);
        return std::string(night ? "ok" : "");
    });
}

std::string StandAtSpot(std::istringstream& args) {
    coop::teleport_client::ApplyArgs to{};
    if (!(args >> to.locX >> to.locY >> to.locZ >> to.rotYaw >> to.rotPitch)) return "INVALID the stand does not parse";
    if (!OnFeet()) return "INVALID this player never stood up";
    bool moved = false;
    TU::OnGT([&] { moved = coop::teleport_client::ApplyLocally(to); });
    if (!moved) return "INVALID the teleport to the stand did not run";
    const std::string fault = GroundFault();
    return fault.empty() ? std::string("ok") : "INVALID " + fault;
}

// The gun in this player's grip by E: the actor grabbed is the gun. Game thread.
bool GunGripped() {
    void* const held = Me() ? coop::director::Grabbing(Me()) : nullptr;
    return held && R::IsLive(held) && R::ClassNameOf(held) == kGunCls;
}

// The gun's copy taken by the use key's grab, as a player takes it, from where this player stands.
std::string Grab() {
    std::unique_ptr<coop::director::AimedGrab> grab;
    TU::OnGT([&] {
        const std::vector<void*> guns = InstancesOf(kGunCls);
        if (Me() && guns.size() == 1) grab = std::make_unique<coop::director::AimedGrab>(Me(), guns[0]);
    });
    if (!grab) return "INVALID no gun's copy to grab";
    auto state = coop::director::GrabState::Working;
    TU::Poll("the guest's E grab of the gun", 90, [&] {
        state = grab->Tick();
        return state != coop::director::GrabState::Working;
    });
    if (state == coop::director::GrabState::Grabbed) return "ok";
    return TU::Text("INVALID the guest's E grab did not take the gun: %s", grab->Why());
}

// This player moved to a stand with the gun in the grip: the game's teleport takes what a player holds along.
std::string CarryTo(std::istringstream& args) {
    bool held = false;
    TU::OnGT([&] { held = GunGripped(); });
    if (!held) return "INVALID the guest lost the gun before the move";
    const std::string stood = StandAtSpot(args);
    if (stood != "ok") return stood;
    const bool kept = TU::Poll("the gun in the guest's grip at the new stand", 10, [] {
        FVector at{}, its{};
        return GunGripped() && E::TryGetActorLocation(Me(), at) && GunAt(its) && Flat(at, its) <= 300.f;
    });
    return kept ? "ok" : "INVALID the move dropped the guest's grip on the gun";
}

// The grip let go by the game's own verb.
std::string Release() {
    bool called = false;
    TU::OnGT([&] { called = Me() && coop::director::CallOnPlayer(Me(), L"dropGrabObject"); });
    if (!called || !TU::Poll("the guest's grip to open", 30, [] { return !coop::director::Grabbing(Me()); }))
        return "INVALID the guest did not let go of the gun";
    return "ok";
}

// This game's own event rolls, the gun's copy standing: the birth is refused, so no thief stands here but the host's.
std::string Own() {
    std::string out = "INVALID the guest's event task faulted";
    TU::OnGT([&] {
        const uint32_t refused = coop::shared_births::RefusalsOf(kThiefCls);
        const bool ran = TickThiefEvent();
        const uint32_t now = coop::shared_births::RefusalsOf(kThiefCls);
        const std::vector<void*> thieves = InstancesOf(kThiefCls);
        bool own = false;
        for (void* const thief : thieves) own = own || !NB::IsMarkedMirror(thief);
        if (!ran)
            out = "INVALID the guest has no event_arirStealsGun_C to tick";
        else if (own)
            out = "FAIL the guest's game made its own thief";
        else if (now == refused + 1 && thieves.empty())
            out = "ok";
        else
            out = TU::Text("INVALID the guest's event bore nothing to refuse (its gates are closed): refused %u, "
                           "thieves %u", now - refused, static_cast<unsigned>(thieves.size()));
    });
    return out;
}

// The copy of the thief the host holds at `a`, then at `b`: its gun is beside it at one of the two, or it still lies
// where it lay while the thief's copy is at the second.
std::string Carried(int n, std::istringstream& args) {
    FVector lay{}, a{}, b{};
    int emptyHand = 0;
    if (!(args >> lay.X >> lay.Y >> lay.Z >> a.X >> a.Y >> a.Z >> b.X >> b.Y >> b.Z >> emptyHand))
        return "INVALID the spots do not parse";
    PS::Mark(WatchingName(n).c_str());
    int beside = 0, first = 0, second = 0;
    bool saidFirst = false;
    return Until("the guest never saw its thief at the places the host held it", 120, [&] {
        std::string aborted;
        if (PS::Peek(TU::AbortName(n).c_str(), aborted)) return std::string("GONE");
        const std::vector<void*> thieves = InstancesOf(kThiefCls);
        FVector its{}, at{};
        if (thieves.size() == 1 && !NB::IsMarkedMirror(thieves[0]))
            return std::string("FAIL the guest's game made its own thief");
        if (thieves.size() != 1 || !E::TryGetActorLocation(thieves[0], its) || !GunAt(at)) {
            beside = first = second = 0;
            return std::string();
        }
        const bool atA = Flat(its, a) <= kBesideCm, atB = Flat(its, b) <= kBesideCm;
        const bool with = Cm(at, its) <= kBesideCm && Flat(at, lay) > kLeftCm;
        const bool full = emptyHand != 0 && InHand();
        beside = (atA || atB) && with && !full ? beside + 1 : 0;
        if (beside >= kReads) {
            UE_LOGI("rows: the guest sees the gun %.0f cm from its thief, %.0f cm from where it lay", Cm(at, its),
                    Flat(at, lay));
            return std::string("ok");
        }
        first = atA && !with ? first + 1 : 0;
        if (first >= kReads && !saidFirst) {
            PS::Mark((kThiefAtFirst + std::to_string(n)).c_str());
            saidFirst = true;
        }
        second = atB && Flat(at, lay) <= kBesideCm ? second + 1 : 0;
        return std::string(second >= kReads ? "FAIL the gun did not go with the thief" : "");
    });
}

// The gun this player's hand kept from the thief: held here, and no other gun in this world.
std::string Kept() {
    return Until("the guest's hand never held the one gun of its world", 60, [] {
        void* const held = InHand();
        const std::vector<void*> guns = InstancesOf(kGunCls);
        return std::string(held && guns.size() == 1 && guns[0] == held && InstancesOf(kThiefCls).empty() ? "ok" : "");
    });
}

// The host's copy of the gun in this player's hand stands where they hold it.
std::string HeldAt(std::istringstream& args) {
    FVector theirs{}, mine{};
    if (!(args >> theirs.X >> theirs.Y >> theirs.Z)) return "INVALID the copy's place does not parse";
    bool read = false;
    TU::OnGT([&] { read = InHand() && E::TryGetActorLocation(InHand(), mine); });
    if (!read) return "INVALID the guest's hand holds nothing to compare";
    UE_LOGI("rows: the host's copy of the held gun is %.0f cm off along the ground and %.0f cm in height",
            Flat(theirs, mine), theirs.Z - mine.Z);
    if (Cm(theirs, mine) <= GP::kHeldSlackCm) return "ok";
    return TU::Text("FAIL the host's copy of the held gun is %.0f cm from the hand", Cm(theirs, mine));
}

// This player walks to the place, and where the gun hangs from their body the while is the answer.
std::string WalkHolding(std::istringstream& args) {
    FVector to{};
    if (!(args >> to.X >> to.Y >> to.Z)) return "INVALID the walk's end does not parse";
    std::atomic<bool> walking{true};
    GP::Hang hung;
    std::thread reader([&] {
        while (walking.load()) {
            TU::OnGT([&] {
                FVector body{}, gun{};
                if (InHand() && E::TryGetActorLocation(Me(), body) && E::TryGetActorLocation(InHand(), gun))
                    hung.Add(body, gun);
            });
            ::Sleep(50);
        }
    });
    const bool there =
        harness::autotest::meet::WalkToPoint(TU::Tag(), to, 200.f, "15 m with the gun in the hand", /*keepHand=*/true);
    walking.store(false);
    reader.join();
    UE_LOGI("rows: on the walk the held gun hung %.1f cm ahead of this player's body and %.1f over it, %d reads "
            "(%.1f to %.1f)", hung.Ahead(), hung.Up(), hung.reads, hung.low, hung.high);
    if (!there || hung.reads < 20) return TU::Text("INVALID the walk with the gun was read %d times", hung.reads);
    return TU::Text("ok %.1f %.1f", hung.Ahead(), hung.Up());
}

}  // namespace

bool TickThiefEvent() {
    const std::vector<void*> events = InstancesOf(kThiefEventCls);
    if (events.empty()) return false;
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(events[0]), L"ReceiveTick"));
    return f.valid() && f.Set<float>(L"DeltaSeconds", 0.f) && ue_wrap::Call(events[0], f);
}

bool TakeGunInHand() {
    bool wrote = false;
    TU::OnGT([&] { wrote = coop::dev::drill_hand::TakeIntoHandNow(kGunItem, kGunCls, nullptr, kGunItem); });
    return wrote && TU::Poll("this player's hand to hold the gun", 30, [] {
        void* const held = InHand();
        return held && R::ClassNameOf(held) == kGunCls;
    });
}

bool EmptyHand() {
    bool wrote = false;
    TU::OnGT([&] { wrote = coop::dev::drill_hand::TakeIntoHandNow(L"None", nullptr); });
    return wrote && TU::Poll("this player's hand to empty", 30, [] { return !InHand(); });
}

void* HandActor() { return InHand(); }

std::string ThiefGuest(int n, const std::string& verb, std::istringstream& args) {
    if (verb != "thief") return {};
    std::string what;
    args >> what;
    if (what == "gun") return GunStands(args);
    if (what == "none") return NoneHere();
    if (what == "clock") return Night();
    if (what == "stand") return StandAtSpot(args);
    if (what == "held") return HeldAt(args);
    if (what == "kept") return Kept();
    if (what == "walk") return WalkHolding(args);
    if (what == "grab") return Grab();
    if (what == "carry") return CarryTo(args);
    if (what == "release") return Release();
    if (what == "own") return Own();
    if (what == "grip") return TakeGunInHand() ? "ok" : "INVALID the guest's hand did not take the gun";
    if (what == "empty") return EmptyHand() ? "ok" : "INVALID the guest's hand did not empty";
    if (what == "carried") return Carried(n, args);
    return "INVALID no such thief command: " + what;
}

}  // namespace coop::dev::rows_drill::detail
