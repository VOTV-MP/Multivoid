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
#include "coop/props/prop_act_nest.h"
#include "coop/props/prop_act_request.h"
#include "coop/props/prop_act_state.h"

#include "ue_wrap/actors/miner.h"
#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace coop::dev::prop_act_verb_drill::detail {

namespace RV  = coop::rig_verdict;
namespace PAR = coop::prop_act_request;
namespace PAS = coop::prop_act_state;
namespace E   = ue_wrap::engine;
namespace IS  = coop::cheats::item_spawn;
namespace R   = ue_wrap::reflection;

namespace {

uint32_t g_eid[kPropCount] = {};   // the element ids the host named, by Prop
size_t g_eidWords = 0;             // the id words read so far: they come in the order PropsOf names them
int g_single = 0;                  // the nest, dodecahedron and rune arms: the host's data words judged so far
int g_step = 0;
bool g_clocked = false;
uint64_t g_at = 0;
std::shared_ptr<coop::director::BackgroundWalk> g_walk;
bool g_filled = false, g_release = false, g_goAsk = false;   // the host's controls, as they arrive
int g_data = 0;                                              // the data words read, for the witness; the joiner's two
uint32_t g_expect[kPropCount] = {};                          // the join arm: the host's state of each prop, in PropsOf's order
bool g_judge = false;                                        // the join arm: the host's judge word came
uint64_t g_swarmAt = 0;                                      // the witness: when its hive converged, then when the swarm came
bool g_swarmSeen = false;
struct Wrote {
    bool seen = false;
    uint8_t flags = 0;
    int32_t value = 0;
};
constexpr size_t kWroteKinds = 12;   // the state kinds the drill reads: 1, 2, 7..9 and 11
struct WroteAt {
    void* prop;
    uint8_t kind;
    Wrote w;
};
// The last write onto each COPY, by (copy, state kind), from the arm's start and before the host's words name the eids: a world has
// several copies of one kind (the join writes them all), so a table by kind alone holds the last copy written, not the host's.
// The join arm's records are the snapshot's alone.
std::vector<WroteAt> g_wrote;

Wrote& WroteOf(void* prop, uint8_t kind) {
    for (WroteAt& e : g_wrote)
        if (e.prop == prop && e.kind == kind) return e.w;
    g_wrote.push_back({prop, kind, Wrote{}});
    return g_wrote.back().w;
}

void Go(int step) {
    g_step = step;
    g_at = Now();
}

bool Late(const char* why) {
    if (Now() - g_at <= kBoundMs) return false;
    Finish(RV::Outcome::Invalid, "%s", why);
    return true;
}

void* CopyOf(Prop p) {
    const uint32_t eid = g_eid[static_cast<size_t>(p)];
    return eid ? coop::element::LivePropActor(static_cast<coop::element::ElementId>(eid)) : nullptr;
}
void* Chest() { return CopyOf(Prop::Chest); }
void* Hive() { return CopyOf(Prop::Hive); }

void OnWrite(void* prop, uint8_t kind, const uint8_t* bytes, uint8_t len, bool join) {
    if (kind >= kWroteKinds || (CurrentArm() == Arm::Join && !join)) return;
    Wrote w{true, 0, 0};
    Decode(bytes, len, w.flags, w.value);
    WroteOf(prop, kind) = w;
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


// ---- the nest, dodecahedron and rune arms: the asker judges its one copy at each of the host's data words ----

void* SingleCopy() {
    const Arm a = CurrentArm();
    return CopyOf(a == Arm::Nest ? Prop::Nest : a == Arm::Dodec ? Prop::Dodec : Prop::Rune);
}

// A component the prop's object property names, or null while it is none or not live.
void* ComponentOf(void* prop, const wchar_t* field) {
    const int32_t off = prop ? R::FindPropertyOffset(R::ClassOf(prop), field) : -1;
    void* const c = off >= 0 ? *reinterpret_cast<void**>(static_cast<char*>(prop) + off) : nullptr;
    return c && R::IsLive(c) ? c : nullptr;
}

// Whether the component is active, as the engine's own `IsActive` reads it; false when it did not read.
bool CompActive(void* comp, bool& on) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(comp), L"IsActive"));
    if (!f.valid() || !ue_wrap::Call(comp, f)) return false;
    on = f.Get<bool>(L"ReturnValue");
    return true;
}

