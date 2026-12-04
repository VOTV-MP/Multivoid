// coop/dev/prop_act_verb_drill_host.cpp -- the host's steps of the chest and hive drill: the props it spawns and seeds, the words it
// sends, and the verdicts it decides at its own events (a verb it ran, a commit it took, an ask it answered). See
// coop/dev/prop_act_verb_drill.h.

#include "prop_act_verb_drill_detail.h"

#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_act_host.h"
#include "coop/props/prop_act_state.h"
#include "coop/props/prop_hold.h"

#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/economy.h"

#include <cmath>

namespace coop::dev::prop_act_verb_drill::detail {

namespace RV  = coop::rig_verdict;
namespace PAH = coop::prop_act_host;
namespace PAS = coop::prop_act_state;
namespace E   = ue_wrap::engine;
using coop::net::PropActReason;

namespace {

constexpr const wchar_t* kChestPath = L"/Game/objects/prop_treasureChest.prop_treasureChest_C";
constexpr const wchar_t* kHivePath = L"/Game/objects/prop_beebox.prop_beebox_C";
constexpr float kAheadCm = 150.f, kApartCm = 120.f;

enum class St : uint8_t { WaitPeers, Spawn, WaitEids, Run };
St g_st = St::WaitPeers;
uint64_t g_at = 0;
ue_wrap::CachedObjRef g_chest, g_hive;
coop::net::Session* g_s = nullptr;
int g_lives = 0;               // the first client's worlds made ready this session (the join arm)
bool g_slotReady = false;
int g_phase = 0;               // the arm's own step
int32_t g_pointsBefore = 0;
uint32_t g_commitBase = 0, g_grantedBase = 0, g_heldBase = 0, g_reachBase = 0, g_depthBase = 0, g_answeredBase = 0;

void Go(St s) {
    g_st = s;
    g_at = Now();
}

bool Late(const char* why) {
    if (Now() - g_at <= kBoundMs) return false;
    Finish(RV::Outcome::Invalid, "%s", why);
    return true;
}

uint32_t StateWord(void* prop, uint32_t what) {
    uint8_t flags = 0;
    int32_t value = 0;
    ReadState(prop, flags, value);
    return Data(what, flags, value);
}

void* Spawn(const wchar_t* path, float ahead, float aside) {
    void* const me = coop::players::Registry::Get().Local();
    void* const cls = ue_wrap::asset_load::LoadObjectByPath(path);
    ue_wrap::FVector at{};
    if (!cls || !me || !E::TryGetActorLocation(me, at)) return nullptr;
    const ue_wrap::FVector fwd = E::GetActorForwardVector(me);
    return E::SpawnActor(cls, {at.X + fwd.X * ahead - fwd.Y * aside, at.Y + fwd.Y * ahead + fwd.X * aside, at.Z + 30.f});
}

// The host's own event of a verb it ran for a client (prop_act's HostRun): the chest arm judges the verb's result and says it behind
// the state the verb sent; the far arm fails at once, since no verb may have run.
void OnRan(uint8_t /*slot*/, const coop::net::PropActRequestPayload& req, void* chest) {
    if (CurrentArm() == Arm::Far) {
        Finish(RV::Outcome::Fail, "the forged open ran on the host's chest: the reach was not judged");
        return;
    }
    if (CurrentArm() != Arm::Chest || !g_s) return;
    uint8_t flags = 0;
    int32_t value = 0;
    if (!ReadState(chest, flags, value)) return Finish(RV::Outcome::Invalid, "the host's chest does not read");
    if (req.verb[0] == 1) {
        if (!(flags & kChestOpen)) return Finish(RV::Outcome::Fail, "the open ran on the host and its lid did not open");
        // The word waits for the state that carries the gold: the lid timeline's end, told by the chest family's own watch.
        Fact("the open ran on the host's chest: flags %u; the word waits for its gold", static_cast<unsigned>(flags));
        g_phase = 1;
        return;
    } else {
        int32_t after = 0;
        if (!ue_wrap::economy::ReadPoints(&after)) return Finish(RV::Outcome::Invalid, "the shared points do not read");
        if (flags & kChestGold) return Finish(RV::Outcome::Fail, "the gold ran on the host and its gold is still there");
        if (after != g_pointsBefore + kGoldPoints)
            return Finish(RV::Outcome::Fail, "the gold ran on the host and the points went %d -> %d, not +%d", g_pointsBefore, after, kGoldPoints);
    }
    Fact("the %s ran on the host's chest: flags %u", req.verb[0] == 1 ? "open" : "gold", static_cast<unsigned>(flags));
    SendWord(*g_s, Data(kChestState, flags, 0));
}

// The seeds and the words of the arm, once both props have element ids.
void Setup(coop::net::Session& s) {
    void* const chest = g_chest.Get();
    void* const hive = g_hive.Get();
    ue_wrap::economy::ReadPoints(&g_pointsBefore);
    const Arm arm = CurrentArm();
    if (arm == Arm::Chest) PAS::dev::Seed(chest, kChestKey, 0);   // the gold comes when the lid timeline ends
    if (arm == Arm::Far) PAS::dev::Seed(chest, kChestKey, 0);
    if (arm == Arm::Join) {
        PAS::dev::Seed(chest, kChestKey | kChestOpen | kChestGold, 0);
        PAS::dev::Seed(hive, kHiveBees, kJoinHoney);
    }
    PAH::dev::SetOnHostRun(&OnRan);
    g_commitBase = PAH::CommitsOf(kAskerSlot, PAH::internal::CommitStep::FamilyApply);
    g_grantedBase = PAH::AnsweredFor(kWitnessSlot, PropActReason::Granted);
    g_heldBase = PAH::AnsweredFor(kWitnessSlot, PropActReason::Held);
    g_reachBase = PAH::AnsweredFor(kAskerSlot, PropActReason::Reach);
    g_depthBase = PAH::MaxDepthOf(kAskerSlot);
    g_answeredBase = PAH::AnsweredTotal(kAskerSlot);
    if (arm != Arm::Join) {
        SendWord(s, EidOf(chest));
        SendWord(s, EidOf(hive));
    }
    Fact("the chest eid %u and the hive eid %u are named; arm %d", EidOf(chest), EidOf(hive), static_cast<int>(arm));
    g_phase = 0;
    Go(St::Run);
}

// The join arm: each time the first client's world is made ready again, the judge word and the host's state behind its snapshot.
void JoinLife(coop::net::Session& s) {
    const bool ready = s.IsSlotWorldReady(kAskerSlot);
    if (ready && !g_slotReady && ++g_lives >= 2 && g_st == St::Run) {
        SendWordTo(s, kAskerSlot, EidOf(g_chest.Get()));
        SendWordTo(s, kAskerSlot, EidOf(g_hive.Get()));
        SendWordTo(s, kAskerSlot, kJudge);
        SendWordTo(s, kAskerSlot, StateWord(g_chest.Get(), kChestState));
        SendWordTo(s, kAskerSlot, StateWord(g_hive.Get(), kHiveState));
        Fact("life %d of the first client: its snapshot is behind it, the host's state is named", g_lives);
    }
    g_slotReady = ready;
}

void OnWord(coop::net::Session& s, uint32_t w) {
    void* const chest = g_chest.Get();
    void* const hive = g_hive.Get();
    switch (w) {
    case kAskedOpen:
        // The client's marker follows its ask on the one stream: an ask that was sent is queued here by now.
        if (CurrentArm() == Arm::Chest) {
            // A depth is a high-water mark: with a baseline of zero no rise is no ask; above zero the same cannot be told from an old ask.
            if (PAH::MaxDepthOf(kAskerSlot) == g_depthBase)
                Finish(g_depthBase == 0 ? RV::Outcome::Fail : RV::Outcome::Invalid,
                       "the open never reached the host: no ask of the client was queued (baseline depth %u)", g_depthBase);
        }
        break;
    case kAskedBees:
        if (CurrentArm() == Arm::Hive) g_phase = 1;
        break;
    case kAskedHoney:
        if (CurrentArm() == Arm::Hive) g_phase = 3;
        break;
    case kHeld:
        if (CurrentArm() == Arm::Race) {
            // The race's premise: the asker's grant stands reserved. Without it a refusal of the witness proves nothing.
            if (!coop::prop_hold::HoldsReservation(kAskerSlot)) return Finish(RV::Outcome::Invalid, "the asker's grant is not reserved on the host at its kHeld word");
            SendWordTo(s, kWitnessSlot, kGoAsk);
            g_phase = 1;
        }
        break;
    case kWitnessAsked:
        if (CurrentArm() == Arm::Race) g_phase = 2;
        break;
    case kReady:
        if (CurrentArm() == Arm::Census) {
            PAS::dev::Seed(chest, kChestKey, 0);
            PAS::dev::Seed(hive, kHiveBees | kHiveFull, 77);
            SendWord(s, StateWord(chest, kChestState));
            SendWord(s, StateWord(hive, kHiveState));
        }
        break;
    case kForged: {
        if (CurrentArm() != Arm::Far) break;
        if (PAH::AnsweredTotal(kAskerSlot) == g_answeredBase) return Finish(RV::Outcome::Invalid, "no ask of the client was answered: the forged open was not asked");
        uint8_t flags = 0;
        int32_t value = 0;
        ReadState(chest, flags, value);
        coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(kAskerSlot);
        ue_wrap::FVector a{}, b{};
        if (!rp || !rp->valid() || !E::TryGetActorLocation(rp->GetActor(), a) || !E::TryGetActorLocation(chest, b))
            return Finish(RV::Outcome::Invalid, "the asker's body or the chest does not read");
        const float dist = std::sqrt((a.X - b.X) * (a.X - b.X) + (a.Y - b.Y) * (a.Y - b.Y) + (a.Z - b.Z) * (a.Z - b.Z));
        Fact("the forged open: the asker stands %.0f cm from the chest, flags %u, reach refusals %u", dist, static_cast<unsigned>(flags),
             PAH::AnsweredFor(kAskerSlot, PropActReason::Reach) - g_reachBase);
        if (dist < kFarCm * 0.9f) return Finish(RV::Outcome::Invalid, "the asker stands only %.0f cm from the chest: not far", dist);
        if (flags & kChestOpen) return Finish(RV::Outcome::Fail, "the forged open opened the host's chest from %.0f cm", dist);
        if (PAH::AnsweredFor(kAskerSlot, PropActReason::Reach) <= g_reachBase)
            return Finish(RV::Outcome::Fail, "the forged open was not refused for reach (the chest is shut by another term)");
        return Finish(RV::Outcome::Pass, "a forged open from %.0f cm was refused for reach and the lid is shut", dist);
    }
    default:
        break;
    }
}

void RunPolls(coop::net::Session& s) {
    void* const hive = g_hive.Get();
    const Arm arm = CurrentArm();
    if (arm == Arm::Hive) {
        const uint32_t commits = PAH::CommitsOf(kAskerSlot, PAH::internal::CommitStep::FamilyApply) - g_commitBase;
        if (g_phase == 1 && commits >= 1) {   // the bees' commit is taken: its state is behind us on the stream
            SendWord(s, StateWord(hive, kHiveState));
            PAS::dev::Seed(hive, kHiveBees | kHiveFull, 100);   // the host fills the hive
            SendWord(s, kFilled);
            g_phase = 2;
        } else if (g_phase == 3 && commits >= 2) {
            SendWord(s, StateWord(hive, kHiveState));
            g_phase = 4;
        }
    } else if (arm == Arm::Chest) {
        uint8_t flags = 0;
        int32_t value = 0;
        if (g_phase == 1 && ReadState(g_chest.Get(), flags, value) && (flags & kChestGold)) {   // the state with the gold is behind us
            SendWord(s, Data(kChestState, flags, 0));
            g_phase = 2;
        }
    } else if (arm == Arm::Race) {
        if (g_phase == 2) {
            if (PAH::AnsweredFor(kWitnessSlot, PropActReason::Granted) > g_grantedBase)
                return Finish(RV::Outcome::Fail, "the hive was granted to a second asker while another's grant stood: it is paid twice");
            if (PAH::AnsweredFor(kWitnessSlot, PropActReason::Held) > g_heldBase) {
                SendWordTo(s, kAskerSlot, kRelease);
                g_phase = 3;
            }
        } else if (g_phase == 3 && PAH::CommitsOf(kAskerSlot, PAH::internal::CommitStep::FamilyApply) > g_commitBase) {
            uint8_t flags = 0;
            int32_t value = 0;
            ReadState(hive, flags, value);
            if (!(flags & kHiveBees)) return Finish(RV::Outcome::Fail, "the held grant's commit was taken and the hive has no bees");
            if (PAH::AnsweredFor(kWitnessSlot, PropActReason::Granted) > g_grantedBase)
                return Finish(RV::Outcome::Fail, "the hive was granted to a second asker: it is paid twice");
            Finish(RV::Outcome::Pass, "the second ask was refused as reserved, the one grant ran, the hive took the bees once");
        }
    }
}

}  // namespace

void HostTick(coop::net::Session& s) {
    g_s = &s;
    if (CurrentArm() == Arm::Join) JoinLife(s);
    uint32_t w = 0;
    while (NextWord(w)) OnWord(s, w);
    if (Ended()) return;
    switch (g_st) {
    case St::WaitPeers:
        if (!s.IsSlotWorldReady(kAskerSlot) || (NeedsWitness() && !s.IsSlotWorldReady(kWitnessSlot))) return;
        Go(St::Spawn);
        return;
    case St::Spawn:
        g_chest.Set(Spawn(kChestPath, kAheadCm, 0.f));
        g_hive.Set(Spawn(kHivePath, kAheadCm, kApartCm));
        if (!g_chest.Get() || !g_hive.Get()) return Finish(RV::Outcome::Invalid, "the chest or the bee box could not be spawned");
        Go(St::WaitEids);
        return;
    case St::WaitEids:
        if (EidOf(g_chest.Get()) && EidOf(g_hive.Get())) Setup(s);
        else Late("the spawned props never took element ids");
        return;
    case St::Run:
        RunPolls(s);
        return;
    }
}

// A session's end: the chest and the bee box stay for a joiner; a host with no first client starts the waits over.
void HostReset() {
    g_slotReady = false;
    if (g_st != St::Run) g_st = St::WaitPeers;
    g_phase = 0;
}

}  // namespace coop::dev::prop_act_verb_drill::detail
