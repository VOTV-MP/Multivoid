// coop/dev/prop_act_verb_drill_crate.cpp -- the verb drill's crate arm: the arir crate's alarm is the host's, its user leg the client's.
// See coop/dev/prop_act_verb_drill.h. The host spawns one prop_arirContainer_v2_C; the asker alone is walked to its copy by the director
// and presses the game's own verb. Every verdict is an event: the gate's reading of the copy's graph (entry 2269 cancelled, the presser's leg's
// resume 1066 reached), the host's own run of entry 1955 (its HostRun seam), the state engine's write onto the copy with the cue read at
// that moment, the host's clear (a gate POST at entry 15), and, for a defect that makes no event, the convergence handshake of the chest
// arm: the asker says kTook after its user leg and the host answers kSettled with its alarm once its ask is served or known absent.
// The press's sparks are every player's: the host's crate sparks at the alarm it runs for the asker, and the witness (the second client)
// says whether its copy sparked when it took the host's alarm live; the host judges that word by its clear.

#include "prop_act_verb_drill_detail.h"

#include "coop/dev/director/director.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_act_host.h"
#include "coop/props/prop_act_state.h"

#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/core/object_index.h"

#include <cstdio>
#include <memory>
#include <string>
#include <unordered_map>

namespace coop::dev::prop_act_verb_drill::detail {

namespace RV  = coop::rig_verdict;
namespace PAH = coop::prop_act_host;
namespace PAS = coop::prop_act_state;
namespace sg  = ue_wrap::script_gate;
namespace R   = ue_wrap::reflection;
namespace E   = ue_wrap::engine;

namespace {

// The crate's own graph: the drill reads the entries a copy's graph runs and the host's clear.
UE_FACT_FN(kRowGraph, "dev.prop_act_verb_drill", L"prop_arirContainer_v2_C", L"ExecuteUbergraph_prop_arirContainer_v2", Declared);
constexpr int kTagGraph = 0x43524454;   // 'CRDT'

constexpr int32_t kVerbEntry = 2269;      // the stub's entry: a client's own run of it is the alarm's
constexpr int32_t kUserLegEntry = 2216;   // the presser's leg, called by the family's stub POST
constexpr int32_t kUserResume = 1066;     // the presser's leg's resume after its sparks: the camera's jerk is its body
constexpr int32_t kClearEntry = 15;       // the host's clear
constexpr uint8_t kPressAction = 4;       // the action the drill's press passes; the crate's graph does not read it
constexpr float kAheadCm = 150.f;
constexpr int kMaxDepth = 16;
constexpr uint64_t kJoinBoundMs = 360000;   // the witness joins after the asker's join window, on a busy machine minutes later

sg::EntryReader g_entry;
int32_t g_depthEntry[kMaxDepth] = {};   // the entry of the graph call open at each nesting depth, for the POST
ue_wrap::CachedObjRef g_crate;          // the host's spawn, or the asker's copy of it
bool g_watching = false;
bool g_seen2269 = false, g_seen2216 = false, g_userLeg = false, g_cleared = false;
bool g_redFail = false;
char g_redWhy[200] = {};

// The alarm byte as the family reads it: 1 or 0, 0xFF when it does not read.
uint8_t AlarmOf(void* crate) {
    uint8_t flags = 0;
    int32_t value = 0;
    return ReadState(crate, flags, value) ? flags : 0xFF;
}

// ---- what the crate's graph runs ----

sg::Verdict OnPre(const sg::Call& c) {
    if (!c.object || c.object != g_crate.Raw()) return sg::Verdict::Run;
    const int32_t entry = g_entry.Of(c);
    if (c.depth >= 0 && c.depth < kMaxDepth) g_depthEntry[c.depth] = entry;
    if (WhoAmI() == Who::Host) return sg::Verdict::Run;
    if (entry == kVerbEntry) g_seen2269 = true;
    if (entry == kUserLegEntry) g_seen2216 = true;
    return sg::Verdict::Run;
}

// A cancelled call has no POST, so a POST at the client's entry 2269 is that call having run: the alarm it set reads at its end, before
// any state of the host's could arrive. The verdict is said by the tick, off the gate's callback.
void OnPost(const sg::Call& c) {
    if (!c.object || c.object != g_crate.Raw()) return;
    const int32_t entry = c.depth >= 0 && c.depth < kMaxDepth ? g_depthEntry[c.depth] : -1;
    if (WhoAmI() == Who::Host) {
        if (entry == kClearEntry) g_cleared = true;
        return;
    }
    if (entry == kUserResume) g_userLeg = true;
    if (entry == kVerbEntry && AlarmOf(c.object) == 1 && !g_redFail) {
        g_redFail = true;
        std::snprintf(g_redWhy, sizeof(g_redWhy), "the client's own entry 2269 ran to its end and its copy's alarm reads 1, before any state of the host's");
    }
}

// Registered once, then asked each tick until the gate's name resolves.
bool WatchLive() {
    if (!g_watching) g_watching = sg::WatchName(kRowGraph, kTagGraph, &OnPre, &OnPost);
    sg::ResolvePendingNames();
    return g_watching && sg::NameWatchLive(kRowGraph, kTagGraph);
}

bool WatchDead() { return g_watching && sg::NameWatchSettled(kRowGraph, kTagGraph) && !sg::NameWatchLive(kRowGraph, kTagGraph); }

// The IsActive of the audio component a crate's property names; false when it does not read.
bool ComponentActive(void* crate, R::InstanceOffset& field, bool& on) {
    const int32_t off = crate ? field.Of(crate) : -1;
    void* const comp = off >= 0 ? *reinterpret_cast<void**>(static_cast<char*>(crate) + off) : nullptr;
    if (!comp || !R::IsLive(comp)) return false;
    return ue_wrap::component_calls::IsActive(comp, on);
}

R::InstanceOffset s_cueField(L"arirCrateAlarm"), s_stopField(L"arirCrateAlarm_s"), s_sparksField(L"sparksH_cue");

// The alarm's creature, decided at its BIRTH: the object index's listener reports each object born (at its drain, on the game thread),
// and the first of the slapper's or the tank shooter's class marks the leg's birth half. The spawn finishes after the alarm leg's own
// event, so the alarm-ran event cannot judge it; the host's clear does.
bool g_birthArmed = false, g_birthSeen = false, g_birthSaid = false, g_listenerAdded = false;
std::wstring g_birthClass;
std::unordered_map<void*, bool> g_hostileClass;   // by class pointer: whether it is one of the two

void OnCreated(void*, void*, void* cls, int32_t) {
    if (!g_birthArmed || g_birthSeen || !cls) return;
    auto it = g_hostileClass.find(cls);
    std::wstring name;
    if (it == g_hostileClass.end()) {
        name = R::ToString(R::NameOf(cls));
        it = g_hostileClass.emplace(cls, name == L"arirSlapper_C" || name == L"npc_ariral_shooter_C").first;
    }
    if (!it->second) return;
    g_birthSeen = true;
    g_birthClass = name.empty() ? R::ToString(R::NameOf(cls)) : name;
}

// ---- the host ----

enum class St : uint8_t { WaitPeers, Spawn, WaitEid, Run };
St g_st = St::WaitPeers;
uint64_t g_at = 0;
coop::net::Session* g_s = nullptr;
bool g_ran = false, g_clearSent = false;
int g_witnessSparked = -1;   // the witness's word of its copy's sparks: 1 or 0, -1 before it
bool g_witnessWait = false;  // the crate is named to the witness and the asker waits for its copy
uint32_t g_tookN = 0;   // the asker's kTook words not yet answered
uint32_t g_depthBase = 0, g_answeredBase = 0;

void Go(St s) {
    g_st = s;
    g_at = Now();
}

bool Late(const char* why) {
    if (Now() - g_at <= kBoundMs) return false;
    Finish(RV::Outcome::Invalid, "%s", why);
    return true;
}

// The host's own event of the alarm it ran for the asker (prop_act's HostRun): its alarm is set. The word behind the state the run sent
// says the host's alarm to the asker; the creature's birth is judged at its own event and at the clear.
void OnRan(uint8_t /*slot*/, const coop::net::PropActRequestPayload&, void* crate) {
    if (!g_s) return;
    const uint8_t alarm = AlarmOf(crate);
    if (alarm == 0xFF) return Finish(RV::Outcome::Invalid, "the host's crate does not read");
    if (alarm != 1) return Finish(RV::Outcome::Fail, "the alarm ran on the host and its alarm reads %u", static_cast<unsigned>(alarm));
    bool sparked = false;
    if (!CrateSparks(crate, sparked)) return Finish(RV::Outcome::Invalid, "the host's crate sparks do not read");
    if (!sparked) return Finish(RV::Outcome::Fail, "the alarm ran on the host for the asker and the host's crate did not spark");
    Fact("the alarm ran on the host's crate: alarm 1, its sparks on");
    g_ran = true;
    SendWord(*g_s, Data(kCrateState, alarm, 0));
}

void HostSetup(coop::net::Session& s) {
    void* const crate = g_crate.Get();
    PAH::dev::SetOnHostRun(&OnRan);
    g_depthBase = PAH::MaxDepthOf(kAskerSlot);
    g_answeredBase = PAH::AnsweredTotal(kAskerSlot);
    if (!g_listenerAdded) {
        g_listenerAdded = true;
        if (!ue_wrap::object_index::AddListener(ue_wrap::object_index::Listener{nullptr, &OnCreated, nullptr}))
            return Finish(RV::Outcome::Invalid, "the object index took no listener: births are not seen");
    }
    g_birthArmed = true;
    // The witness is named the crate first, and the asker once the witness's copy stands: its copy then takes the alarm live.
    SendWordTo(s, kWitnessSlot, EidOf(crate));
    g_witnessWait = true;
    Fact("the crate's eid %u is named to the witness; births are watched", EidOf(crate));
    Go(St::Run);
}

// The asker took its user leg and says so (kTook): the host answers with its alarm once its ask is served, or at once when no ask was
// queued (the one stream puts the asker's ask ahead of its word). An ask answered with no run is a refusal that left the alarm down.
void HostPolls(coop::net::Session& s) {
    void* const crate = g_crate.Get();
    if (!crate) return;
    if (g_tookN) {
        const bool queued = PAH::MaxDepthOf(kAskerSlot) != g_depthBase;
        if (queued && !g_ran) {
            if (PAH::AnsweredTotal(kAskerSlot) > g_answeredBase)
                Finish(RV::Outcome::Fail, "the host answered the asker's ask and its alarm did not run");
        } else {
            for (; g_tookN; --g_tookN) {
                SendWord(s, Data(kCrateState, AlarmOf(crate), 0));
                SendWordTo(s, kAskerSlot, kSettled);
            }
        }
    }
    if (g_birthSeen && !g_birthSaid) {
        g_birthSaid = true;
        g_birthArmed = false;
        Fact("the alarm's creature was born on the host: %ls", g_birthClass.c_str());
    }
    if (g_cleared && !g_clearSent) {   // the host's clear: the state it sent is behind us on the stream
        g_clearSent = true;
        if (!g_birthSeen) return Finish(RV::Outcome::Fail, "the alarm ran on the host and cleared with no slapper or tank shooter born");
        if (g_witnessSparked != 1)
            return Finish(RV::Outcome::Fail, "the host's alarm cleared and the witness's copy %s",
                          g_witnessSparked == 0 ? "took it live without its sparks" : "never said it took it");
        Fact("the host's alarm cleared: alarm %u", static_cast<unsigned>(AlarmOf(crate)));
        SendWord(s, Data(kCrateState, AlarmOf(crate), 0));
    }
}

}  // namespace

void CrateHostTick(coop::net::Session& s) {
    g_s = &s;
    uint32_t w = 0;
    while (NextWord(w)) {
        if (w == kTook) ++g_tookN;
        if (w == kCopyUp && g_witnessWait) {
            g_witnessWait = false;
            SendWordTo(s, kAskerSlot, EidOf(g_crate.Get()));
            Fact("the witness's copy stands: the crate is named to the asker");
        }
        if (IsData(w) && WhatOf(w) == kCrateSparks) {
            g_witnessSparked = FlagsOf(w) ? 1 : 0;
            Fact("the witness's copy took the host's alarm: its sparks %s", g_witnessSparked ? "on" : "off");
            if (!g_witnessSparked) return Finish(RV::Outcome::Fail, "the witness's copy took the host's alarm live and did not spark");
        }
    }
    if (Ended()) return;
    switch (g_st) {
    case St::WaitPeers:
        if (s.IsSlotWorldReady(kAskerSlot) && s.IsSlotWorldReady(kWitnessSlot)) Go(St::Spawn);
        else if (!g_at) g_at = Now();   // the bound runs from the first tick that waits
        else if (Now() - g_at > kJoinBoundMs) Finish(RV::Outcome::Invalid, "the asker and the witness were never both world ready");
        return;
    case St::Spawn:
        g_crate.Set(Spawn(kCratePath, kAheadCm, 0.f));
        if (!g_crate.Get()) return Finish(RV::Outcome::Invalid, "the crate could not be spawned");
        Go(St::WaitEid);
        return;
    case St::WaitEid:
        if (WatchDead()) return Finish(RV::Outcome::Invalid, "the drill's watch on the crate's graph is dead");
        if (EidOf(g_crate.Get()) != 0 && WatchLive()) HostSetup(s);
        else Late("the spawned crate never took an element id, or the graph watch never went live");
        return;
    case St::Run:
        if (g_witnessWait) return void(Late("the witness's copy of the crate never stood"));
        HostPolls(s);
        return;
    }
}

// ---- the asker ----

namespace {

enum class Cs : uint8_t { Bind, Walk, Press, UserLeg, Leg1, Leg2 };
Cs g_cs = Cs::Bind;
uint64_t g_cAt = 0;
bool g_clocked = false;
uint32_t g_eidWord = 0;
std::shared_ptr<coop::director::BackgroundWalk> g_walk;
bool g_apply1 = false, g_apply0 = false, g_took2 = false;
uint32_t g_tooks = 0;        // the kTook words this asker sent
uint32_t g_settled = 0;      // the host's kSettled words taken: one for each kTook
int g_hostAlarm = -1;        // the host's latest word of its alarm, -1 before any
int g_sparkWord = -1;        // WITNESS: its copy's sparks at the host's live alarm, to be said (1 or 0), -1 before it
bool g_sparkSaid = false, g_copyUpSaid = false;
uint32_t g_sparkEid = 0;     // WITNESS: the copy that took it: the write may land before the host's word naming the crate

void CGo(Cs s) {
    g_cs = s;
    g_cAt = Now();
}

bool CLate(const char* why) {
    if (Now() - g_cAt <= kBoundMs) return false;
    Finish(RV::Outcome::Invalid, "%s", why);
    return true;
}

// Every state the engine wrote onto the copy: the alarm, the cue and the stop sound as they read at that moment. A 1 is taken with the
// cue on; a 0, after a 1 (a live clear), with the cue off and the stop sound active, which the clear plays.
void OnWrite(void* prop, uint8_t kind, const uint8_t* bytes, uint8_t len, bool join) {
    if (kind != kCrateState || len != 1) return;
    if (WhoAmI() == Who::Witness) {
        if (bytes[0] != 1 || join || g_sparkWord >= 0 || (g_eidWord && EidOf(prop) != g_eidWord)) return;
        g_sparkEid = EidOf(prop);
        bool on = false;
        g_sparkWord = CrateSparks(prop, on) && on ? 1 : 0;
        Fact("the witness's copy took the host's alarm live: its sparks IsActive=%d", g_sparkWord);
        return;
    }
    if (!g_crate.Is(prop)) return;
    bool cueOn = false, stopOn = false;
    const bool read = CrateAudio(prop, cueOn, stopOn);
    const uint8_t alarm = AlarmOf(prop);
    Fact("a state write onto the copy: value %u join %d; the copy's alarm %u, cue IsActive=%d, stop sound IsActive=%d (read %d)",
         static_cast<unsigned>(bytes[0]), join ? 1 : 0, static_cast<unsigned>(alarm), cueOn ? 1 : 0, stopOn ? 1 : 0, read ? 1 : 0);
    if (bytes[0] == 1 && alarm == 1 && read && cueOn) g_apply1 = true;
    if (bytes[0] == 0 && alarm == 0 && read && !cueOn && stopOn && g_apply1) g_apply0 = true;
}

void Press(coop::net::Session&) {
    void* const copy = g_crate.Get();
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    if (!copy || !me || !E::TryGetActorLocation(copy, at)) return Finish(RV::Outcome::Invalid, "the copy or the player does not read");
    if (!ue_wrap::prop_use::CallActionOptionIndex(copy, me, nullptr, at, kPressAction, nullptr))
        return Finish(RV::Outcome::Invalid, "the press could not be made on the crate's copy");
    if (g_redFail) return Finish(RV::Outcome::Fail, "%s", g_redWhy);
    const uint8_t alarm = AlarmOf(copy);
    Fact("the press returned: entry 2269 seen=%d, user leg called=%d, the copy's alarm %u", g_seen2269 ? 1 : 0, g_seen2216 ? 1 : 0,
         static_cast<unsigned>(alarm));
    if (!g_seen2269) return Finish(RV::Outcome::Invalid, "the press never reached entry 2269 of the copy's graph");
    if (alarm == 1) return Finish(RV::Outcome::Fail, "the client's own press set its copy's alarm, before any state of the host's");
    if (!g_seen2216) return Finish(RV::Outcome::Fail, "the press ran no user leg: entry 2216 was never called on the copy");
    CGo(Cs::UserLeg);
}

void Took(coop::net::Session& s) {
    ++g_tooks;
    SendWord(s, kTook);
}

// Leg 1 ends when the presser's leg and the host's alarm are both on the copy. The host's answer to kTook says what it holds: an alarm of 0
// is the defect at once (no state was sent), an alarm of 1 with no state on the copy is asked once more, since the state and the word
// cross on two lanes and the second answer is a round trip behind the state. That one retry is the arm's accepted handling of the lane
// race (a verdict read from the first answer alone would fail a green run), and it ends at the second answer.
void Leg1(coop::net::Session& s) {
    if (g_userLeg && g_apply1) {
        Fact("leg 1: the presser's leg ran on the client (resume %d reached) and its copy took the host's alarm with the cue on", kUserResume);
        CGo(Cs::Leg2);
        return;
    }
    if (g_settled < g_tooks) {
        CLate("the host's answer to the presser's leg never came");
        return;
    }
    if (g_hostAlarm == 0)
        return Finish(RV::Outcome::Fail, "the host's alarm is 0 after the client's press: the ask never ran the alarm on the host");
    if (g_tooks < 2) return Took(s);
    Finish(RV::Outcome::Fail, "the host's alarm is %d and the client's copy took no state with its cue on (alarm %u)", g_hostAlarm,
           static_cast<unsigned>(AlarmOf(g_crate.Get())));
}

// Leg 2: the host's clear. The copy takes 0 with the cue off, or the host's word of its clear and its answer say it did not.
void Leg2(coop::net::Session& s) {
    if (g_apply0) {
        Finish(RV::Outcome::Pass, "the alarm ran on the host for the client's press, the presser's leg was the client's, its copy took the alarm with the cue on and "
                                  "the host's clear with the cue off");
        return;
    }
    if (g_hostAlarm == 0 && !g_took2) {
        g_took2 = true;
        return Took(s);
    }
    if (g_took2 && g_settled >= g_tooks) {
        bool cueOn = false, stopOn = false;
        const bool read = CrateAudio(g_crate.Get(), cueOn, stopOn);
        return Finish(RV::Outcome::Fail,
                      "the host cleared its alarm and the client's copy took no 0 with its cue off and its stop sound on (alarm %u, cue IsActive=%d, stop sound "
                      "IsActive=%d, read %d)",
                      static_cast<unsigned>(AlarmOf(g_crate.Get())), cueOn ? 1 : 0, stopOn ? 1 : 0, read ? 1 : 0);
    }
    CLate("the host's clear never reached the client");
}

}  // namespace

void CrateAskerTick(coop::net::Session& s) {
    if (!g_clocked) {
        g_clocked = true;
        CGo(Cs::Bind);
    }
    PAS::dev::SetOnWrite(&OnWrite);
    uint32_t w = 0;
    while (NextWord(w)) {
        if (IsData(w)) {
            if (WhatOf(w) == kCrateState) g_hostAlarm = FlagsOf(w);
        } else if (w == kSettled) {
            ++g_settled;
        } else if (w > kControlMax) {
            g_eidWord = w;
        }
    }
    // The second client is the witness: it says whether its copy sparked at the host's alarm, and the host judges that.
    if (!Ended() && WhoAmI() == Who::Witness && g_eidWord && !g_copyUpSaid &&
        coop::element::LivePropActor(static_cast<coop::element::ElementId>(g_eidWord))) {
        g_copyUpSaid = true;
        SendWord(s, kCopyUp);
    }
    if (WhoAmI() == Who::Witness && g_eidWord && g_sparkWord >= 0 && g_sparkEid != g_eidWord) g_sparkWord = -1;   // another crate's
    if (!Ended() && WhoAmI() == Who::Witness && g_eidWord && g_sparkWord >= 0 && !g_sparkSaid) {
        g_sparkSaid = true;
        SendWord(s, Data(kCrateSparks, static_cast<uint8_t>(g_sparkWord), 0));
    }
    if (Ended() || WhoAmI() != Who::Asker || !g_eidWord) return;
    if (g_redFail) return Finish(RV::Outcome::Fail, "%s", g_redWhy);
    switch (g_cs) {
    case Cs::Bind: {
        void* const copy = coop::element::LivePropActor(static_cast<coop::element::ElementId>(g_eidWord));
        if (WatchDead()) return Finish(RV::Outcome::Invalid, "the drill's watch on the crate's graph is dead");
        if (!copy || !WatchLive() || AlarmOf(copy) == 0xFF) return void(CLate("the crate's copy never appeared, or the graph watch never went live"));
        g_crate.Set(copy);
        ue_wrap::FVector at{};
        if (!E::TryGetActorLocation(copy, at)) return Finish(RV::Outcome::Invalid, "the copy's place does not read");
        g_walk = coop::director::StartBackgroundWalk(at, kWalkReachCm, kWalkDeadlineS);
        if (!g_walk) return Finish(RV::Outcome::Invalid, "the walk did not start");
        CGo(Cs::Walk);
        return;
    }
    case Cs::Walk: {
        const int ws = g_walk->state.load();   // 0 running, 1 arrived, 2 failed
        if (ws == 2) return Finish(RV::Outcome::Invalid, "the walk did not arrive");
        if (ws == 1) Press(s);
        return;
    }
    case Cs::UserLeg:
        if (!g_userLeg) return void(CLate("the presser's leg's resume never came"));
        Took(s);   // the host answers after its alarm is run or known absent
        CGo(Cs::Leg1);
        return;
    case Cs::Leg1:
        Leg1(s);
        return;
    case Cs::Leg2:
        Leg2(s);
        return;
    }
}

bool CrateSparks(void* crate, bool& on) { return ComponentActive(crate, s_sparksField, on); }

bool CrateAudio(void* copy, bool& cueOn, bool& stopOn) {
    return ComponentActive(copy, s_cueField, cueOn) && ComponentActive(copy, s_stopField, stopOn);
}

void CrateReset() {
    g_st = St::WaitPeers;
    g_at = 0;
    g_cs = Cs::Bind;
    g_crate.Reset();
    g_seen2269 = g_seen2216 = g_userLeg = g_cleared = false;
    g_redFail = false;
    g_ran = g_clearSent = false;
    g_witnessSparked = -1;
    g_witnessWait = false;
    g_copyUpSaid = false;
    g_sparkWord = -1;
    g_sparkSaid = false;
    g_sparkEid = 0;
    g_birthArmed = g_birthSeen = g_birthSaid = false;
    g_birthClass.clear();
    g_hostileClass.clear();
    g_tookN = 0;
    g_clocked = false;
    g_eidWord = 0;
    g_apply1 = g_apply0 = g_took2 = false;
    g_tooks = g_settled = 0;
    g_hostAlarm = -1;
    if (g_walk) coop::director::CancelBackgroundWalk(*g_walk);
    g_walk.reset();
}

}  // namespace coop::dev::prop_act_verb_drill::detail