// The prop's own body called on this copy by name, with one bool argument when `param` is named: the call the game's own graph
// would make, which the family's PRE must cancel.
bool CallBody(void* o, const wchar_t* fn, const wchar_t* param, bool value) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(o), fn));
    return f.valid() && (!param || f.Set<bool>(param, value)) && ue_wrap::Call(o, f);
}

// The host's state word for the one prop: the copy must have been WRITTEN with that state (the state message is behind us on the one
// stream) and read it; then the arm's own leg, and the verdict at the last one.
void SingleData(coop::net::Session& s, uint32_t w) {
    const Arm arm = CurrentArm();
    void* const prop = SingleCopy();
    const uint32_t kind = WhatOf(w);
    const uint8_t hf = FlagsOf(w);
    uint8_t f = 0;
    int32_t v = 0;
    if (!prop || kind >= kWroteKinds || !ReadState(prop, f, v)) return Finish(RV::Outcome::Invalid, "the asker's copy does not read");
    Wrote& got = WroteOf(prop, static_cast<uint8_t>(kind));
    Fact("the host's word: state %u; this copy reads %u (a write of the host's state was %s)", static_cast<unsigned>(hf),
         static_cast<unsigned>(f), got.seen ? "applied" : "never applied");
    if (!got.seen || got.flags != hf || f != hf)
        return Finish(RV::Outcome::Fail, "the host's state is %u and the asker's copy was %s (it reads %u): the state did not reach the copy",
                      static_cast<unsigned>(hf), got.seen ? "written another state" : "never written", static_cast<unsigned>(f));
    got.seen = false;   // consumed: the next word needs its own write
    const int idx = g_single++;
    if (arm == Arm::Nest) {
        LogNestCloud(prop, "after the host's state word");
        // On: the copy's own `active` field reads set and the cue is active. Off: the field reads 0 and the cue is off, the game's own
        // deactivation. A particle component's IsActive follows its live particles, not the state: it keeps IsActive after the off
        // (the host's own nest reads the same right after its enterWater) and can fall by itself after the on, so the cloud's
        // IsActive is a fact line and not judged either way.
        void* const cloud = ComponentOf(prop, L"ParticleSystem");
        void* const cue = ComponentOf(prop, L"wasps_Cue");
        bool on = false, cueOn = false;
        if (!cloud || !cue || !CompActive(cloud, on) || !CompActive(cue, cueOn))
            return Finish(RV::Outcome::Invalid, "the nest's cloud or cue does not read");
        Fact("the nest's copy took state %u (active field %u): cloud IsActive=%d cue IsActive=%d", static_cast<unsigned>(hf),
             static_cast<unsigned>(f), on ? 1 : 0, cueOn ? 1 : 0);
        if (hf != 0 ? (f == 0 || !cueOn) : (f != 0 || cueOn))
            return Finish(RV::Outcome::Fail, "the nest's copy took state %u and its active field is %u, cloud %s, cue %s", static_cast<unsigned>(hf),
                          static_cast<unsigned>(f), on ? "on" : "off", cueOn ? "on" : "off");
        if (idx == 0) {
            SendWord(s, kWoke);   // the host puts the nest out; its word is the next
            return;
        }
        // The copy's own hit: the PRE cancels it, so the copy stays as the host left it and the cancel is counted.
        const uint32_t before = coop::prop_act_nest::Read().nestCancelled;
        if (!CallBody(prop, L"hitted", nullptr, false)) return Finish(RV::Outcome::Invalid, "the client's own hitted could not be called");
        uint8_t af = 0;
        int32_t av = 0;
        if (!ReadState(prop, af, av)) return Finish(RV::Outcome::Invalid, "the nest's copy does not read after its own hit");
        if (af != 0) return Finish(RV::Outcome::Fail, "the client's own hit woke its copy: its hitted was not cancelled");
        if (coop::prop_act_nest::Read().nestCancelled == before)
            return Finish(RV::Outcome::Invalid, "the client's own hitted was neither cancelled nor did it wake the copy");
        Finish(RV::Outcome::Pass, "the host's wake and soak reached the copy with its cloud, and the copy's own hit was cancelled");
    } else if (arm == Arm::Dodec) {
        void* const glow = ComponentOf(prop, L"eff_doohickey");
        bool on = false;
        if (!glow || !CompActive(glow, on)) return Finish(RV::Outcome::Invalid, "the dodecahedron's glow does not read");
        if (!on) return Finish(RV::Outcome::Fail, "the dodecahedron's copy took the host's active state and its glow is off");
        if (E::IsActorTickEnabled(prop)) return Finish(RV::Outcome::Fail, "the dodecahedron's copy ticks: its tick is the host's alone");
        const uint32_t before = coop::prop_act_nest::Read().dodecCancelled;
        if (!CallBody(prop, L"activate", L"isActive", true)) return Finish(RV::Outcome::Invalid, "the client's own activate could not be called");
        if (coop::prop_act_nest::Read().dodecCancelled == before)
            return Finish(RV::Outcome::Fail, "the client's own activate was not cancelled: its body ran on the copy");
        if (E::IsActorTickEnabled(prop)) return Finish(RV::Outcome::Fail, "the copy's own activate enabled its tick");
        Finish(RV::Outcome::Pass, "the host's wake reached the copy with its glow and no tick, and the copy's own activate was cancelled");
    } else {
        Finish(RV::Outcome::Pass, "the client's grab ran on the host's rune: it reads inactive on the host and on the asker's copy");
    }
}

