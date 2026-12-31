// coop/dev/mic_toy_drill.cpp -- see coop/dev/mic_toy_drill.h.

#include "coop/dev/mic_toy_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/dev/drill_peer.h"
#include "coop/dev/drill_props.h"
#include "coop/dev/drill_waits.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/mic_repeater_gate.h"
#include "coop/props/prop_drop_intent.h"
#include "coop/props/prop_save_data.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/actors/mic_repeater.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_player_verbs.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/save_refusal.h"
#include "ue_wrap/world/world_singleton.h"

#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <string>

namespace coop::dev::mic_toy_drill {
namespace {

namespace DM   = coop::dev::drill_marker;
namespace E    = ue_wrap::engine;
namespace Gate = coop::mic_repeater_gate::dev;
namespace MR   = ue_wrap::mic_repeater;
namespace R    = ue_wrap::reflection;
namespace RV   = coop::rig_verdict;
namespace SG   = ue_wrap::script_gate;
namespace SR   = ue_wrap::save_record;

constexpr const char* kTag = "mic-toy";
constexpr int kGuestSlot = 1;
constexpr uint8_t kActionStream = 13;
constexpr uint64_t kStepBoundMs = 120'000, kJoinBoundMs = 900'000;  // a bound says INVALID only
constexpr int kLookTicks = 30;                                       // the view follows the look before the drop

// The toy's own tick, and the graph its blueprint calls from inside: seeing both on a toy says its BeginPlay delay has
// passed and that a call made inside that blueprint is visible to the gate on this machine.
UE_FACT_FN(kRowTick, "mic_toy_drill", L"prop_micRepeater_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowGraph, "mic_toy_drill", L"prop_micRepeater_C", L"ExecuteUbergraph_prop_micRepeater", Declared);
constexpr int kTagTick = 0x4D540001, kTagGraph = 0x4D540002;  // 'MT'

// A marker is a word in the top byte and a value below it.
enum class Word : uint8_t {
    Ready = 1, Refused, Pressed, OwnRecord, Dropped, Checked, Stuck,  // the guest to the host
    Refuse = 20, Press, Record, Leave, Check, Ended,                  // the host to the guest
};

// ---- what this machine saw of each toy -------------------------------------------------------------------------

struct Toy {
    void* actor = nullptr;
    uint32_t starts = 0, ticks = 0, graph = 0;
};
Toy g_toys[32];
uint32_t g_starts = 0;  // every start the guard was asked about in this process

Toy* Of(void* actor) {
    for (Toy& t : g_toys) {
        if (!t.actor) t.actor = actor;
        if (t.actor == actor) return &t;
    }
    return nullptr;
}

void OnTickPost(const SG::Call& c) {
    if (Toy* const t = Of(c.object)) ++t->ticks;
}
void OnGraphPost(const SG::Call& c) {
    if (Toy* const t = Of(c.object)) ++t->graph;
}

// A toy taken up for an act, with what had been seen of it then.
struct Proof {
    ue_wrap::CachedObjRef toy;
    uint32_t ticks = 0, graph = 0;
};
void Mark(Proof& p, void* toy) {
    const Toy* const t = Of(toy);
    p.toy.Set(toy);
    p.ticks = t ? t->ticks : 0;
    p.graph = t ? t->graph : 0;
}
bool Proven(const Proof& p) {
    const Toy* const t = p.toy.Get() ? Of(p.toy.Get()) : nullptr;
    return t && t->ticks >= p.ticks + 2 && t->graph > p.graph;
}

// The toy's own record, and that the lane's watch was handed the call that made it.
bool RecordReaches(void* toy, SR::SaveRecord& rec) {
    const uint32_t before = Gate::RecordsSeen();
    return SR::CaptureRecord(toy, rec) && Gate::RecordsSeen() > before;
}
int RecordStreaming(const SR::SaveRecord& rec) {
    return rec.bools.size() > 1 && !rec.bools[1].empty() ? (rec.bools[1][0] != 0 ? 1 : 0) : -1;
}

coop::dev::DrillWaits g_waits{"MIC-TOY-DRILL"};

// The toy's class, loaded when no toy of this world has brought it.
void* ToyClass() {
    namespace CR = ue_wrap::class_resolve;
    return CR::ResolveClass(MR::kClassName, CR::AnyFamily(), CR::Load::Immediate).cls;
}

// Why this machine may not act yet; null when it may. The first reason never mends.
const char* NotReady() {
    if (!Gate::GuardLive()) return "the guard is not set, or the startStreaming watch is not live";
    if (!SG::IsEnabled()) return "the script gate is not running";
    if (!SG::NameWatchLive(kRowTick, kTagTick) || !SG::NameWatchLive(kRowGraph, kTagGraph))
        return "the drill's own watches are not live";
    void* const cls = ToyClass();
    if (!cls) return "the toy's class does not load";
    if (!R::FindDispatchFunctionCached(cls, L"startStreaming")) return "the toy's class declares no startStreaming";
    return nullptr;
}

uint32_t Token(Word word, uint32_t value) { return (static_cast<uint32_t>(word) << 24) | (value & 0xFFFFFFu); }

// ---- the host ----------------------------------------------------------------------------------------------------

enum class Step : uint8_t { Guest, Stage, Toys, Refused, Pressed, OwnRecord, Record, Left, Back, Checked, Over };
constexpr const char* kStepWaits[] = {
    "the guest", "the host's body", "the two toys' ids and key", "the guest's call outside a press", "the guest's press",
    "the guest's own record", "the guest's drop and its toy's birth here", "the guest's leaving", "the guest's return",
    "the guest's loaded copy", "nothing"};
static_assert(sizeof(kStepWaits) / sizeof(*kStepWaits) == static_cast<size_t>(Step::Over) + 1);
struct Host {
    Step step = Step::Guest;
    uint64_t since = 0;
    uint32_t read = 0;  // the guest's words read
    ue_wrap::CachedObjRef a, b, born;  // the pressed toy, the host's own streaming one, the first as the guest dropped it
    std::wstring keyA;
    bool dropped = false;
    const char* stood = nullptr;  // the red's first part that did not fail
};
Host h;

void Tell(coop::net::Session& s, Word word, uint32_t value) {
    DM::SendToSlot(s, kGuestSlot, DM::Tag::kMicToy, Token(word, value));
}

void Next(Step step) {
    h.step = step;
    h.since = ::GetTickCount64();
}

void RemoveToy(ue_wrap::CachedObjRef& toy) {
    if (void* const actor = toy.Get()) {
        MR::WriteStreaming(actor, false);
        E::DestroyActor(actor);
    }
    toy.Reset();
}

void End(coop::net::Session& s, RV::Outcome outcome, const char* why) {
    RV::Say(kTag, outcome, "%s", why);
    coop::prop_save_data::dev::SetLandObserver(nullptr);
    RemoveToy(h.born);
    RemoveToy(h.a);
    RemoveToy(h.b);
    Tell(s, Word::Ended, 0);
    h.step = Step::Over;
}

// The arm that judges the host's claim by itself: the guest's rules on the record are off, the rest of the rule is on.
bool ClaimAlone() { return Gate::RecordRuleOff() && !Gate::RuleOff(); }
constexpr const char* kNotSetUp = "the setup did not take: the guest's toy or its record does not say it streams";

// The guest's next word of kind `want`. A guest that says it cannot go on ends the run.
bool Heard(coop::net::Session& s, Word want, uint32_t& value) {
    while (h.read < DM::Count(DM::Tag::kMicToy)) {
        const uint32_t token = DM::TokenAt(DM::Tag::kMicToy, h.read++);
        const Word word = static_cast<Word>(token >> 24);
        value = token & 0xFFFFFFu;
        if (word == Word::Stuck) {
            End(s, RV::Outcome::Invalid, "the guest could not go on (its log says why)");
            return false;
        }
        if (word == want) return true;
    }
    return false;
}

uint32_t EidOf(void* actor) { return actor ? coop::element::Registry::Get().EidForActor(actor) : coop::element::kInvalidId; }

void OnLand(void* actor, const std::wstring& key) {
    if (key == h.keyA) h.born.Set(actor);
}

// The game's save switch, held off from before the first write to the end of the process.
bool SaveHeld() {
    void* const gm = ue_wrap::world_singleton::Gamemode();
    bool off = false;
    if (!gm || !ue_wrap::save_refusal::ReadDisableSave(gm, off)) return false;
    return off || ue_wrap::save_refusal::SetDisableSave(gm, true);
}

bool SpawnToys(void* me, void* cls) {
    ue_wrap::FVector at{};
    if (!E::TryGetActorLocation(me, at)) return false;
    void* a = nullptr;
    void* b = nullptr;
    namespace DP = coop::dev::drill_props;
    if (DP::DropOnFloor(me, cls, nullptr, at.X + 150.f, at.Y, at.Z + 50.f, 600.f, 50.f, 20.f, &a) != DP::Drop::Spawned)
        return false;
    h.a.Set(a);
    if (DP::DropOnFloor(me, cls, nullptr, at.X - 150.f, at.Y, at.Z + 50.f, 600.f, 50.f, 20.f, &b) != DP::Drop::Spawned)
        return false;
    h.b.Set(b);
    return true;
}

// A part's word, said as soon as it is known.
void Part(const char* name, bool held, const char* what) {
    UE_LOGI("[MIC-TOY-DRILL] part %s %s -- %s", name, held ? "PASS" : "FAIL", what);
}

// A part that a rule holds. In the red it is to fail, and the run goes on either way; without the red a failed part
// ends the run here. False when it has ended.
bool Judge(coop::net::Session& s, const char* name, bool held, const char* what) {
    Part(name, held, what);
    if (Gate::RuleOff()) {
        if (held && !h.stood) h.stood = name;
        return true;
    }
    if (held) return true;
    End(s, RV::Outcome::Fail, (std::string(name) + ": " + what).c_str());
    return false;
}

void HostTick(coop::net::Session& s) {
    if (h.step == Step::Over) return;
    if (!h.since) h.since = ::GetTickCount64();
    const bool joinStep = h.step == Step::Guest || h.step == Step::Back;
    if (::GetTickCount64() - h.since > (joinStep ? kJoinBoundMs : kStepBoundMs)) {
        const char* const why = NotReady();
        UE_LOGW("[MIC-TOY-DRILL] host: step %d never ended (%s)", static_cast<int>(h.step), why ? why : "ready");
        End(s, RV::Outcome::Invalid, "a step of the host never ended");
        return;
    }
    if (h.step > Step::Stage && !SaveHeld()) {
        End(s, RV::Outcome::Invalid, "the game's save switch could not be held off");
        return;
    }
    uint32_t value = 0;
    if (h.step != Step::Guest) g_waits.For(kStepWaits[static_cast<size_t>(h.step)]);
    switch (h.step) {
    case Step::Guest: {
        const char* why = coop::host_world_settle::Settled() ? NotReady() : "the host's world to settle";
        if (!why && !s.IsSlotWorldReady(kGuestSlot)) why = "the guest's world to be ready";
        if (why) {
            g_waits.For(why);
            return;
        }
        if (Heard(s, Word::Ready, value)) Next(Step::Stage);
        else if (h.step == Step::Guest) g_waits.For("the guest's ready word");
        return;
    }
    case Step::Stage: {
        void* const me = coop::players::Registry::Get().Local();
        if (!me) return;
        if (!SaveHeld()) {
            End(s, RV::Outcome::Invalid, "the game's save switch could not be held off");
            return;
        }
        if (!SpawnToys(me, ToyClass())) {
            End(s, RV::Outcome::Invalid, "the two toys could not be set down beside the host");
            return;
        }
        Next(Step::Toys);
        return;
    }
    case Step::Toys: {
        void* const a = h.a.Get();
        if (!a || !h.b.Get()) {
            End(s, RV::Outcome::Invalid, "a toy the host set down is gone");
            return;
        }
        if (EidOf(a) == coop::element::kInvalidId || EidOf(h.b.Get()) == coop::element::kInvalidId ||
            !coop::dev::drill_props::HasKey(a))
            return;
        SR::SaveRecord rec;
        if (!RecordReaches(a, rec) || RecordStreaming(rec) != 0) {
            End(s, RV::Outcome::Invalid, "a new toy's record did not reach the watch, or does not read false");
            return;
        }
        h.keyA = ue_wrap::prop::GetInteractableKeyString(a);
        Tell(s, Word::Refuse, EidOf(a));
        Next(Step::Refused);
        return;
    }
    case Step::Refused:
        if (!Heard(s, Word::Refused, value)) return;
        if (!Judge(s, "refuse", value == 0, value == 0 ? "a call outside a press does not reach the capture"
                                                       : "a call outside a press reached the capture"))
            return;
        if (!h.a.Get()) {
            End(s, RV::Outcome::Invalid, "the pressed toy is gone");
            return;
        }
        Tell(s, Word::Press, EidOf(h.a.Get()));
        Next(Step::Pressed);
        return;
    case Step::Pressed:
        if (!Heard(s, Word::Pressed, value)) return;
        Part("press", value >= 1, value >= 1 ? "an own press reaches the capture" : "the guest's own press was refused");
        if (value < 1) {
            End(s, RV::Outcome::Fail, "press: the guest's own press did not reach the capture");
            return;
        }
        if (!h.a.Get()) {
            End(s, RV::Outcome::Invalid, "the pressed toy is gone");
            return;
        }
        coop::prop_save_data::dev::SetLandObserver(&OnLand);
        Tell(s, Word::Record, EidOf(h.a.Get()));
        Next(Step::OwnRecord);
        return;
    case Step::OwnRecord:
        if (!Heard(s, Word::OwnRecord, value)) return;
        if (ClaimAlone()) {
            if (value != 1) {
                End(s, RV::Outcome::Invalid, kNotSetUp);
                return;
            }
            UE_LOGI("[MIC-TOY-DRILL] host: the guest's record says its toy streams, as this arm sets it up");
        } else if (!Judge(s, "own-record", value == 0,
                          value == 0 ? "the guest's record of a toy set streaming reads false"
                                     : "the guest's record of a toy set streaming reads true")) {
            return;
        }
        Next(Step::Record);
        return;
    case Step::Record: {
        if (Heard(s, Word::Dropped, value)) {
            h.dropped = true;
            UE_LOGI("[MIC-TOY-DRILL] host: the guest dropped its toy, which reads isStreaming=%u there", value);
            if (ClaimAlone() && value != 1) {  // its record said the same: the claim would have nothing to keep out
                End(s, RV::Outcome::Invalid, kNotSetUp);
                return;
            }
        }
        if (h.step != Step::Record || !h.dropped || !h.born.Get()) return;
        void* const born = h.born.Get();
        bool own = false;
        SR::SaveRecord rec;
        if (!MR::ReadStreaming(born, own) || !RecordReaches(born, rec) || RecordStreaming(rec) < 0) {
            End(s, RV::Outcome::Invalid, "the host's copy of the dropped toy does not read");
            return;
        }
        const bool held = !own && RecordStreaming(rec) == 0;
        if (!Judge(s, "record", held, held ? "the host's copy and its record read false"
                                           : "the host's copy or its record reads true"))
            return;
        if (ClaimAlone()) {
            End(s, RV::Outcome::Pass, "the host keeps its own value against a record that says its toy streams");
            return;
        }
        coop::prop_save_data::dev::SetLandObserver(nullptr);
        MR::WriteStreaming(born, false);  // the joiner's world has one streaming toy: the host's own

        void* const b = h.b.Get();
        SR::SaveRecord mine;
        if (!b || !MR::WriteStreaming(b, true) || !RecordReaches(b, mine)) {
            End(s, RV::Outcome::Invalid, "the host's own toy could not be set streaming and read");
            return;
        }
        if (RecordStreaming(mine) != 1) {  // no rule runs on a host: the red cannot be measured past this
            Part("join", false, "the host's own record does not say its toy streams");
            End(s, Gate::RuleOff() ? RV::Outcome::Invalid : RV::Outcome::Fail,
                "join: the host's own record lost its own value");
            return;
        }
        Tell(s, Word::Leave, 0);
        Next(Step::Left);
        return;
    }
    case Step::Left:
        if (s.IsSlotConnected(kGuestSlot)) return;
        UE_LOGI("[MIC-TOY-DRILL] host: the guest left");
        Next(Step::Back);
        return;
    case Step::Back:
        if (!s.IsSlotWorldReady(kGuestSlot) || !Heard(s, Word::Ready, value)) return;
        if (EidOf(h.b.Get()) == coop::element::kInvalidId) {
            End(s, RV::Outcome::Invalid, "the host's streaming toy is gone or unbound at the rejoin");
            return;
        }
        Tell(s, Word::Check, EidOf(h.b.Get()));
        Next(Step::Checked);
        return;
    case Step::Checked: {
        if (!Heard(s, Word::Checked, value)) return;
        const bool reads = (value & 1u) != 0;
        const uint32_t starts = value >> 8;
        const bool held = !reads && starts == 0;
        UE_LOGI("[MIC-TOY-DRILL] host: the rejoined guest's copy reads isStreaming=%d and %u start(s) reached the capture "
                "there", reads ? 1 : 0, starts);
        if (!Judge(s, "join", held, held ? "the loaded copy reads false and nothing started it"
                                         : "the loaded copy reads true or a start reached the capture"))
            return;
        if (!Gate::RuleOff())
            End(s, RV::Outcome::Pass,
                "a call outside a press is refused and an own press is not; the host and the joiner keep their own value");
        else if (h.stood)
            End(s, RV::Outcome::Invalid, (std::string("the red did not fail part ") + h.stood).c_str());
        else
            End(s, RV::Outcome::Fail, "every red was seen (refuse, own-record, record, join)");
        return;
    }
    case Step::Over:
        return;
    }
}

// ---- the guest ---------------------------------------------------------------------------------------------------

struct Guest {
    bool ready = false, done = false;
    uint32_t read = 0;  // the host's words done
    uint64_t since = 0;
    int sub = 0, looked = 0;
    uint32_t intents = 0, unpressed = 0;  // unpressed: the starts of its copy that the call outside a press left
    Proof proof;
    ue_wrap::CachedObjRef born;
};
Guest g;

void Say(coop::net::Session& s, Word word, uint32_t value) { DM::Send(s, DM::Tag::kMicToy, Token(word, value)); }

void Stuck(coop::net::Session& s, const char* why) {
    UE_LOGW("[MIC-TOY-DRILL] guest: cannot go on -- %s", why);
    Say(s, Word::Stuck, 0);
    g.done = true;
}

// The copy of the host's toy `eid`, once it has ticked here since it was first found. Null while it has not.
void* Copy(uint32_t eid) {
    void* const toy = coop::element::LivePropActor(eid);
    if (!toy || !MR::Is(toy)) {
        g_waits.For("the copy of the host's toy");
        return nullptr;
    }
    if (g.proof.toy.Get() != toy) Mark(g.proof, toy);
    if (Proven(g.proof)) return toy;
    g_waits.For("the copy's own ticks");
    return nullptr;
}

// The guest's call of `startStreaming` on its copy, outside any press: what the rule refuses. True once said. The body
// runs only past the guard's watch, asked about in the tick of the call; the copy's record says that a reflected call
// on it reaches the gate.
bool CallOutsidePress(coop::net::Session& s, uint32_t eid) {
    void* const toy = Copy(eid);
    if (!toy) return false;
    SR::SaveRecord rec;
    if (!RecordReaches(toy, rec)) {
        Stuck(s, "the copy's record did not reach the watch");
        return false;
    }
    const Toy* const seen = Of(toy);
    if (!seen || seen->starts != 0) {
        Stuck(s, "a start reached the capture before any call");
        return false;
    }
    if (!Gate::GuardLive() || !SG::IsEnabled()) {
        Stuck(s, "the guard is not live");
        return false;
    }
    if (!MR::CallStartStreaming(toy)) {
        Stuck(s, "startStreaming did not run");
        return false;
    }
    g.unpressed = seen->starts;
    UE_LOGI("[MIC-TOY-DRILL] guest: called startStreaming outside a press; %u start(s) reached the capture", seen->starts);
    Say(s, Word::Refused, seen->starts);
    return true;
}

// The guest's own press of the stream button on its copy. True once said.
bool Press(coop::net::Session& s, void* me, uint32_t eid) {
    void* const toy = Copy(eid);
    if (!toy) return false;
    SR::SaveRecord rec;
    ue_wrap::FVector at{};
    void* const root = E::RootComponentOf(toy);
    if (!RecordReaches(toy, rec) || !root || !E::TryGetActorLocation(toy, at)) {
        Stuck(s, "the copy's record did not reach the watch, or its root does not read");
        return false;
    }
    const Toy* const seen = Of(toy);
    if (!seen || seen->starts != g.unpressed) {
        Stuck(s, "a start reached the capture between the call and the press");
        return false;
    }
    if (!ue_wrap::prop_use::CallActionOptionIndex(toy, me, root, at, kActionStream, root)) {
        Stuck(s, "the press did not run");
        return false;
    }
    const uint32_t pressed = seen->starts - g.unpressed;
    UE_LOGI("[MIC-TOY-DRILL] guest: pressed the stream button; %u start(s) reached the capture", pressed);
    Say(s, Word::Pressed, pressed);
    return true;
}

// The copy set streaming, taken into the hand and dropped: the route on which a guest authors a prop's record.
bool TakeAndDrop(coop::net::Session& s, void* me, uint32_t eid) {
    E::MainPlayerGrabState hand{};
    switch (g.sub) {
    case 0: {
        void* const toy = Copy(eid);
        bool reads = false, collected = false;
        if (!toy) return false;
        if (!MR::WriteStreaming(toy, true) || !MR::ReadStreaming(toy, reads) || !reads) {
            Stuck(s, "the copy could not be set streaming");
            return false;
        }
        SR::SaveRecord rec;
        if (!RecordReaches(toy, rec) || RecordStreaming(rec) < 0) {
            Stuck(s, "the copy set streaming has no record that reads");
            return false;
        }
        Say(s, Word::OwnRecord, static_cast<uint32_t>(RecordStreaming(rec)));
        g.intents = coop::prop_drop_intent::dev::IntentsSent();
        if (!E::CallMainPlayerHoldObject(me, toy, collected)) {
            Stuck(s, "Hold Object did not run");
            return false;
        }
        g.sub = 1;  // the take is the host's to grant: the hand fills when it has
        return false;
    }
    case 1: {
        if (!E::ReadMainPlayerGrabState(me, hand) || !hand.holdingActor || !MR::Is(hand.holdingActor)) return false;
        void* const controller = E::GetController(me);
        if (!controller) return false;
        ue_wrap::FRotator view = E::GetControlRotation(controller);
        view.Pitch = -60.f;
        E::SetControlRotation(controller, view);
        g.looked = 0;
        g.sub = 2;
        return false;
    }
    case 2: {
        if (++g.looked < kLookTicks || coop::prop_drop_intent::DropWouldBeSuppressed()) return false;
        if (!E::InvokeMainPlayerSimulateDrop(me, /*dontWakeup=*/false, /*place=*/true, /*dontCollect=*/true)) {
            Stuck(s, "the drop did not run");
            return false;
        }
        void* const born = E::ReadMainPlayerDroppedItem(me);
        if (!born || !MR::Is(born)) {
            Stuck(s, "the drop put no toy into the world");
            return false;
        }
        g.born.Set(born);
        g.sub = 3;
        return false;
    }
    default: {
        if (coop::prop_drop_intent::dev::IntentsSent() <= g.intents) return false;  // the intent and its record are out
        bool reads = false;
        if (!g.born.Get() || !MR::ReadStreaming(g.born.Get(), reads)) {
            Stuck(s, "the dropped toy does not read");
            return false;
        }
        Say(s, Word::Dropped, reads ? 1u : 0u);
        return true;
    }
    }
}

// The rejoined guest's copy of the host's streaming toy, and what reached the capture since this process began.
bool CheckJoin(coop::net::Session& s, uint32_t eid) {
    void* const toy = Copy(eid);
    if (!toy) return false;
    SR::SaveRecord rec;
    bool reads = false;
    if (!RecordReaches(toy, rec) || !MR::ReadStreaming(toy, reads)) {
        Stuck(s, "the loaded copy does not read, or its record did not reach the watch");
        return false;
    }
    const uint32_t starts = (std::min)(g_starts, 0xFFFFu);
    UE_LOGI("[MIC-TOY-DRILL] guest: the loaded copy reads isStreaming=%d; %u start(s) reached the capture since boot",
            reads ? 1 : 0, starts);
    Say(s, Word::Checked, (starts << 8) | (reads ? 1u : 0u));
    return true;
}

void GuestTick(coop::net::Session& s) {
    void* const me = coop::players::Registry::Get().Local();
    if (g.done) return;
    if (!me || !coop::dev::drill_peer::ClientSettled()) {
        g_waits.For("this guest's body and world to settle");
        return;
    }
    if (!g.since) g.since = ::GetTickCount64();
    if (!g.ready) {
        if (!Gate::GuardLive()) {  // never mends: the host, told, says the verdict
            Stuck(s, "the guard is not set, or the startStreaming watch is not live");
            return;
        }
        if (const char* const why = NotReady()) {
            g_waits.For(why);
            if (::GetTickCount64() - g.since > kStepBoundMs) Stuck(s, why);
            return;
        }
        g.ready = true;
        g.since = ::GetTickCount64();
        Say(s, Word::Ready, 0);
    }
    if (g.read >= DM::Count(DM::Tag::kMicToy)) {
        g_waits.For("the host's next word");
        g.since = ::GetTickCount64();  // the host's turn: its bounds are its own
        return;
    }
    const uint32_t token = DM::TokenAt(DM::Tag::kMicToy, g.read);
    const uint32_t value = token & 0xFFFFFFu;
    bool done = false;
    switch (static_cast<Word>(token >> 24)) {
    case Word::Refuse: done = CallOutsidePress(s, value); break;
    case Word::Press: done = Press(s, me, value); break;
    case Word::Record: done = TakeAndDrop(s, me, value); break;
    case Word::Check: done = CheckJoin(s, value); break;
    case Word::Leave:
        UE_LOGI("[MIC-TOY-DRILL] guest leaves for the rejoin");
        coop::dev::drill_peer::LeaveForRejoin("mic toy drill: life 1 leaves for the rejoin");
        g.done = true;
        return;
    default:
        g.done = true;
        return;
    }
    if (done) {
        ++g.read;
        g.since = ::GetTickCount64();
        g.sub = 0;
        return;
    }
    // The take, the look and the drop's intent; Copy says its own reasons.
    if (!g.done && g.sub > 0 && g_waits.For("the take and drop of the toy"))
        UE_LOGI("[MIC-TOY-DRILL] guest: the take and drop stand at sub %d", g.sub);
    if (!g.done && ::GetTickCount64() - g.since > kStepBoundMs) {
        Stuck(s, "an act never ended");
    }
}

}  // namespace

bool IsEnabled() {
    static const bool on = coop::config::ResolveFlag(coop::config_registry::rows::mic_toy_drill);
    return on;
}

bool StopStart(void* toy) {
    ++g_starts;
    if (Toy* const t = Of(toy)) ++t->starts;
    return true;
}

void Arm() {
    if (!IsEnabled()) return;
    DM::Enable();
    coop::mic_repeater_gate::Install();  // sets the guard, then registers the lane's watches
    SG::Acquire("the mic toy drill");    // held for the process: an unheld gate asks no watch
    const bool watched = SG::WatchName(kRowTick, kTagTick, nullptr, &OnTickPost) &&
                         SG::WatchName(kRowGraph, kTagGraph, nullptr, &OnGraphPost);
    UE_LOGI("[MIC-TOY-DRILL] armed: guard %s, drill watches %s%s%s", Gate::GuardLive() ? "live" : "NOT live",
            watched ? "registered" : "REFUSED", Gate::RuleOff() ? ", rule off (red)" : "",
            Gate::RecordRuleOff() ? ", record rules off" : "");
}

void Tick(coop::net::Session* session) {
    if (!IsEnabled() || !session || !session->running()) return;
    if (session->role() == coop::net::Role::Host) HostTick(*session);
    else if (session->connected()) GuestTick(*session);
}

}  // namespace coop::dev::mic_toy_drill
