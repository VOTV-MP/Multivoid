// coop/dev/rows_drill_gunthief.cpp -- the creature rows' drill's gun-thief step, the host's parts, each with a gun of
// its own and a thief its own event bore: the guest's game bears none (own); a gun in the world goes with the thief on
// the guest (take); a gun in the guest's hand is asked for, then goes (hand); a gun the guest carries by E the thief
// follows, then takes once let go of (follow); the one punch on a guest, its slap unheard on the host (slap); a player
// who joins again has the same (all); and apart, a host with no guest (alone). The thief and the players are placed,
// never walked, and each verdict is decided by an event; a time bound only says INVALID. The guest's turns are
// rows_drill_gunthief_guest.cpp's. See coop/dev/rows_drill.h.

#include "rows_drill_gunthief.h"  // the places and the held gun (src-local)
#include "rows_drill_internal.h"  // what the halves share (src-local)

#include "drill_creature_stage.h"  // the stage of the creature drills (src-local)

#include "coop/cheats/item_spawn.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/gun_thief_host.h"
#include "coop/creatures/let_go_request.h"
#include "coop/creatures/npc_world_enum.h"
#include "coop/dev/set_clock.h"
#include "coop/element/registry.h"
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/player_damage.h"
#include "coop/props/prop_drive_host.h"
#include "coop/props/remote_prop.h"
#include "harness/session_runtime.h"

#include "ue_wrap/actors/gun_thief.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/world/daynightcycle.h"

#include <cmath>
#include <iterator>
#include <string>
#include <vector>