// The asker's steps: the nest and the dodecahedron say their copy is bound and wait for the host's words; the rune's copy is walked
// to by the director and grabbed by the game's own verb, asked of the host.
void SingleStep(coop::net::Session& s) {
    const Arm arm = CurrentArm();
    void* const prop = SingleCopy();
    uint8_t f = 0;
    int32_t v = 0;
    switch (g_step) {
    case 0:
        if (!prop || !ReadState(prop, f, v)) return void(Late("the prop's copy never appeared"));
        if (arm == Arm::Rune) {
            if (f != kNestAwake) return void(Late("the rune's copy never took the host's active state"));
            if (!Walk(prop)) return Finish(RV::Outcome::Invalid, "the walk did not start");
            Go(1);
        } else {
            SendWord(s, kCopyUp);
            Go(2);
        }
        return;
    case 1: {
        const int ws = WalkState();
        if (ws == 2) return Finish(RV::Outcome::Invalid, "the walk did not arrive");
        if (ws != 1) return;
        if (!PressOpenOrGold(prop, 4)) return Finish(RV::Outcome::Invalid, "the grab could not be pressed on the rune's copy");
        SendWord(s, kAskedOpen);
        Go(2);
        return;
    }
    default:   // the host's words end it
        Late("the host's word never came");
        return;
    }
}

// ---- the witness: its copies against the host's words ----

// The witness judges CONVERGENCE, not a copy at each word. A state message and the marker word behind it cross on two lanes, so a
// word can be taken in the very batch that carries the state it follows, and a state the host has already left (the chest's gold)
// can be applied after the word of the next. The newest word wins: the copy must END on the host's latest word of its kind.
// PASS when the copy has applied that state and reads it. FAIL when the host's final word is told, the witness has said so
// (kTook) and the host's answer (kSettled, sent after every state message before it) is taken, and the copy has not converged.
// INVALID only at the bound.
struct Told {
    bool seen = false;
    uint8_t flags = 0;
    int32_t value = 0;
};
Told g_told[kWroteKinds];   // the host's latest word of each state kind
bool g_final = false;       // the final word of the leg is told, and kTook is sent
bool g_settled = false;     // the host's kSettled came

bool IsConvergeArm(Arm a) { return a == Arm::Chest || a == Arm::Hive || a == Arm::Census || a == Arm::HiveOwn; }

void* WitnessCopyOf(uint8_t kind) { return kind == kChestState ? Chest() : Hive(); }

// Whether the witness's copy of `kind` was written the host's latest word of it and reads it. `why` says what is missing.
bool Converged(uint8_t kind, char (&why)[200]) {
    const Told& t = g_told[kind];
    void* const prop = WitnessCopyOf(kind);
    uint8_t f = 0;
    int32_t v = 0;
    if (!prop || !ReadState(prop, f, v)) {
        std::snprintf(why, sizeof(why), "the copy does not read");
        return false;
    }
    const Wrote got = WroteOf(prop, kind);
    if (!got.seen || got.flags != t.flags || got.value != t.value || f != t.flags || v != t.value) {
        std::snprintf(why, sizeof(why), "the copy was %s (flags %u, value %d) and reads flags %u value %d; the host's latest word is flags %u value %d",
                      got.seen ? "last written" : "never written", static_cast<unsigned>(got.flags), got.value, static_cast<unsigned>(f), v,
                      static_cast<unsigned>(t.flags), t.value);
        return false;
    }
    return true;
}

