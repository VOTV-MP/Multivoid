// coop/dev/prop_act_verb_drill_peers.cpp -- the clients' steps of the chest and hive drill: the asker is walked to the props by the
// director, takes the item a verb needs into its hand and presses the game's own verb; the witness (and, for the join arm, the
// joiner) judges its copies against the words the host sent behind the lane's own messages. See coop/dev/prop_act_verb_drill.h.

#include "prop_act_verb_drill_detail.h"

#include "coop/cheats/item_spawn.h"
#include "coop/dev/director/director.h"
#include "coop/dev/drill_hand.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_request.h"
#include "coop/props/prop_act_state.h"

#include "ue_wrap/actors/miner.h"
#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <cmath>
#include <cstring>
#include <memory>
#include <string>

namespace coop::dev::prop_act_verb_drill::detail {

namespace RV  = coop::rig_verdict;
namespace PAR = coop::prop_act_request;
namespace PAS = coop::prop_act_state;
namespace E   = ue_wrap::engine;
namespace IS  = coop::cheats::item_spawn;

namespace {

uint32_t g_chestEid = 0, g_hiveEid = 0;
int g_step = 0;
bool g_clocked = false;
uint64_t g_at = 0;
std::shared_ptr<coop::director::BackgroundWalk> g_walk;
bool g_filled = false, g_release = false, g_goAsk = false;   // the host's controls, as they arrive
int g_data = 0;                                              // the data words read, for the witness; the joiner's two
uint32_t g_expect[2] = {};                                   // the join arm: the host's state of the chest and the hive
bool g_judge = false;                                        // the join arm: the host's judge word came
struct Wrote {
    bool seen = false;
    uint8_t flags = 0;
    int32_t value = 0;
};
Wrote g_wrote[3];   // the join arm: the last snapshot write onto each kind's copy, by state kind

void Go(int step) {
    g_step = step;
    g_at = Now();
}

bool Late(const char* why) {
    if (Now() - g_at <= kBoundMs) return false;
    Finish(RV::Outcome::Invalid, "%s", why);
    return true;
}

void* Chest() { return g_chestEid ? coop::element::LivePropActor(static_cast<coop::element::ElementId>(g_chestEid)) : nullptr; }
void* Hive() { return g_hiveEid ? coop::element::LivePropActor(static_cast<coop::element::ElementId>(g_hiveEid)) : nullptr; }

void OnWrite(void* /*prop*/, uint8_t kind, const uint8_t* bytes, uint8_t len, bool join) {
    if (!join || kind >= 3) return;
    Wrote w{true, 0, 0};
    Decode(bytes, len, w.flags, w.value);
    g_wrote[kind] = w;
}

bool Walk(void* to) {
    ue_wrap::FVector at{};
    if (!to || !E::TryGetActorLocation(to, at)) return false;
    g_walk = coop::director::StartBackgroundWalk(at, kWalkReachCm, kWalkDeadlineS);
    return g_walk != nullptr;
}

// 0 running, 1 arrived, 2 failed.
int WalkState() { return g_walk ? g_walk->state.load() : 2; }

// The far arm's walk: away from the chest, to kFarCm and a little more.
bool WalkAway(void* chest) {
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector a{}, c{};
    if (!me || !E::TryGetActorLocation(me, a) || !E::TryGetActorLocation(chest, c)) return false;
    float dx = a.X - c.X, dy = a.Y - c.Y;
    const float len = std::sqrt(dx * dx + dy * dy);
    if (len < 1.f) {
        dx = 1.f;
        dy = 0.f;
    } else {
        dx /= len;
        dy /= len;
    }
    g_walk = coop::director::StartBackgroundWalk({c.X + dx * kFarCm * 1.15f, c.Y + dy * kFarCm * 1.15f, a.Z}, kWalkReachCm,
                                                 kWalkDeadlineS);
    return g_walk != nullptr;
}

bool TakeIntoHand(const char* row) {
    std::wstring cls;
    if (!IS::SpawnClassName(row, cls)) cls = L"prop_C";   // a row that names no class is a plain prop
    return coop::dev::drill_hand::TakeIntoHandNow(std::wstring(row, row + std::strlen(row)).c_str(), cls.c_str());
}

// The hand's item is the hotbar view actor the game's own updateHold made.
bool HandReady() { return coop::hand_item::LocalHandActor() != nullptr; }

bool PressOpenOrGold(void* chest, uint8_t action) {
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    return me && chest && E::TryGetActorLocation(chest, at) &&
           ue_wrap::prop_use::CallActionOptionIndex(chest, me, nullptr, at, action, nullptr);
}

bool PressUse(void* hive) {
    void* const me = coop::players::Registry::Get().Local();
    void* const hand = coop::hand_item::LocalHandActor();
    ue_wrap::FVector at{};
    const int32_t off = me ? ue_wrap::reflection::FindPropertyOffset(ue_wrap::reflection::ClassOf(me), L"holding_name") : -1;
    if (!me || !hand || !hive || off < 0 || !E::TryGetActorLocation(hive, at)) return false;
    ue_wrap::reflection::FName holdName;
    std::memcpy(&holdName, static_cast<const char*>(me) + off, sizeof(holdName));
    return ue_wrap::prop_use::CallPlayerUsedOn(hive, me, nullptr, at, nullptr, hand, holdName);
}


// ---- the witness: its copies against the host's words ----

void WitnessData(uint32_t w) {
    void* const prop = WhatOf(w) == kChestState ? Chest() : Hive();
    uint8_t f = 0;
    int32_t v = 0;
    if (!prop || !ReadState(prop, f, v)) return Finish(RV::Outcome::Invalid, "the witness's copy of a prop does not read");
    const uint8_t hf = FlagsOf(w);
    const int32_t hv = ValueOf(w);
    const Arm arm = CurrentArm();
    Fact("the host's word: %s flags %u value %d; this copy: flags %u value %d", WhatOf(w) == kChestState ? "chest" : "hive",
         static_cast<unsigned>(hf), hv, static_cast<unsigned>(f), v);
    if (f != hf || v != hv)
        return Finish(RV::Outcome::Fail, "the witness's copy (flags %u, value %d) did not take the host's state (flags %u, value %d)",
                      static_cast<unsigned>(f), v, static_cast<unsigned>(hf), hv);
    const int idx = g_data++;
    if (arm == Arm::Chest) {
        if (idx == 0 && (hf & (kChestOpen | kChestGold)) != (kChestOpen | kChestGold))
            return Finish(RV::Outcome::Fail, "the witness's chest was not open with its gold at the host's state (flags %u)", static_cast<unsigned>(hf));
        if (idx == 1) {
            if (hf & kChestGold) return Finish(RV::Outcome::Fail, "the witness's chest still has its gold after the host's gold");
            Finish(RV::Outcome::Pass, "the witness's chest equals the host's after the open and the gold");
        }
    } else if (arm == Arm::Hive) {
        if (idx == 0 && !(hf & kHiveBees)) return Finish(RV::Outcome::Fail, "the witness's copy did not take the commit: the hive has no bees");
        if (idx == 1) {
            if ((hf & kHiveFull) || hv != 0) return Finish(RV::Outcome::Fail, "the witness's copy did not take the honey commit: full %d honey %d", (hf & kHiveFull) ? 1 : 0, hv);
            Finish(RV::Outcome::Pass, "the witness's hive equals the host's after the bees and the honey");
        }
    } else if (arm == Arm::Census) {
        if (idx == 0 && hf != kChestKey) return Finish(RV::Outcome::Fail, "the host's chest was not changed (flags %u)", static_cast<unsigned>(hf));
        if (idx == 1) {
            if (hf != (kHiveBees | kHiveFull) || hv != 77) return Finish(RV::Outcome::Fail, "the host's hive was not changed (flags %u, honey %d)", static_cast<unsigned>(hf), hv);
            Finish(RV::Outcome::Pass, "every state family's copy equals the host's, live, with no join between");
        }
    }
}

// ---- the joiner: its snapshot writes against the host's named state ----

void JoinerJudge() {
    if (g_data < 2 || !Chest() || !Hive()) {
        Late("the joiner never had the host's words and both of its copies");
        return;
    }
    const uint32_t w[2] = {g_expect[0], g_expect[1]};
    for (int i = 0; i < 2; ++i) {
        const Wrote& got = g_wrote[IsData(w[i]) ? WhatOf(w[i]) : 0];
        if (!got.seen) return Finish(RV::Outcome::Fail, "the joiner's %s took no snapshot of the host's state", i == 0 ? "chest" : "hive");
        if (got.flags != FlagsOf(w[i]) || got.value != ValueOf(w[i]))
            return Finish(RV::Outcome::Fail, "the joiner's %s snapshot (flags %u, value %d) is not the host's (flags %u, value %d)",
                          i == 0 ? "chest" : "hive", static_cast<unsigned>(got.flags), got.value, static_cast<unsigned>(FlagsOf(w[i])), ValueOf(w[i]));
    }
    Finish(RV::Outcome::Pass, "the joiner's chest and hive took the host's exact state in the snapshot");
}

// ---- the words ----

void OnWord(coop::net::Session& s, Who who, uint32_t w) {
    if (!IsData(w) && w > kControlMax) {   // an element id: the chest's first, the hive's second
        if (!g_chestEid) g_chestEid = w;
        else if (!g_hiveEid) g_hiveEid = w;
        return;
    }
    switch (w) {
    case kFilled:  g_filled = true; return;
    case kRelease: g_release = true; return;
    case kGoAsk:   g_goAsk = true; return;
    case kJudge:   g_judge = true; g_data = 0; g_at = Now(); return;
    default: break;
    }
    if (!IsData(w)) return;
    if (CurrentArm() == Arm::Join && g_judge) {
        if (g_data < 2) g_expect[g_data++] = w;
        return;
    }
    if (who == Who::Witness) WitnessData(w);
    (void)s;
}

// The asker's steps: each arm is a walk, an item in the hand where the verb needs one, and the game's own press.
void AskerStep(coop::net::Session& s) {
    const Arm arm = CurrentArm();
    void* const chest = Chest();
    void* const hive = Hive();
    const bool onChest = arm == Arm::Chest || arm == Arm::Far;
    void* const target = onChest ? chest : hive;
    uint8_t f = 0;
    int32_t v = 0;
    switch (g_step) {
    case 0:   // the copies bound and the host's seed on them
        if (!target || !ReadState(target, f, v)) return void(Late("the props' copies never appeared"));
        if (onChest && !(f & kChestKey)) return void(Late("the chest's copy never took the host's key"));
        if (arm == Arm::Far ? WalkAway(chest) : Walk(target)) Go(1);
        else Finish(RV::Outcome::Invalid, "the walk did not start");
        return;
    case 1: {
        const int ws = WalkState();
        if (ws == 2) return Finish(RV::Outcome::Invalid, "the walk did not arrive");
        if (ws != 1) return;
        if (arm == Arm::Far) {
            ue_wrap::FVector a{}, c{};
            void* const me = coop::players::Registry::Get().Local();
            if (!me || !E::TryGetActorLocation(me, a) || !E::TryGetActorLocation(chest, c)) return Finish(RV::Outcome::Invalid, "the asker's place does not read");
            const float dist = std::sqrt((a.X - c.X) * (a.X - c.X) + (a.Y - c.Y) * (a.Y - c.Y) + (a.Z - c.Z) * (a.Z - c.Z));
            if (dist < kFarCm) return Finish(RV::Outcome::Invalid, "the walk ended %.0f cm from the chest, not far", dist);
            if (!PressOpenOrGold(chest, 4)) return Finish(RV::Outcome::Invalid, "the open could not be pressed on the chest's copy");
            Go(2);
        } else if (onChest) {
            if (!PressOpenOrGold(chest, 4)) return Finish(RV::Outcome::Invalid, "the open could not be pressed on the chest's copy");
            SendWord(s, kAskedOpen);
            Go(2);
        } else {
            if (!TakeIntoHand("bhive")) return Finish(RV::Outcome::Invalid, "the hand did not take the bees");
            Go(3);
        }
        return;
    }
    case 2:   // the chest's ask answered (a granted HostRun, or the refusal): the gold, or the far arm's word
        if (!AskDone()) return void(Late("the open's reply never came"));
        if (arm == Arm::Far) {
            SendWord(s, kForged);
            Go(9);
        } else {
            Go(8);   // the gold is asked once the copy shows it: the lid timeline's end, told by the host's state
        }
        return;
    case 8: {   // the chest: the copy has its gold, then the gold
        uint8_t cf = 0;
        int32_t cv = 0;
        if (!ReadState(chest, cf, cv) || !(cf & kChestGold)) return void(Late("the chest's copy never showed its gold"));
        if (!PressOpenOrGold(chest, 7)) return Finish(RV::Outcome::Invalid, "the gold could not be pressed on the chest's copy");
        SendWord(s, kAskedGold);
        Go(9);
        return;
    }
    case 3:   // the hive: the bees in hand, then the press
        if (!HandReady()) return void(Late("the hand never showed the bees"));
        if (arm == Arm::Race) PAR::dev::HoldCommits(true);
        if (!PressUse(hive)) return Finish(RV::Outcome::Invalid, "the bees could not be used on the hive's copy");
        if (arm == Arm::Hive) SendWord(s, kAskedBees);
        Go(4);
        return;
    case 4:   // the bees' ask answered, replayed and committed (kept, in the race)
        if (!AskDone()) return void(Late("the bees' reply never came"));
        if (arm == Arm::Race) {
            SendWord(s, kHeld);
            Go(6);
        } else {
            Go(5);
        }
        return;
    case 5:   // the host filled the hive: the jar
        if (!g_filled) return void(Late("the host never filled the hive"));
        if (!TakeIntoHand("cleanjar")) return Finish(RV::Outcome::Invalid, "the hand did not take the jar");
        Go(7);
        return;
    case 6:   // the race: the commit goes when the host says
        if (!g_release) return void(Late("the host never released the kept commit"));
        PAR::dev::ReleaseHeldCommits();
        PAR::dev::HoldCommits(false);
        Go(9);
        return;
    case 7:
        if (!HandReady()) return void(Late("the hand never showed the jar"));
        if (!PressUse(hive)) return Finish(RV::Outcome::Invalid, "the jar could not be used on the hive's copy");
        SendWord(s, kAskedHoney);
        Go(9);
        return;
    default:
        return;
    }
}

// The witness's steps: copies for the judged arms; for the race, a walk, the bees in hand and the ask when the host says.
void WitnessStep(coop::net::Session& s) {
    const Arm arm = CurrentArm();
    void* const hive = Hive();
    switch (g_step) {
    case 0:
        if (!Chest() || !hive) return void(Late("the props' copies never appeared"));
        if (arm == Arm::Race) {
            if (!Walk(hive)) return Finish(RV::Outcome::Invalid, "the walk did not start");
            Go(1);
        } else {
            if (arm == Arm::Census) SendWord(s, kReady);
            Go(9);
        }
        return;
    case 1:
        if (WalkState() == 2) return Finish(RV::Outcome::Invalid, "the walk did not arrive");
        if (WalkState() != 1) return;
        if (!TakeIntoHand("bhive")) return Finish(RV::Outcome::Invalid, "the hand did not take the bees");
        Go(2);
        return;
    case 2:
        if (!HandReady() || !g_goAsk) return void(Late("the host never said to ask"));
        if (!PressUse(hive)) return Finish(RV::Outcome::Invalid, "the witness could not use the bees on the hive's copy");
        SendWord(s, kWitnessAsked);
        Go(9);
        return;
    default:
        return;
    }
}

}  // namespace

void PeerTick(coop::net::Session& s, Who who) {
    if (!g_clocked) {   // a bound counts from the session's start, never from zero
        g_clocked = true;
        Go(0);
    }
    if (CurrentArm() == Arm::Join) PAS::dev::SetOnWrite(&OnWrite);
    uint32_t w = 0;
    while (NextWord(w)) OnWord(s, who, w);
    if (Ended()) return;
    if (CurrentArm() == Arm::Join) {
        if (g_judge) JoinerJudge();
        return;
    }
    if (who == Who::Asker) {
        if (CurrentArm() != Arm::Census) AskerStep(s);   // the census arm judges the witness's copies alone
    }
    else WitnessStep(s);
}

void PeerReset() {
    g_clocked = false;
    if (g_walk) coop::director::CancelBackgroundWalk(*g_walk);
    g_walk.reset();
    g_chestEid = g_hiveEid = 0;
    g_step = 0;
    g_filled = g_release = g_goAsk = g_judge = false;
    g_data = 0;
    for (Wrote& w : g_wrote) w = Wrote{};
    PAR::dev::HoldCommits(false);
}

}  // namespace coop::dev::prop_act_verb_drill::detail
