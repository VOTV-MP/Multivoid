// coop/dev/guest_acts_drill_hole.cpp -- the guest's acts drill's hole step (see coop/dev/guest_acts_drill.h): the guest plants a
// mushroom seed in a hole the host dug beside a mound the guest walked to, then the host plants one in a second hole. The guest's
// use is the hole's own verb on the item in its hand, as mainPlayer calls it on what it looks at.

#include "guest_acts_drill_detail.h"  // co-located private header (src tree, not include/)

#include "coop/dev/bury_drill_use.h"
#include "coop/dev/bury_mound_walk.h"
#include "coop/dev/drill_hand.h"
#include "coop/net/session.h"
#include "coop/player/hand_carry.h"
#include "coop/player/hand_item.h"
#include "coop/world/bury/bury_hole_client.h"

#include "ue_wrap/actors/growing_plant.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/dirthole_use.h"

#include <string>
#include <vector>

namespace coop::dev::guest_acts_drill::detail::hole {
namespace {

namespace BHC = coop::bury_hole_client;
namespace BDU = coop::dev::bury_drill_use;
namespace DU  = ue_wrap::dirthole_use;
namespace E   = ue_wrap::engine;
namespace GP  = ue_wrap::growing_plant;
namespace HC  = coop::hand_carry;
namespace MW  = coop::dev::bury_mound_walk;
namespace R   = ue_wrap::reflection;

constexpr const wchar_t* kHoleCls = L"dirthole_C";
constexpr const wchar_t* kSeedRow = L"seedpf_b";      // a mushroom seed: a list_props row, and a list_farmPlants row
constexpr const wchar_t* kSeedCls = L"prop_seed_C";
constexpr float kBesideCm = 300.f;                   // the host's hole stands this near the guest's mound

// The class the seed's row plants, by name; empty while the table is not readable or lacks the row.
std::wstring PlantCls() {
    if (!GP::FarmRowsReadable() || !GP::IsFarmRow(kSeedRow)) return {};
    void* const cls = GP::FarmRowPlantClass(kSeedRow);
    return cls ? R::ToString(R::NameOf(cls)) : std::wstring();
}

bool TakeSeed() { return coop::dev::drill_hand::TakeIntoHandNow(kSeedRow, kSeedCls); }

// ---- the host ----
enum class H : int { Start, Stood, Used, Rest, Read, Second, Take, Planted, Read2 };
std::wstring g_plant;
uint32_t g_plants0 = 0;
BDU::Stand g_stand{};
std::vector<void*> g_holesBefore;   // compared by address only, within this step

// ---- the guest ----
enum class G : uint8_t { Idle, Walk, Hand, FindHole, ReadPlant };
G g_g = G::Idle;
uint64_t g_gMs = 0;
MW::MoundWalk g_mounds;
std::wstring g_gPlant;
uint32_t g_gPlants0 = 0, g_gExpect = 0;
bool g_taken = false;

void Go(G g) {
    g_g = g;
    g_gMs = Now();
}

void* HoleBeside(const ue_wrap::FVector& mound) {
    void* all[64];
    const int n = Instances(kHoleCls, all, 64);
    for (int i = 0; i < n; ++i) {
        ue_wrap::FVector at{};
        if (BHC::IdOfCopy(all[i]) != 0 && E::TryGetActorLocation(all[i], at) && Dist(at, mound) <= kBesideCm) return all[i];
    }
    return nullptr;
}

// HOST: the hole that was not there before the second dig, or null.
void* NewHole() {
    void* all[64];
    const int n = Instances(kHoleCls, all, 64);
    for (int i = 0; i < n; ++i) {
        bool old = false;
        for (void* was : g_holesBefore) old = old || was == all[i];
        if (!old) return all[i];
    }
    return nullptr;
}

}  // namespace

bool Host(coop::net::Session& s, const Heard* heard) {
    switch (static_cast<H>(Step())) {
    case H::Start:
        Phase("hole");
        g_plant = PlantCls();
        if (g_plant.empty()) {
            if (In() > kGuestBoundMs) Miss(s, "the host's list_farmPlants gives the seed's row no plant");
            return false;
        }
        g_plants0 = CountOf(g_plant.c_str());
        Send(s, Word::Plant);
        Next(static_cast<int>(H::Stood));
        return false;
    case H::Stood:
        if (!heard || heard->word != Word::Stood) return false;
        if (!BDU::ReadStand(g_stand) || !BDU::StageNear(g_stand)) {
            Miss(s, "the host could not dig beside the guest's mound");
            return false;
        }
        Send(s, Word::Use);
        Next(static_cast<int>(H::Used));
        return false;
    case H::Used:
        if (heard && heard->word == Word::Used) Next(static_cast<int>(H::Rest));
        return false;
    case H::Rest: {
        if (In() < kRestMs * 2) return false;
        const uint32_t made = CountOf(g_plant.c_str()) - g_plants0;
        UE_LOGI("%s hole: %u plant(s) more in the host's world after the guest's use", kTag, made);
        if (made != 1) { Fail(s, "the host's world does not hold one plant for the guest's use"); return false; }
        Send(s, Word::ReadPlant, made);
        Next(static_cast<int>(H::Read));
        return false;
    }
    case H::Read:
        if (heard && heard->word == Word::PlantRead) Next(static_cast<int>(H::Second));
        return false;
    case H::Second: {
        void* all[64];
        const int n = Instances(kHoleCls, all, 64);
        g_holesBefore.assign(all, all + n);
        if (!BDU::StageFar(g_stand) || !TakeSeed()) {
            Miss(s, "the host could not dig a second hole or take a seed");
            return false;
        }
        Next(static_cast<int>(H::Take));
        return false;
    }
    case H::Take: {
        if (In() < kRestMs) return false;
        void* const hole = NewHole();
        void* const held = HC::LocalHeld();
        if (!hole || !held || !DU::PlayerUsedOn(hole, Me(), held)) {
            Miss(s, "the host's use of its second hole did not run");
            return false;
        }
        Next(static_cast<int>(H::Planted));
        return false;
    }
    case H::Planted: {
        if (In() < kRestMs) return false;
        const uint32_t made = CountOf(g_plant.c_str()) - g_plants0;
        UE_LOGI("%s hole: %u plant(s) more in the host's world after the host's own use", kTag, made);
        if (made != 2) { Fail(s, "the host's world does not hold two plants more"); return false; }
        Send(s, Word::ReadPlant, made);
        Next(static_cast<int>(H::Read2));
        return false;
    }
    case H::Read2:
        return heard && heard->word == Word::PlantRead;
    }
    return false;
}

void GuestWord(coop::net::Session& s, Word w, uint32_t value) {
    switch (w) {
    case Word::Plant: {
        g_gPlant = PlantCls();
        if (g_gPlant.empty()) return GuestMiss(s, Why::NoSeed);
        g_gPlants0 = CountOf(g_gPlant.c_str());
        g_mounds.Reset();
        if (g_mounds.Begin(Me(), nullptr, "guest-acts") != MW::Start::Walking) return GuestMiss(s, Why::NoMound);
        g_taken = false;
        return Go(G::Walk);
    }
    case Word::Use:
        return Go(G::FindHole);
    case Word::ReadPlant:
        g_gExpect = value;
        return Go(G::ReadPlant);
    default:
        return;
    }
}

void GuestTick(coop::net::Session& s) {
    switch (g_g) {
    case G::Idle:
        return;
    case G::Walk: {
        const MW::State state = g_mounds.Tick();
        if (state == MW::State::Walking || state == MW::State::Moved) return;
        if (state == MW::State::Exhausted) { GuestMiss(s, Why::NoMound); return Go(G::Idle); }
        return Go(G::Hand);
    }
    case G::Hand: {
        if (!g_taken) {
            g_taken = true;
            if (!TakeSeed()) { GuestMiss(s, Why::NoSeed); return Go(G::Idle); }
            return;
        }
        // The host judges the use against what the hand lane shows, so the hold is announced ahead of it.
        ue_wrap::FVector at{};
        if (HC::LocalHeld() && coop::hand_item::OwnAnnounced(kSeedCls) && E::TryGetActorLocation(Me(), at)) {
            BDU::MarkStand({g_mounds.At(), at});
            Send(s, Word::Stood);
            return Go(G::Idle);
        }
        if (Now() - g_gMs > kGuestBoundMs) { GuestMiss(s, Why::NoSeed); return Go(G::Idle); }
        return;
    }
    case G::FindHole: {
        void* const hole = HoleBeside(g_mounds.At());
        if (!hole) {
            if (Now() - g_gMs > kGuestBoundMs) { GuestMiss(s, Why::NoHole); return Go(G::Idle); }
            return;
        }
        void* const held = HC::LocalHeld();
        if (!held || !DU::PlayerUsedOn(hole, Me(), held)) { GuestMiss(s, Why::NoUse); return Go(G::Idle); }
        Send(s, Word::Used);
        return Go(G::Idle);
    }
    case G::ReadPlant: {
        // The host's answer to the use was sent ahead of this read: a seed still in the hand a rest later was not taken.
        if (Now() - g_gMs < kRestMs) return;
        if (g_gExpect == 1 && HC::LocalHeld()) { GuestFail(s, Why::HandFull); return Go(G::Idle); }
        const uint32_t made = CountOf(g_gPlant.c_str()) - g_gPlants0;
        if (made > g_gExpect) { GuestFail(s, Why::TwoPlants); return Go(G::Idle); }
        if (made == g_gExpect) {
            Send(s, Word::PlantRead, made);
            return Go(G::Idle);
        }
        if (Now() - g_gMs > kGuestBoundMs) {
            UE_LOGW("%s the guest reads %u of the host's %u plant(s)", kTag, made, g_gExpect);
            GuestMiss(s, Why::NeverRead);
            return Go(G::Idle);
        }
        return;
    }
    }
}

void Reset() {
    g_mounds.Reset();
    g_holesBefore.clear();
    g_plant.clear();
    g_gPlant.clear();
    g_g = G::Idle;
    g_plants0 = g_gPlants0 = g_gExpect = 0;
    g_taken = false;
}

}  // namespace coop::dev::guest_acts_drill::detail::hole