void WitnessData(coop::net::Session& s, uint32_t w) {
    const uint32_t kind = WhatOf(w);
    if (kind != kChestState && kind != kHiveState) return;
    void* const prop = WitnessCopyOf(static_cast<uint8_t>(kind));
    uint8_t f = 0;
    int32_t v = 0;
    if (!prop || !ReadState(prop, f, v)) return Finish(RV::Outcome::Invalid, "the witness's copy of a prop does not read");
    const uint8_t hf = FlagsOf(w);
    const int32_t hv = ValueOf(w);
    const Arm arm = CurrentArm();
    Fact("the host's word: %s flags %u value %d; this copy: flags %u value %d", kind == kChestState ? "chest" : "hive",
         static_cast<unsigned>(hf), hv, static_cast<unsigned>(f), v);
    g_told[kind] = Told{true, hf, hv};
    const int idx = g_data++;
    if (arm == Arm::Chest) {
        if (idx == 0 && (hf & (kChestOpen | kChestGold)) != (kChestOpen | kChestGold))
            return Finish(RV::Outcome::Fail, "the host's chest was not open with its gold at its word (flags %u)", static_cast<unsigned>(hf));
        if (idx == 1 && (hf & kChestGold)) return Finish(RV::Outcome::Fail, "the host's chest still has its gold after the host's gold");
    } else if (arm == Arm::Hive || arm == Arm::HiveOwn) {
        if (idx == 0 && !(hf & kHiveBees)) return Finish(RV::Outcome::Fail, "the host's commit did not give the hive its bees");
        if (idx == 1 && ((hf & kHiveFull) || hv != 0))
            return Finish(RV::Outcome::Fail, "the host's honey commit left the hive full %d honey %d", (hf & kHiveFull) ? 1 : 0, hv);
    } else if (arm == Arm::Census) {
        if (idx == 0 && hf != kChestKey) return Finish(RV::Outcome::Fail, "the host's chest was not changed (flags %u)", static_cast<unsigned>(hf));
        if (idx == 1 && (hf != (kHiveBees | kHiveFull) || hv != 77))
            return Finish(RV::Outcome::Fail, "the host's hive was not changed (flags %u, honey %d)", static_cast<unsigned>(hf), hv);
    }
    if (idx == 1) {   // the leg's final word: the host's answer to this one is the copy's readiness event
        g_final = true;
        g_at = Now();
        SendWord(s, kTook);
    }
}

// The hive arm, once the witness's copy converged: the honey's swarm is the host's, one mirrored here. True when it has stood for
// kSwarmHoldMs (a client's own swarm, born at its replay before the host's commit, would have shown by then on the asker, which
// says FAIL); FAIL when two come here, or none within kSwarmBoundMs.
constexpr uint64_t kSwarmHoldMs = 3000, kSwarmBoundMs = 20000;
bool SwarmJudged() {
    const int n = SwarmsBornAt(Hive());
    if (!g_swarmAt) g_swarmAt = Now();
    if (n > 1) {
        Finish(RV::Outcome::Fail, "%d wasp swarms came to the witness after the honey, not the host's one", n);
        return false;
    }
    if (n < 1) {
        if (Now() - g_swarmAt > kSwarmBoundMs)
            Finish(RV::Outcome::Fail, "the host's swarm never reached the witness: no wasp swarm came here in %llu ms after the honey",
                   static_cast<unsigned long long>(kSwarmBoundMs));
        return false;
    }
    if (!g_swarmSeen) {
        g_swarmSeen = true;
        g_swarmAt = Now();
        Fact("the host's wasp swarm is mirrored here");
    }
    return Now() - g_swarmAt >= kSwarmHoldMs;
}