namespace coop::dev::rows_drill::detail {
namespace {

namespace IS = coop::cheats::item_spawn;
namespace ST = coop::dev::drill_stage;
namespace PS = harness::autotest::peer_signal;
namespace PD = coop::player_damage;
namespace HI = coop::hand_item;
namespace LG = coop::let_go_request;
namespace GT = ue_wrap::gun_thief;
namespace FI = ue_wrap::field_io;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace EL = coop::element;
using namespace gun_thief_places;
using ue_wrap::FVector;

constexpr float kBesideGunCm = 90.f;   // the thief stood by the gun walks the rest itself
constexpr float kBesideBodyCm = 100.f;  // and by a player
constexpr float kOnItsWayCm = 100.f;    // gone this far, it is walking
constexpr float kFarCm = 1000.f;        // where the thief starts from, after a gun a guest carries
constexpr float kCarryCm = 800.f;       // how far the guest carries it off
constexpr float kCarryPitch = -15.f;    // where they look then: the gun hangs lower
constexpr float kReachedCm = 300.f;     // the thief this near the gun has come to it
constexpr int   kTries = 3;            // a thief that ended its walk off before it was judged is staged again

Body g_thief;  // the thief of the part running

bool Never() { return false; }

float Flat(const FVector& a, const FVector& b) { return std::hypot(a.X - b.X, a.Y - b.Y); }
float Yaw(const FVector& from, const FVector& to) { return std::atan2(to.Y - from.Y, to.X - from.X) * 57.29578f; }

// Every thief and every gun of the world, a guest's hand mirror left to its owner. Game thread.
void RemoveAll() {
    for (void* const thief : InstancesOf(kThiefCls)) E::DestroyActor(thief);
    for (void* const gun : InstancesOf(kGunCls))
        if (HI::SlotOfHandActor(gun) < 0) E::DestroyActor(gun);
}

bool NoneHere() { return InstancesOf(kThiefCls).empty() && InstancesOf(kGunCls).empty(); }

bool Clear(bool alone) {
    if (alone) {
        if (!EmptyHand()) {
            TU::Invalid("the host's hand would not empty");
            return false;
        }
    } else if (!TU::Asked("thief empty", 90)) {
        return false;
    }
    TU::OnGT([] { RemoveAll(); });
    if (!TU::Poll("no gun and no thief here", 60, [] { return NoneHere(); })) {
        TU::Invalid("a gun or a thief outlived its removal");
        return false;
    }
    return alone || TU::Asked("thief none", 90);
}

// A part's set-up: nothing of the last one, then one gun at `spot`, 15 m from both players unless the part says, on
// both screens.
bool SetUp(bool alone, const FVector& spot = g_at.gun) {
    if (!Clear(alone)) return false;
    bool stood = false;
    TU::OnGT([&] {
        std::vector<void*> made;
        stood = IS::SpawnAt("arirGun", spot, 0.f, made) == IS::Result::Ok && !made.empty();
        HostLooksAt(spot);
    });
    if (!stood) {
        TU::Invalid("the gun could not be stood by the game's spawn verb");
        return false;
    }
    return alone || TU::Asked(TU::Text("thief gun %.0f %.0f %.0f", spot.X, spot.Y, spot.Z), 90);
}

// The host's gun of the world, no guest's hand mirror; null when there is none. Game thread.
void* WorldGun() {
    for (void* const gun : InstancesOf(kGunCls))
        if (HI::SlotOfHandActor(gun) < 0) return gun;
    return nullptr;
}

// The gun the thief is after, or null. Game thread.
void* Sought() {
    void* gun = nullptr;
    void* const thief = Live(g_thief);
    return thief && GT::ReadGun(thief, gun) && gun && R::IsLive(gun) ? gun : nullptr;
}

bool OnThief() {
    void* const gun = Sought();
    void* parent = nullptr;
    return gun && E::GetAttachParentActor(gun, parent) && parent == Live(g_thief);
}

// The thief is on its walk, out of any player's reach, and its one punch is used now: a thief born in the sky fails its
// first walk, and one that has punched does not walk again. Off the game thread.
bool SpendOnItsWay(const FVector& from) {
    if (TU::Poll("the thief to walk to the gun", 60, [&] {
            void* const thief = Live(g_thief);
            FVector now{};
            if (!thief) return true;  // ended already: the caller sees it gone and stages it again
            if (!E::TryGetActorLocation(thief, now) || Flat(now, from) < kOnItsWayCm) return false;
            return FI::WriteBoolProperty(thief, L"slapped", true);
        }))
        return true;
    TU::Invalid("the thief never walked to the gun");
    return false;
}

// The host's event bears its thief, which the game's teleport puts at `at` in the same task, before its first walk can
// end. `spent`: its one punch already used. `after`, when given, reads there what it is after.
bool Bear(const FVector& at, bool spent, void** after = nullptr) {
    g_thief = Body{};
    bool ticked = false, born = false;
    TU::OnGT([&] {
        ticked = TickThiefEvent();
        const std::vector<void*> thieves = InstancesOf(kThiefCls);
        if (thieves.size() != 1) return;
        born = true;
        g_thief.ref.Set(thieves[0]);
        coop::npc_world_enum::DrainPendingExSpawns();
        if (after) *after = Sought();
        E::TeleportTo(thieves[0], at, ue_wrap::FRotator{});
    });
    if (!ticked)
        TU::Invalid("the host has no event_arirStealsGun_C to tick");
    else if (!born)
        TU::Invalid("the host's event bore no thief: its gates are closed");
    else if (!TU::Poll("the thief's element", 30, [] {
                 return Live(g_thief) && EL::Registry::Get().EidForActor(Live(g_thief)) != EL::kInvalidId;
             }))
        TU::Invalid("the host's thief got no element");
    else
        return !spent || SpendOnItsWay(at);
    return false;
}

bool BearByGun() {
    FVector at{};
    bool placed = false;
    TU::OnGT([&] { placed = SpotAround(g_at.gun, kBesideGunCm, Yaw(g_at.gun, g_at.host), at); });
    if (!placed) {
        TU::Invalid("no place by the gun for the thief");
        return false;
    }
    return Bear(at, false);
}

// Once a second: how far the thief is from the gun it is after. Its walk ends within 5 cm along the ground, the gun no
// higher over its feet than its half height. Game thread.
void SayReach(void* thief) {
    static uint64_t s_nextMs = 0;
    void* const gun = Sought();
    FVector at{}, its{};
    const uint64_t now = coop::net::NowMs();
    if (now < s_nextMs || !gun || !E::TryGetActorLocation(thief, at) || !E::TryGetActorLocation(gun, its)) return;
    s_nextMs = now + 1000;
    const float half = E::GetActorCharacterHalfHeight(thief);
    UE_LOGI("rows: the thief is %.0f cm from its gun along the ground, the gun %.0f cm over its feet (half height "
            "%.0f)", Flat(at, its), its.Z - (at.Z - half), half);
}

enum class Took { Yes, Gone, Stop };  // Stop: a verdict is said

// The thief's own walk and pull, until the gun is on its hand. `asks`: the gun is in the guest's hand, so it must ask
// them to let go and not give the gun up. `keeps`: it is over the thief's reach, which gives it up and ends by itself;
// a thief that gives another gun up is staged again.
Took WaitTaken(bool asks, bool keeps = false) {
    bool gone = false, asked = false;
    const bool done = TU::Poll("the thief to have the gun on its hand", 90, [&] {
        void* const thief = Live(g_thief);
        if (!thief) {
            gone = true;
            UE_LOGI("rows: the thief ended itself, this player's hand %hs", HandActor() ? "full" : "empty");
            return true;
        }
        SayReach(thief);
        if (asks) {
            asked = asked || LG::StateOf(1) == LG::State::Open;
            if (coop::gun_thief_host::GivesUp(thief)) {
                TU::Fail(asked ? "the thief left though the guest was asked for the gun"
                               : "the thief left without asking for the gun");
                return true;
            }
        } else if (!keeps && coop::gun_thief_host::GivesUp(thief)) {
            gone = true;
            UE_LOGI("rows: the thief gave the gun up");
            return true;
        }
        return OnThief();
    });
    if (TU::Over()) return Took::Stop;
    if (gone) return Took::Gone;
    if (done) return Took::Yes;
    TU::Invalid("the thief never had the gun on its hand");
    return Took::Stop;
}

enum class Seen { Ok, Gone, Stop };

// The thief held 20 m from where the gun lay, and at a second place once the guest has seen its copy at the first with
// no gun beside it; the guest judges. `joins`: the guest is joining again, so it is not waited for to watch.
Seen Judged(const FVector& lay, bool emptyHand, bool joins) {
    FVector a{}, b{};
    bool placed = false;
    TU::OnGT([&] { placed = HoldSpots(lay, a, b); });
    if (!placed) {
        TU::Invalid("no two places 20 m from where the gun lay");
        return Seen::Stop;
    }
    const std::string command =
        TU::Text("thief carried %.0f %.0f %.0f %.0f %.0f %.0f %.0f %.0f %.0f %d", lay.X, lay.Y, lay.Z, a.X, a.Y, a.Z,
                 b.X, b.Y, b.Z, emptyHand ? 1 : 0);
    int n = 0;
    if (joins)
        n = TU::Send(command);
    else if (!SendWatched(command, n))
        return Seen::Stop;
    const std::string mark = kThiefAtFirst + std::to_string(n);
    bool second = false;
    const auto hold = [&] {
        std::string text;
        second = second || PS::Peek(mark.c_str(), text);
        TU::OnGT([&] {
            if (Live(g_thief)) E::SetActorLocation(Live(g_thief), second ? b : a);
        });
    };
    const auto gone = [] {
        bool out = false;
        TU::OnGT([&] { out = !Live(g_thief); });
        return out;
    };
    std::string text;
    const TU::Answer answer = TU::Await(n, joins ? 900 : 150, text, gone, hold);
    if (answer == TU::Answer::Ok) return Seen::Ok;
    return answer == TU::Answer::Gone ? Seen::Gone : Seen::Stop;
}

// The end is made, not awaited: the delegate that ends the thief's walk off. Neither side keeps a gun or a thief.
bool EndMade() {
    bool called = false;
    TU::OnGT([&] { called = Live(g_thief) && GT::End(Live(g_thief)); });
    if (!called) {
        TU::Invalid("the thief's end could not be called");
        return false;
    }
    if (!TU::Poll("the thief and the gun to go", 60, [] { return NoneHere(); })) {
        TU::Invalid("the gun or the thief outlived the thief's end on the host");
        return false;
    }
    return TU::Asked("thief none", 90);
}

// ---- the parts ----

bool Own() { return SetUp(false) && TU::Asked("thief own", 90); }

// A thief that has taken the gun lying in the world, judged on the guest; staged again when it ended first.
bool Carry() {
    for (int i = 0; i < kTries; ++i) {
        if (!SetUp(false)) return false;
        // Its birth streams it until it rests, and would show it going with the thief whatever the thief's claim does.
        if (!TU::Poll("the gun to rest", 60, [] {
                void* const gun = WorldGun();
                return gun && !coop::prop_drive_host::IsDriven(gun);
            })) {
            TU::Invalid("the gun did not come to rest");
            return false;
        }
        if (!BearByGun()) return false;
        const Took took = WaitTaken(false);
        if (took == Took::Stop) return false;
        if (took == Took::Gone) continue;
        const Seen seen = Judged(g_at.gun, false, false);
        if (seen == Seen::Stop) return false;
        if (seen == Seen::Ok) return true;
    }
    TU::Invalid("the thief ended itself before it was judged, %d times", kTries);
    return false;
}

bool Take() { return Carry() && EndMade(); }

// The guest upright at their stand of the layout, facing where the gun lies.
bool GuestBack() {
    const FVector& at = g_at.guest;
    return TU::Asked("stand", 90) &&
           TU::Asked(TU::Text("thief stand %.0f %.0f %.0f %.0f 0", at.X, at.Y, at.Z, Yaw(at, g_at.gun)), 90);
}

// The place `cm` from the guest, toward the host's.
bool ByGuest(float cm, FVector& at) {
    bool placed = false;
    TU::OnGT([&] {
        FVector guest{};
        placed = ST::Puppet() && E::TryGetActorLocation(ST::Puppet(), guest) &&
                 SpotAround(guest, cm, Yaw(guest, g_at.host), at);
        if (placed) HostLooksAt(guest);
    });
    if (!placed) TU::Invalid("no place beside the guest for the thief");
    return placed;
}

// The world's guns on the host: the guest's hand mirror alone.
bool OneInTheirHand() {
    const std::vector<void*> guns = InstancesOf(kGunCls);
    return guns.size() == 1 && HI::SlotOfHandActor(guns[0]) == 1;
}

// The gun in the guest's hand: the world's gun goes, and the hand takes one under its key.
bool IntoTheirHand() {
    if (!SetUp(false)) return false;
    TU::OnGT([] { RemoveAll(); });
    if (!TU::Asked("thief none", 90) || !TU::Asked("thief grip", 90)) return false;
    if (TU::Poll("the host to see the gun in the guest's hand", 60, [] { return OneInTheirHand(); })) return true;
    TU::Invalid("the host never saw the one gun in the guest's hand");
    return false;
}

// The gun in the guest's hand, and the guest crouched: a player who stands and looks ahead holds it 128 cm up, over the
// 84 cm the thief's walk ends under, so it is not taken from them, as in a game alone.
bool Hand() {
    for (int i = 0; i < kTries; ++i) {
        if (!IntoTheirHand()) return false;
        if (!HeldRight("stand") || !HeldRight("crouch")) return false;
        FVector at{};
        void* after = nullptr;
        if (!ByGuest(kFarCm, at) || !Bear(at, true, &after)) return false;
        bool theirs = false;
        TU::OnGT([&] { theirs = after && HI::SlotOfHandActor(after) == 1; });
        if (!theirs) {
            TU::Invalid("the thief is after another gun than the one in the guest's hand");
            return false;
        }
        const Took took = WaitTaken(true);
        if (took == Took::Stop) return false;
        if (took == Took::Gone) continue;
        const Seen seen = Judged(g_at.guest, true, false);
        if (seen == Seen::Stop) return false;
        if (seen == Seen::Ok) return TU::Asked("stand", 90);
    }
    TU::Invalid("the thief ended itself before it was judged, %d times", kTries);
    return false;
}

enum class Came { Yes, Gone, Stop };  // Stop: a verdict is said

// The thief beside the gun a guest holds by E: near it and waiting, the gun never on its hand.
Came WaitBeside() {
    bool gone = false;
    const bool done = TU::Poll("the thief to wait beside the gun the guest carries", 90, [&] {
        void* const thief = Live(g_thief);
        if (!thief) {
            gone = true;
            return true;
        }
        if (OnThief()) {
            TU::Fail("the thief took the gun out of the guest's grip");
            return true;
        }
        if (coop::gun_thief_host::GivesUp(thief)) {
            TU::Fail("the thief gave up a gun a guest carries");
            return true;
        }
        SayReach(thief);
        void* const gun = Sought();
        FVector at{}, its{};
        return gun && coop::gun_thief_host::Waits(thief) && coop::remote_prop::IsActorUnderAnyDrive(gun) &&
               E::TryGetActorLocation(thief, at) && E::TryGetActorLocation(gun, its) && Flat(at, its) <= kReachedCm;
    });
    if (TU::Over()) return Came::Stop;
    if (gone) return Came::Gone;
    if (done) return Came::Yes;
    TU::Invalid("the thief did not come after the gun");
    return Came::Stop;
}

// The stand 8 m off the guest's, away from the host's side. Game thread.
bool CarryStand(FVector& out) {
    for (const float turn : kTurns)
        if (Spot(g_at.guest, kCarryCm, Yaw(g_at.host, g_at.guest) + turn, out) && Flat(out, g_at.host) >= 1000.f)
            return true;
    return false;
}

// A gun the guest carries by E: the thief comes and waits, comes after it when they carry it off, and takes it once let
// go of. The guest is put back where the other parts have them.
bool Follow() {
    for (int i = 0; i < kTries; ++i) {
        if (!GuestBack()) return false;  // a try before this one may have left them 8 m off
        FVector feet{}, off{}, from{};
        bool placed = false;
        TU::OnGT([&] {
            placed = SpotAround(g_at.guest, kBesideBodyCm, Yaw(g_at.guest, g_at.host), feet) && CarryStand(off) &&
                     SpotAround(feet, kFarCm, Yaw(feet, g_at.host), from);
        });
        if (!placed) {
            TU::Invalid("no places for the gun at the guest's feet, the thief 10 m off and a stand 8 m away");
            return false;
        }
        if (!SetUp(false, feet) || !TU::Asked("thief grab", 150)) return false;
        if (!TU::Poll("the host to have the gun in the guest's grip", 30, [] {
                void* const gun = WorldGun();
                return gun && coop::remote_prop::IsActorUnderAnyDrive(gun);
            })) {
            TU::Invalid("the host never had the gun in the guest's grip");
            return false;
        }
        if (!Bear(from, true)) return false;
        Came came = WaitBeside();
        if (came == Came::Stop) return false;
        if (came == Came::Gone) continue;
        TU::OnGT([&] { HostLooksAt(off); });
        const std::string carry =
            TU::Text("thief carry %.0f %.0f %.0f %.0f %.0f", off.X, off.Y, off.Z, Yaw(off, feet), kCarryPitch);
        if (!TU::Asked(carry, 90)) return false;
        if (!TU::Poll("the gun at the guest's new stand", 30, [&] {
                void* const gun = WorldGun();
                FVector its{};
                return gun && E::TryGetActorLocation(gun, its) && Flat(its, off) <= 300.f;
            })) {
            TU::Invalid("the host never had the gun at the guest's new stand");
            return false;
        }
        // Standing, or crouched and looking ahead down a slope, they hold it over the thief's reach.
        if (!TU::Asked("crouch", 90)) return false;
        came = WaitBeside();
        if (came == Came::Stop) return false;
        if (came == Came::Gone) continue;
        if (!TU::Asked("thief release", 90)) return false;
        const Took took = WaitTaken(false);
        if (took == Took::Stop) return false;
        if (took == Took::Gone) continue;
        return GuestBack();
    }
    TU::Invalid("the thief ended itself before it was judged, %d times", kTries);
    return false;
}

bool Slap() {
    if (!SetUp(false)) return false;
    FVector at{};
    int n = 0;
    if (!ByGuest(kBesideBodyCm, at) || !SendWatched("smack", n)) return false;
    uint32_t delivered = 0, hushed = 0;
    TU::OnGT([&] {
        delivered = PD::DeliveredCount();
        hushed = PD::HushedSounds();
    });
    if (!Bear(at, false)) return false;
    bool sent = false;
    // The graph's slap, its punch and the delivery are one call, so once the hit is sent the sound is decided.
    const auto judge = [&] {
        TU::OnGT([&] {
            if (!sent && PD::DeliveredCount() != delivered) {
                sent = true;
                if (PD::HushedSounds() == hushed) TU::Fail("the host heard the guest's slap");
            }
            if (!sent && Live(g_thief)) E::SetActorLocation(Live(g_thief), at);
        });
    };
    std::string text;
    if (TU::Await(n, 90, text, &Never, judge) != TU::Answer::Ok) return false;
    judge();
    if (TU::Over()) return false;
    if (sent) return true;
    TU::Invalid("the guest was hit and the host's count of sent hits did not move");
    return false;
}

// The rig ends the guest's game on this line; `keep` runs on the game thread until they are out.
template <class Keep>
bool GuestLeaves(Keep keep) {
    UE_LOGI("rows: the gun thief stands for the rejoin");
    if (TU::Poll("the guest to leave", 300, [&] {
            keep();
            return TU::Over() || !harness::session_runtime::Session().IsSlotWorldReady(1);
        }))
        return !TU::Over();
    TU::Invalid("the guest never left (the rig's --rejoin)");
    return false;
}

bool Rejoin() {
    if (!Carry()) return false;
    FVector stay{};
    bool read = false;
    TU::OnGT([&] { read = Live(g_thief) && E::TryGetActorLocation(Live(g_thief), stay); });
    const auto keep = [&] {
        if (Live(g_thief))
            E::SetActorLocation(Live(g_thief), stay);
        else
            TU::Invalid("the thief did not live to the rejoin");
    };
    if (read) TU::OnGT(keep);
    if (!read || TU::Over()) {
        TU::Invalid("the thief did not live to the rejoin");
        return false;
    }
    if (!GuestLeaves(keep)) return false;
    const Seen seen = Judged(g_at.gun, false, true);
    if (seen == Seen::Gone) TU::Invalid("the thief did not live to the rejoin");
    return seen == Seen::Ok && EndMade();
}

// A gun in the hand of a guest who stands and looks ahead: the thief does not reach it, and its end, which in a game
// alone destroys the gun wherever it is, leaves it to them. One gun on both sides, and again when the guest is back.
bool Keep() {
    if (!GuestBack() || !IntoTheirHand()) return false;
    FVector at{};
    void* after = nullptr;
    if (!ByGuest(kFarCm, at) || !Bear(at, true, &after)) return false;
    bool theirs = false;
    TU::OnGT([&] { theirs = after && HI::SlotOfHandActor(after) == 1; });
    if (!theirs) {
        TU::Invalid("the thief is after another gun than the one in the guest's hand");
        return false;
    }
    const Took took = WaitTaken(false, true);
    if (took == Took::Stop) return false;
    if (took == Took::Yes) {
        TU::Invalid("the thief had the gun on its hand, so its end was not judged");
        return false;
    }
    bool one = false;
    TU::OnGT([&] { one = OneInTheirHand(); });
    if (!one) {
        TU::Fail("the thief's end took the gun out of the guest's hand on the host");
        return false;
    }
    if (!TU::Asked("thief kept", 90) || !GuestLeaves([] {})) return false;
    if (!TU::Asked("thief kept", 900)) return false;
    if (TU::Poll("the gun in the rejoined guest's hand", 60, [] { return OneInTheirHand(); })) return true;
    TU::Invalid("the host never saw the one gun in the rejoined guest's hand");
    return false;
}

// No thief: the gun in the hand of a guest who stands, crouches and walks, and the host's copy of it.
bool Held() { return GuestBack() && IntoTheirHand() && HeldInPoses(); }

// ---- a host with no guest ----

// The gun in the host's own hand, the host crouched as the guest is above: the thief takes it as in a game alone, and
// its end leaves the hand empty.
bool Alone() {
    for (int i = 0; i < kTries; ++i) {
        if (!SetUp(true)) return false;
        TU::OnGT([] { RemoveAll(); });
        if (!TU::Poll("the world's gun to go", 60, [] { return NoneHere(); }) || !TakeGunInHand()) {
            TU::Invalid("the host's hand did not take the gun");
            return false;
        }
        if (SetCrouch(true) != "ok") {
            TU::Invalid("the host did not crouch");
            return false;
        }
        FVector at{};
        bool placed = false;
        TU::OnGT([&] { placed = SpotAround(g_at.host, kFarCm, Yaw(g_at.host, g_at.gun), at); });
        if (!placed) {
            TU::Invalid("no place beside the host for the thief");
            return false;
        }
        void* after = nullptr;
        if (!Bear(at, true, &after)) return false;
        bool theirs = false;
        TU::OnGT([&] { theirs = after && after == HandActor(); });
        if (!theirs) {
            TU::Invalid("the thief is after another gun than the one in the host's hand");
            return false;
        }
        const Took took = WaitTaken(false);
        if (took == Took::Stop) return false;
        if (took == Took::Gone) continue;
        bool called = false;
        TU::OnGT([&] { called = Live(g_thief) && GT::End(Live(g_thief)); });
        if (!called || !TU::Poll("the thief to go", 60, [] { return InstancesOf(kThiefCls).empty(); }) ||
            !ST::Frames(30)) {
            TU::Invalid("the thief's end could not be made");
            return false;
        }
        bool full = false, left = false;
        TU::OnGT([&] {
            full = HandActor() != nullptr;
            left = !InstancesOf(kGunCls).empty();
        });
        if (full)
            TU::Fail("the host's hand still holds after the thief's end");
        else if (left)
            TU::Fail("the gun outlived the thief's end");
        return !full && !left;
    }
    TU::Invalid("the thief ended itself before it was judged, %d times", kTries);
    return false;
}

// ---- the step ----

std::string LastPart() { return coop::config::ResolveEnum(::coop::config_registry::rows::rows_drill_gunthief); }

// The step's stage: the event's own 300 s roll off on the host while it runs. Whatever ends the step, the guns and the
// thieves go, and the roll and the clock are put back.
struct Stage {
    bool alone = false;
    ue_wrap::CachedObjRef event;
    bool rolled = false;
    bool clocked = false;  // the clock below was read, so it goes back
    int hour = 0, minute = 0, day = 0;  // as the game shows them

