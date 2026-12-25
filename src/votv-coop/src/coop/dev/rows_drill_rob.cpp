// coop/dev/rows_drill_rob.cpp -- the follower step of the creature rows' drill: the host's parts, each with a fresh
// following Ariral. One punch on a guest with empty hands; no punch while they lie; the thing a guest holds, taken,
// carried, thrown and at rest; the meow over a kerfur it makes off with; a guest's food, eaten; and what a player who
// joins again has, the host's own slapper not among it. The host moves the follower, never a player, and alone says the
// verdict: each PASS is decided by an event, a time bound only says INVALID. The guest's turns are
// rows_drill_follow.cpp's. See coop/dev/rows_drill.h.

#include "rows_drill_internal.h"  // what the halves share (src-local)

#include "drill_creature_stage.h"  // the stage of the creature drills (src-local)

#include "coop/cheats/item_spawn.h"
#include "coop/creatures/follower_host.h"
#include "coop/creatures/npc_world_enum.h"
#include "coop/dev/spawn_npc.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/player_damage.h"
#include "coop/props/prop_drive_host.h"
#include "coop/props/prop_key_index.h"
#include "harness/session_runtime.h"

#include "ue_wrap/actors/arir_follower.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"

#include <iterator>
#include <string>
#include <vector>

UE_FACT_FN(kRowSpawnSoundOn, "rows_drill", L"GameplayStatics", L"SpawnSoundAttached", Declared);