// Each tick once the final word is told: PASS at convergence; FAIL at the host's answer when the copy has not converged.
void WitnessJudge() {
    if (!g_final) return;
    char why[200] = {};
    char first[200] = {};
    bool all = true;
    for (const uint32_t kind : {kChestState, kHiveState}) {
        if (!g_told[kind].seen || Converged(static_cast<uint8_t>(kind), why)) continue;
        if (all) std::memcpy(first, why, sizeof(first));
        all = false;
    }
    if (all && (CurrentArm() == Arm::Hive || CurrentArm() == Arm::HiveOwn) && !SwarmJudged()) return;
    if (all) {
        const Arm arm = CurrentArm();
        return Finish(RV::Outcome::Pass, "%s", arm == Arm::Chest   ? "the witness's chest equals the host's after the open and the gold"
                                               : arm == Arm::Hive  ? "the witness's hive equals the host's after the bees and the honey, and the "
                                                                     "host's one wasp swarm is mirrored here"
                                               : arm == Arm::HiveOwn ? "the witness's hive equals the host's after its own honey take, "
                                                                       "and the host's one wasp swarm is mirrored here"
                                                                   : "every state family's copy equals the host's, live, with no join between");
    }
    if (g_settled) return Finish(RV::Outcome::Fail, "the witness's copy did not take the host's state: %s", first);
    Late("the host never answered the witness's final word");
}

// ---- the joiner: its snapshot writes against the host's named state ----

void JoinerJudge() {
    constexpr const char* kName[kPropCount] = {"chest", "hive", "nest", "dodecahedron", "rune", "crate"};
    bool copies = true;
    for (size_t i = 0; i < kPropCount; ++i) copies = copies && CopyOf(static_cast<Prop>(i)) != nullptr;
    if (g_data < static_cast<int>(kPropCount) || !copies) {
        Late("the joiner never had the host's words and all of its copies");
        return;
    }
    for (size_t i = 0; i < kPropCount; ++i) {
        const uint32_t w = g_expect[i];
        const Wrote& got = WroteOf(CopyOf(static_cast<Prop>(i)), static_cast<uint8_t>(IsData(w) ? WhatOf(w) : 0));
        if (!got.seen) return Finish(RV::Outcome::Fail, "the joiner's %s took no snapshot of the host's state", kName[i]);
        if (got.flags != FlagsOf(w) || got.value != ValueOf(w))
            return Finish(RV::Outcome::Fail, "the joiner's %s snapshot (flags %u, value %d) is not the host's (flags %u, value %d)",
                          kName[i], static_cast<unsigned>(got.flags), got.value, static_cast<unsigned>(FlagsOf(w)), ValueOf(w));
        // The new families' copies are read back too: the write landed on the copy.
        uint8_t f = 0;
        int32_t v = 0;
        if (i >= static_cast<size_t>(Prop::Nest) && (!ReadState(CopyOf(static_cast<Prop>(i)), f, v) || f != FlagsOf(w)))
            return Finish(RV::Outcome::Fail, "the joiner's %s copy reads state %u after its snapshot, not the host's %u", kName[i],
                          static_cast<unsigned>(f), static_cast<unsigned>(FlagsOf(w)));
    }
    // A joiner mid-alarm takes the alarm with its cue on and no stop sound (the stop sound is the clear's, which it did not see).
    bool cueOn = false, stopOn = false;
    if (!CrateAudio(CopyOf(Prop::Crate), cueOn, stopOn)) return Finish(RV::Outcome::Invalid, "the joiner's crate cue or stop sound does not read");
    if (!cueOn || stopOn)
        return Finish(RV::Outcome::Fail, "the joiner's crate took the host's alarm and its cue reads %s and its stop sound %s (want on, off)",
                      cueOn ? "on" : "off", stopOn ? "on" : "off");
    Finish(RV::Outcome::Pass, "the joiner's chest, hive, nest, dodecahedron, rune and crate took the host's exact state in the snapshot");
}

// ---- the words ----