    bool KeepClock() {
        TU::OnGT([&] {
            float sun = 0.f;
            clocked = coop::dev::set_clock::ReadCurrent(hour, minute, day, sun);
        });
        if (!clocked) TU::Invalid("the clock could not be read");
        return clocked;
    }

    bool Quiet() {
        bool off = false;
        TU::OnGT([&] {
            const std::vector<void*> events = InstancesOf(kThiefEventCls);
            if (events.empty()) return;
            event.Set(events[0]);
            rolled = E::IsActorTickEnabled(events[0]);
            off = E::SetActorTickEnabled(events[0], false);
        });
        if (!off) TU::Invalid("the event's own roll could not be turned off");
        return off;
    }

    ~Stage() {
        if (alone)
            EmptyHand();
        else
            TU::Send("thief empty");
        TU::OnGT([this] {
            RemoveAll();
            if (rolled && event.Get()) E::SetActorTickEnabled(event.Get(), true);
            if (clocked) coop::dev::set_clock::SetClock(day, hour, minute);
        });
    }
};

// Day 24 at 20:00 on both clocks: the event rolls only on such a night. The set speaks the game's shown day, one more.
bool SetNight(bool alone) {
    TU::OnGT([] { coop::dev::set_clock::SetClock(25, 20, 0); });
    if (!TU::Poll("the host's clock at night", 60, [] {
            int32_t hour = 0, minute = 0, day = 0;
            return ue_wrap::daynightcycle::ReadTimeZ(hour, minute, day) && day >= 24 && hour >= 18;
        })) {
        TU::Invalid("the host's clock never read 20:00 of day 24");
        return false;
    }
    return alone || TU::Asked("thief clock", 150);
}

}  // namespace

bool GunThiefAlone() { return LastPart() == "alone"; }

bool GunThiefHost() {
    const std::string last = LastPart();
    const bool alone = last == "alone";
    bool laid = false;
    TU::OnGT([&] { laid = LayOut(alone); });
    if (!laid) {
        TU::Invalid("no places 15 m apart for the gun and the players");
        return false;
    }
    Stage stage;
    stage.alone = alone;
    if (!stage.Quiet()) return false;
    if (!alone && !GuestBack()) return false;
    if (!stage.KeepClock() || !SetNight(alone)) return false;
    if (alone) return Alone() && !TU::Over();
    if (last == "keep") return Keep() && !TU::Over();
    if (last == "held") return Held() && !TU::Over();

    bool (*const parts[])() = {&Own, &Take, &Hand, &Follow, &Slap, &Rejoin};
    const char* const names[] = {"own", "take", "hand", "follow", "slap", "all"};
    for (size_t i = 0; i < std::size(parts); ++i) {
        if (!parts[i]() || TU::Over()) {
            UE_LOGW("rows: gunthief part %hs stopped", names[i]);
            return false;
        }
        UE_LOGI("rows: gunthief part %hs passed", names[i]);
        if (last == names[i]) break;
    }
    return true;
}

}  // namespace coop::dev::rows_drill::detail