namespace coop::dev::rows_drill::detail {
namespace {

namespace H  = ue_wrap::ufunction_hook;
namespace sg = ue_wrap::script_gate;
namespace IS = coop::cheats::item_spawn;
namespace ST = coop::dev::drill_stage;
namespace PD = coop::player_damage;
namespace AF = ue_wrap::arir_follower;
namespace FI = ue_wrap::field_io;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace EL = coop::element;
using ue_wrap::FVector;

constexpr wchar_t kFollowerPath[] = L"/Game/objects/npc/npc_arirFollower.npc_arirFollower_C";
constexpr wchar_t kSlapperPath[] = L"/Game/objects/arirSlapper.arirSlapper_C";
constexpr float kBesideCm = 70.f;  // inside the reach of the follower's own look for a player
constexpr float kAwayCm = 600.f;   // where the taken thing is carried, far from where it was dropped
constexpr float kApartCm = 1500.f;

Body g_f;  // the follower of the part running

bool Never() { return false; }

// Both players on their feet and healed, the guest by its own turn.
bool Stand(int seconds) {
    if (!OnFeet()) {
        TU::Invalid("the host's player never stood up");
        return false;
    }
    const std::string fault = GroundFault();
    if (!fault.empty()) {
        TU::Invalid("the host's player: %s", fault.c_str());
        return false;
    }
    TU::OnGT([] { TU::Heal(); });
    return TU::Asked("follow stand", seconds);
}

// The guest takes `what` into the hand, and the host has heard of it: `item` is the name it then holds, empty for none.
bool GuestHolds(const char* what, const wchar_t* item) {
    if (!TU::Asked(TU::Text("follow take %hs", what), 90)) return false;
    if (TU::Poll("the host to hear of the guest's hand", 60, [item] { return coop::hand_item::HeldItem(1) == item; }))
        return true;
    TU::Invalid("the host never heard of the guest's hand: %hs", what);
    return false;
}

// The old follower removed and a new one stood 15 m from the actor `of` answers.
bool Fresh(void* (*of)()) {
    Remove(g_f);
    g_f = Body{};
    return Raise(kFollower, kFollowerPath, g_f, of);
}

// The thing the follower carries, or null. Game thread.
void* HeldBy(const Body& b) {
    void* const follower = Live(b);
    void* held = nullptr;
    if (!follower || !AF::ReadThrowingProp(follower, held)) return nullptr;
    return held && R::IsLive(held) ? held : nullptr;
}

// The follower's one punch spent or given back, as the graph writes it.
bool Slapped(bool spent) {
    bool wrote = false;
    TU::OnGT([&] { wrote = Live(g_f) && FI::WriteBoolProperty(Live(g_f), L"slapped", spent); });
    if (!wrote) TU::Invalid("the follower's `slapped` could not be written");
    return wrote;
}

// ---- 1: one punch on a guest whose hand is empty ----

bool Punch() {
    if (!Stand(90) || !GuestHolds("none", L"") || !Fresh(&ST::Puppet) || !Slapped(true)) return false;
    // The copy's turn comes first, with the host's follower held from punching: a copy that kept its brain is then the
    // only one that can hit, so it does not race the host's punch.
    std::string text;
    const auto beside = [] {
        TU::OnGT([] {
            Bring(g_f, kBesideCm);
            Trace(true, "punch", g_f);
        });
    };
    if (TU::Await(TU::Send("follow copy"), 90, text, &Never, beside) != TU::Answer::Ok) return false;
    int n = 0;
    if (!SendWatched("follow punch", n)) return false;
    uint32_t delivered = 0, hushed = 0;
    bool marked = false;
    TU::OnGT([&] {
        delivered = PD::DeliveredCount();
        hushed = PD::HushedSounds();
    });
    if (!Slapped(false)) return false;
    // The graph's punch, its slap and the delivery are one call, so once it marks itself all three are decided.
    const auto judge = [&] {
        TU::OnGT([&] {
            bool slapped = false;
            void* const follower = Live(g_f);
            if (follower && AF::ReadSlapped(follower, slapped) && slapped) {
                marked = true;
                if (PD::DeliveredCount() == delivered)
                    TU::Fail("no punch reached the guest");
                else if (PD::HushedSounds() != hushed + 1)
                    TU::Fail("the slap was heard on the host");
            }
            if (PD::DeliveredCount() == delivered) Bring(g_f, kBesideCm);
            Trace(true, "punch", g_f);
        });
    };
    if (TU::Await(n, 90, text, &Never, judge) != TU::Answer::Ok) return false;
    judge();
    if (TU::Over()) return false;
    if (marked) return true;
    TU::Invalid("the host's follower was not read as `slapped` after its punch");
    return false;
}

// ---- 2: the punch laid the guest down ----

bool Lying() {
    Remove(g_f);
    g_f = Body{};
    int n = 0;
    uint32_t met = 0, now = 0;
    TU::OnGT([&] { met = coop::follower_host::LyingPasses(); });
    if (!SendWatched("follow lying", n) || !Raise(kFollower, kFollowerPath, g_f, &ST::Puppet)) return false;
    std::string text;
    const TU::Answer answer = TU::Await(n, 120, text, &Never, [] {
        TU::OnGT([] {
            Bring(g_f, kBesideCm);
            Trace(true, "lying", g_f);
        });
    });
    if (answer != TU::Answer::Ok) return false;
    TU::OnGT([&] { now = coop::follower_host::LyingPasses(); });
    UE_LOGI("rows: the follower met the guest lying down in %u of its passes", now - met);
    if (now != met) return true;
    TU::Invalid("the guest stood up before the second follower met them");
    return false;
}

// ---- 3: the thing a guest holds ----

// A place well out of the follower's reach of the guest, to hold it at once it has taken the thing: with nothing in
// their hand any more they are punched by a follower left beside them.
bool AwaySpot(FVector& spot) {
    bool placed = false;
    TU::OnGT([&] { placed = ST::PlaceAhead(ST::Puppet(), kAwayCm, spot, 90.f); });
    if (!placed) TU::Invalid("no place to take the follower to");
    return placed;
}

// The follower throws when its own graph says so, now and then within a second of the taking. A carry shorter than this is
// over before the guest's copies can be seen beside each other three reads in a row: it judges nothing and is staged again.
constexpr uint64_t kCarrySeenMs = 1500;
constexpr int      kCarryTries = 3;
bool g_shortCarry = false;

// The command `verb` with `spot`, watched by the guest: `take` runs, on the game thread, until the follower holds the
// brick, and from then on it is held at `spot`, so that the guest's copy of the brick is beside its follower only if it
// goes where the host's goes. Then the follower's own throw.
template <class Take>
bool CarriedAway(const char* verb, const FVector& spot, ue_wrap::CachedObjRef& brick, Take take) {
    int n = 0;
    if (!SendWatched(TU::Text("follow %hs %.0f %.0f %.0f", verb, spot.X, spot.Y, spot.Z), n)) return false;
    bool taken = false, inHand = false;
    uint64_t takenAt = 0, thrownAt = 0;
    const auto carry = [&] {
        TU::OnGT([&] {
            if (!taken) {
                take();
                void* const held = HeldBy(g_f);
                if (IsThing(held, kThingCls, kThingItem)) {
                    taken = true;
                    takenAt = ::GetTickCount64();
                    brick.Set(held);
                }
            }
            if (taken && Live(g_f)) E::SetActorLocation(Live(g_f), spot);
            Trace(true, verb, g_f);
        });
    };
    // Thrown: the thing has left the hand it was in, or is the follower's no longer. What the guest's copy does from
    // here on is the throw's, not the carry's.
    const auto letGo = [&] {
        bool gone = false;
        TU::OnGT([&] {
            if (!taken) return;
            void* parent = nullptr;
            void* const prop = brick.Get();
            const bool attached = prop && E::GetAttachParentActor(prop, parent) && parent && parent == Live(g_f);
            gone = HeldBy(g_f) != brick.Raw() || (inHand && !attached);
            inHand = inHand || attached;
            if (gone && thrownAt == 0) thrownAt = ::GetTickCount64();
        });
        return gone;
    };
    std::string text;
    const TU::Answer answer = TU::Await(n, 120, text, letGo, carry);
    if (answer == TU::Answer::Gone) {
        g_shortCarry = thrownAt - takenAt < kCarrySeenMs;
        UE_LOGI("rows: the follower threw the thing %llu ms after it took it, before the guest had seen it carried",
                static_cast<unsigned long long>(thrownAt - takenAt));
        if (!g_shortCarry) TU::Fail("the carried thing did not move on the guest");
    }
    if (answer != TU::Answer::Ok) return false;
    if (!taken) {
        TU::Invalid("the host never saw its follower take the brick");
        return false;
    }
    if (TU::Poll("the follower to let go of the thing", 60, [&] {
            if (Live(g_f)) E::SetActorLocation(Live(g_f), spot);
            return HeldBy(g_f) != brick.Raw();
        }))
        return true;
    TU::Invalid("the follower never let go of the thing");
    return false;
}

// The thrown brick at rest on the host, no drive on it, and where the guest's copy lies.
bool AtRest(const ue_wrap::CachedObjRef& brick) {
    Remove(g_f);  // it follows the host, whom it would punch
    FVector at{};
    if (!TU::Poll("the thrown thing to come to rest", 120, [&] {
            void* const prop = brick.Get();
            return prop && !coop::prop_drive_host::IsDriven(prop) && E::TryGetActorLocation(prop, at);
        })) {
        TU::Invalid("the thrown thing never came to rest on the host");
        return false;
    }
    return TU::Asked(TU::Text("follow rest %.1f %.1f %.1f", at.X, at.Y, at.Z), 90);
}

ue_wrap::CachedObjRef g_brick;
void* Brick() { return g_brick.Get(); }

// A brick the guest lets go of still streams its fall when the follower takes it, and goes on doing so in the hand. One
// that lies at rest is streamed by nothing but the carry, so the second take, off the ground, is what judges that.
bool RobOnce() {
    Remove(g_f);
    g_f = Body{};
    g_brick = {};
    FVector spot{};
    if (!Stand(90) || !GuestHolds("thing", kThingItem) || !Fresh(&ST::Puppet) || !AwaySpot(spot)) return false;
    if (!CarriedAway("rob", spot, g_brick, [] { Bring(g_f, kBesideCm); }) || !AtRest(g_brick)) return false;
    // Its punch spent, it leaves the players alone.
    if (!Fresh(&Brick) || !Slapped(true)) return false;
    bool placed = false;
    TU::OnGT([&] { placed = ST::PlaceAhead(Brick(), kAwayCm, spot, 90.f); });
    if (!placed) {
        TU::Invalid("no place to take the follower to from where the brick lies");
        return false;
    }
    return CarriedAway("lift", spot, g_brick, [] {
               bool taken = false;
               if (Live(g_f) && Brick() && AF::Pickup(Live(g_f), Brick(), taken) && taken) AF::PickupAnim(Live(g_f));
           }) &&
           AtRest(g_brick);
}

bool Rob() {
    for (int i = 0; i < kCarryTries; ++i) {
        g_shortCarry = false;
        if (RobOnce()) return true;
        if (!g_shortCarry || TU::Over()) return false;
    }
    TU::Invalid("the follower threw the thing too soon to be judged, %d times", kCarryTries);
    return false;
}

// ---- 4: the meow over a stolen kerfur ----

constexpr char     kKerfurRow[] = "kerfus";  // the game's list_props row of p_kerfus_C, the plain kerfur
constexpr float    kKerfurBesideCm = 150.f;
constexpr uint32_t kHostMeows = 8;     // the guest answers at three: at the host's eighth its silence is judged
constexpr int      kMeowSeconds = 60;  // with no meow of the host's own by then, nothing was measured

uint32_t g_hostMeows = 0;  // the follower's meows since the guest watches. Game thread
int32_t  g_hostMeowSound = -1;

sg::Verdict OnHostMeow(void* /*context*/, void* sourceObject, const uint8_t* parms) {
    if (sourceObject && sourceObject == Live(g_f) && IsMeow(H::ReadParam<void*>(parms, g_hostMeowSound, nullptr)))
        ++g_hostMeows;
    return sg::Verdict::Run;
}

// A plain kerfur stood beside the follower by the gamemode's own spawn verb, and the key both sides know it by.
bool StandKerfur(Body& out, std::wstring& key) {
    bool stood = false;
    TU::OnGT([&] {
        FVector at{};
        std::vector<void*> made;
        stood = ST::PlaceAhead(Live(g_f), kKerfurBesideCm, at, 90.f) &&
                IS::SpawnAt(kKerfurRow, at, 0.f, made) == IS::Result::Ok && !made.empty();
        if (stood) out.ref.Set(made.front());
    });
    if (stood && TU::Poll("the kerfur to have its key", 30, [&] {
            void* const thing = Live(out);
            key = thing ? ue_wrap::prop::GetKeyString(thing) : std::wstring();
            return !key.empty() && key != L"None";
        }))
        return true;
    TU::Invalid("no plain kerfur with a key could be stood beside the follower");
    return false;
}

// The follower takes the kerfur as `lift` has it take the brick, and is held at `spot`. The guest's three meows are its
// answer; its silence is judged at the host's eighth. A bound only says INVALID.
bool MeowHeard(const std::wstring& key, const FVector& spot, const Body& kerfur) {
    int n = 0;
    if (!SendWatched(TU::Text("follow meow %ls", key.c_str()), n)) return false;
    TU::OnGT([] { g_hostMeows = 0; });
    const uint64_t bound = ::GetTickCount64() + static_cast<uint64_t>(kMeowSeconds) * 1000;
    bool taken = false, silent = false;
    const auto carry = [&] {
        TU::OnGT([&] {
            void* const follower = Live(g_f);
            void* const thing = Live(kerfur);
            if (!taken && follower && thing) {
                bool took = false;
                if (HeldBy(g_f) != thing && AF::Pickup(follower, thing, took) && took) AF::PickupAnim(follower);
                taken = HeldBy(g_f) == thing;
            }
            if (taken && follower) E::SetActorLocation(follower, spot);
            Trace(true, "meow", g_f);
            silent = g_hostMeows >= kHostMeows;
            if (g_hostMeows == 0 && ::GetTickCount64() > bound)
                TU::Invalid("the host's follower never meowed, %hs the kerfur", taken ? "with" : "without");
        });
        if (silent && !TU::Over()) {
            TU::Fail("the guest heard no meow over its kerfur");
            TU::Abort(n);
        }
    };
    std::string text;
    return TU::Await(n, kMeowSeconds * 2, text, &Never, carry) == TU::Answer::Ok;
}

bool Meow() {
    Remove(g_f);
    g_f = Body{};
    FVector spot{};
    Body kerfur;
    std::wstring key;
    if (!Stand(90) || !GuestHolds("none", L"") || !Fresh(&ST::Puppet) || !Slapped(true) || !AwaySpot(spot) ||
        !StandKerfur(kerfur, key))
        return false;
    void* hook = nullptr;
    TU::OnGT([&] {
        hook = WatchCalls(kRowSpawnSoundOn, &OnHostMeow);
        if (hook) g_hostMeowSound = R::FindParamOffset(hook, L"Sound");
    });
    if (!hook) TU::Invalid("the host's watch on the meow is not in");
    const bool heard = hook && MeowHeard(key, spot, kerfur);
    if (hook) TU::OnGT([hook] { H::SetArmed(hook, &OnHostMeow, false); });
    Remove(g_f);  // it meows until it ends
    Remove(kerfur);
    return heard;
}

// ---- 5: a guest's food ----

bool Feed() {
    FVector spot{};
    if (!Stand(90) || !GuestHolds("food", kFoodItem) || !Fresh(&ST::Puppet) || !AwaySpot(spot)) return false;
    int32_t before = 0, after = 0;
    bool read = false;
    TU::OnGT([&] { read = ReadInt(Live(g_f), L"fed", before); });
    if (!read) {
        TU::Invalid("the follower's `fed` did not read");
        return false;
    }
    int n = 0;
    if (!SendWatched("follow feed", n)) return false;
    std::wstring key;
    bool taken = false;
    // `pickup` counts the food before it answers, so `fed` is read with the first sight of the food in the hand.
    const auto feed = [&] {
        TU::OnGT([&] {
            if (!taken) {
                Bring(g_f, kBesideCm);
                void* const held = HeldBy(g_f);
                if (IsThing(held, kFoodCls, kFoodItem) && ReadInt(Live(g_f), L"fed", after)) {
                    taken = true;
                    key = ue_wrap::prop::GetKeyString(held);
                    // A burger is one meal: `pickup` takes 1 off `fed` for it (a shrimp takes 4).
                    if (after != before - 1)
                        TU::Fail("the food was not counted once (`fed` %d, was %d)", after, before);
                }
            }
            if (taken && Live(g_f)) E::SetActorLocation(Live(g_f), spot);
            Trace(true, "feed", g_f);
        });
    };
    std::string text;
    if (TU::Await(n, 120, text, &Never, feed) != TU::Answer::Ok) return false;
    if (!taken || key.empty()) {
        TU::Invalid("the host never saw its follower hold the food");
        return false;
    }
    Remove(g_f);  // it follows the host, whom it would punch
    if (TU::Poll("the food to be gone on the host", 60, [&] {
            void* left = nullptr;
            return coop::prop_key_index::Resolve(key, &left) == coop::prop_key_index::Read::Miss;
        }))
        return true;
    TU::Invalid("the food was not gone on the host");
    return false;
}

// ---- 6: a player who joins again ----

// The host's own slapper, born as the treehouse bears each player's: no element, so it is this machine's alone.
bool OwnSlapper(Body& out) {
    bool ok = false;
    TU::OnGT([&] {
        const std::vector<void*> houses = InstancesOf(L"treehouse_C");
        FVector at{};
        if (houses.empty() || !ST::PlaceAhead(Me(), kApartCm, at, 90.f)) return;
        ue_wrap::asset_load::LoadObjectByPath(kSlapperPath);
        void* const actor = coop::dev::spawn_npc::SpawnAt(kSlapper, at, nullptr, houses.front());
        if (!actor) return;
        coop::npc_world_enum::DrainPendingExSpawns();
        out.ref.Set(actor);
        ok = EL::Registry::Get().EidForActor(actor) == EL::kInvalidId;
    });
    if (!ok) TU::Invalid("the host's own slapper could not be stood without an element");
    return ok;
}

// The host's own slapper beside the guest, who sees none of it: its rob pass is skipped for them, and its one punch is not
// spent.
bool OwnPassesBy(const Body& slapper) {
    uint32_t met = 0;
    TU::OnGT([&] { met = coop::follower_host::OwnPasses(); });
    const bool passed = TU::Poll("the host's own slapper to pass the guest by", 60, [&] {
        bool slapped = false;
        void* const actor = Live(slapper);
        if (!actor || !AF::ReadSlapped(actor, slapped)) return false;
        if (slapped) TU::Fail("the host's own slapper punched the guest");
        if (slapped || coop::follower_host::OwnPasses() != met) return true;
        Bring(slapper, kBesideCm);
        return false;
    });
    if (!passed) TU::Invalid("the host's own slapper never met the guest");
    return passed && !TU::Over();
}

bool Join() {
    Remove(g_f);
    g_f = Body{};
    Body slapper;
    if (!Stand(90) || !Fresh(&Me) || !OwnSlapper(slapper)) return false;
    FVector mine{}, its{};
    bool read = false;
    TU::OnGT([&] {
        read = Live(g_f) && Live(slapper) && E::TryGetActorLocation(Live(g_f), mine) &&
               E::TryGetActorLocation(Live(slapper), its);
    });
    if (!read) {
        TU::Invalid("the places of the host's two did not read");
        return false;
    }
    // Both must live until the guest has judged: with either gone the join measures nothing.
    const auto keep = [&] {
        if (!Live(g_f) || !Live(slapper)) {
            TU::Invalid("the host's follower or slapper did not live to the rejoin");
            return;
        }
        E::SetActorLocation(Live(g_f), mine);
        E::SetActorLocation(Live(slapper), its);
        Trace(true, "join", g_f);
    };
    TU::OnGT(keep);
    UE_LOGI("rows: the follower stands for the rejoin");
    if (!TU::Poll("the guest to leave", 300, [&] {
            keep();
            return TU::Over() || !harness::session_runtime::Session().IsSlotWorldReady(1);
        })) {
        TU::Invalid("the guest never left (the rig's --rejoin)");
        return false;
    }
    std::string text;  // the new life takes the turn once its join is done
    const bool ok = TU::Await(TU::Send("follow joined"), 900, text, &Never, [&] { TU::OnGT(keep); }) == TU::Answer::Ok &&
                    OwnPassesBy(slapper);
    Remove(slapper);
    Remove(g_f);
    return ok;
}

}  // namespace

bool FollowHost() {
    bool (*const parts[])() = {&Punch, &Lying, &Rob, &Meow, &Feed, &Join};
    const char* const names[] = {"punch", "lying", "rob", "meow", "feed", "join"};
    for (size_t i = 0; i < std::size(parts); ++i) {
        if (!parts[i]() || TU::Over()) {
            TU::OnGT([&] { Show(true, names[i], g_f); });
            UE_LOGW("rows: follow part %hs stopped", names[i]);
            return false;
        }
        UE_LOGI("rows: follow part %hs passed", names[i]);
    }
    return true;
}

}  // namespace coop::dev::rows_drill::detail