void OnWord(coop::net::Session& s, Who who, uint32_t w) {
    if (!IsData(w) && w > kControlMax) {   // an element id: the arm's props in the order PropsOf names them
        Prop props[kPropCount];
        const size_t n = PropsOf(CurrentArm(), props);
        if (g_eidWords < n) g_eid[static_cast<size_t>(props[g_eidWords++])] = w;
        return;
    }
    switch (w) {
    case kFilled:  g_filled = true; return;
    case kRelease: g_release = true; return;
    case kGoAsk:   g_goAsk = true; return;
    case kJudge:   g_judge = true; g_data = 0; g_at = Now(); return;
    case kSettled: g_settled = true; return;
    default: break;
    }
    if (!IsData(w)) return;
    if (IsSingleArm(CurrentArm())) {
        SingleData(s, w);
        return;
    }
    if (CurrentArm() == Arm::Join && g_judge) {
        if (g_data < static_cast<int>(kPropCount)) g_expect[g_data++] = w;
        return;
    }
    if (who == Who::Witness) WitnessData(s, w);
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
        SwarmsBaseline();
        if (!PressUse(hive)) return Finish(RV::Outcome::Invalid, "the jar could not be used on the hive's copy");
        SendWord(s, kAskedHoney);
        Go(10);
        return;
    case 10:   // the honey asked: the host's swarm is mirrored here, and this client makes none of its own beside it
        if (SwarmsBornAt(hive) > 1)
            return Finish(RV::Outcome::Fail, "%d wasp swarms came here after the honey: this client made its own beside the host's",
                          SwarmsBornAt(hive));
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
        SwarmsBaseline();
        if (arm == Arm::Race) {
            if (!Walk(hive)) return Finish(RV::Outcome::Invalid, "the walk did not start");
            Go(1);
        } else {
            if (arm == Arm::Census || arm == Arm::HiveOwn) SendWord(s, kReady);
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

bool LocalTakeIntoHand(const char* row) { return TakeIntoHand(row); }
bool LocalHandReady() { return HandReady(); }
bool LocalPressUse(void* prop) { return PressUse(prop); }

void LogNestCloud(void* nest, const char* when) {
    void* const cloud = ComponentOf(nest, L"ParticleSystem");
    void* const cue = ComponentOf(nest, L"wasps_Cue");
    bool cloudOn = false, cueOn = false;
    const bool read = cloud && cue && CompActive(cloud, cloudOn) && CompActive(cue, cueOn);
    static R::BoolOffset s_deactivated(L"bWasDeactivated");
    int32_t off = -1;
    uint8_t mask = 0;
    int deactivated = -1;   // -1: reflection does not find the bit
    if (cloud && s_deactivated.Of(cloud, off, mask)) deactivated = (*(static_cast<const uint8_t*>(cloud) + off) & mask) ? 1 : 0;
    Fact("nest %p %s: cloud IsActive=%d cue IsActive=%d bWasDeactivated=%d read=%d", nest, when, cloudOn ? 1 : 0, cueOn ? 1 : 0,
         deactivated, read ? 1 : 0);
}

void PeerTick(coop::net::Session& s, Who who) {
    if (CurrentArm() == Arm::Crate) return CrateAskerTick(s);
    if (!g_clocked) {   // a bound counts from the session's start, never from zero
        g_clocked = true;
        Go(0);
    }
    if (CurrentArm() == Arm::Join || IsSingleArm(CurrentArm()) || (who == Who::Witness && IsConvergeArm(CurrentArm())))
        PAS::dev::SetOnWrite(&OnWrite);
    uint32_t w = 0;
    while (NextWord(w)) OnWord(s, who, w);
    if (Ended()) return;
    if (CurrentArm() == Arm::Join) {
        if (g_judge) JoinerJudge();
        return;
    }
    if (who == Who::Asker) {
        if (IsSingleArm(CurrentArm())) SingleStep(s);
        else if (CurrentArm() != Arm::Census && CurrentArm() != Arm::HiveOwn) AskerStep(s);   // these judge the witness's copies alone
    }
    else {
        WitnessStep(s);
        WitnessJudge();
    }
}

void PeerReset() {
    g_clocked = false;
    if (g_walk) coop::director::CancelBackgroundWalk(*g_walk);
    g_walk.reset();
    for (uint32_t& e : g_eid) e = 0;
    g_eidWords = 0;
    g_single = 0;
    g_step = 0;
    g_filled = g_release = g_goAsk = g_judge = false;
    g_swarmAt = 0;
    g_swarmSeen = false;
    g_final = g_settled = false;
    for (Told& t : g_told) t = Told{};
    g_data = 0;
    g_wrote.clear();
    PAR::dev::HoldCommits(false);
}

}  // namespace coop::dev::prop_act_verb_drill::detail
