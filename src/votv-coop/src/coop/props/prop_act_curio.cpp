// coop/props/prop_act_curio.cpp -- the curios (family 33 of prop_act's registry, state kind 16): six props whose look the
// host keeps, and the client verbs on them the host runs. See coop/props/prop_act_curio.h. The wasp nest, the arir crate's
// alarm, the arir lamp, the rune and the dodecahedron are upstream's (its WaspNest, Crate, Rune and Dodec families and the
// switch's lamp kind).
//
// 0.9.0n. An obelisk wakes for a body's step into its walk box, and a hook's pull past 350 frees it; a sky piece's action 4 captures,
// a water toy's starts its flight, a sauce upside down pours a drop at a time. A varg lit
// turns to coal and back in water; a furfur altar takes its two pieces and wakes. Each ran on
// the machine that touched it. Now a client's verb is cancelled and asked (Apply::HostRun): the host runs it on its copy for the
// asker's body, inside its feedback scope. A client's copy runs none of the host's own bodies (a sauce's pour, a varg's change,
// the altar's slots), nor an obelisk's waking: the host's own copy wakes at the overlap of every player's body (its puppet's too), and
// its end, the hum, is told. The host's bodies that move the state are watched and tell it (coop/props/prop_act_state); a joiner takes
// it in the snapshot. The state is six bytes (prop_act_kit): the prop's place in kClasses, its flags, a value.
// Ported from Ghezra/Multivoid's prop verb lane (#312-#349), whose 250 ms host sweep these watches replace.

#include "coop/props/prop_act_curio.h"

#include "prop_act_kit.h"  // co-located private header

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/element/intent_authority.h"
#include "coop/element/registry.h"
#include "coop/items/hook_sync.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_judge.h"
#include "coop/props/prop_act_request.h"
#include "coop/props/prop_act_run.h"
#include "coop/props/prop_act_state.h"

#include "ue_wrap/actors/hook.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <cmath>
#include <cstdint>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace coop::prop_act_curio {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace sg = ue_wrap::script_gate;
namespace RQ = coop::prop_act_request;
namespace PF = coop::prop_act_families;
namespace CR = ue_wrap::class_resolve;
namespace K  = coop::prop_act_kit;
namespace RU = coop::prop_act_run;
namespace CC = ue_wrap::component_calls;
using coop::prop_act_host::Tally;

UE_FACT_FN(kRowObeliskWalk, "prop_act_curio", L"prop_obelisk_C",
           L"BndEvt__obelisk_walk_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature", Declared);
UE_FACT_FN(kRowObeliskHook, "prop_act_curio", L"prop_obelisk_C", L"hookTension", Declared);
// The waking's own body runs on in the obelisk's ubergraph: the walk box's overlap shuts the box and starts Delay(10), whose resume
// (entry 15) turns the hum on, and nothing but this graph call says so.
UE_FACT_FN(kRowObeliskGraph, "prop_act_curio", L"prop_obelisk_C", L"ExecuteUbergraph_prop_obelisk", Declared);
UE_FACT_FN(kRowSkyUse, "prop_act_curio", L"prop_skypiece_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowToyUse, "prop_act_curio", L"prop_watoy_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowToyStart, "prop_act_curio", L"prop_watoy_C", L"Activate", Declared);
// The toy's tick runs only while it flies (its Activate enables it, its last tick disables it): its end is told there.
UE_FACT_FN(kRowToyTick, "prop_act_curio", L"prop_watoy_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowSauceTick, "prop_act_curio", L"prop_sauce_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowVargCoal, "prop_act_curio", L"prop_varg_C",
           L"BndEvt__prop_varg_joleMonkeMode_K2Node_ComponentBoundEvent_0_OnAudioFinished__DelegateSignature", Declared);
UE_FACT_FN(kRowVargWater, "prop_act_curio", L"prop_varg_C", L"enteredTheWater", Declared);
UE_FACT_FN(kRowFurSlot1, "prop_act_curio", L"prop_furfurPAltar_C",
           L"BndEvt__prop_furfurPAltar_1_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature", Declared);
UE_FACT_FN(kRowFurSlot2, "prop_act_curio", L"prop_furfurPAltar_C",
           L"BndEvt__prop_furfurPAltar_2_K2Node_ComponentBoundEvent_1_ComponentBeginOverlapSignature__DelegateSignature", Declared);
UE_FACT_FN(kRowFurTick, "prop_act_curio", L"prop_furfurPAltar_C", L"ReceiveTick", Declared);
constexpr int kTagBase = 0x504D4300;   // "PMC" + the watch's place

// The classes of the state, in the order a prop's kind byte names them.
enum Kind : uint8_t { kObelisk, kSky, kToy, kSauce, kVarg, kFur, kKinds };
constexpr const wchar_t* kClasses[] = {L"prop_obelisk_C", L"prop_skypiece_C", L"prop_watoy_C", L"prop_sauce_C",
                                       L"prop_varg_C", L"prop_furfurPAltar_C", nullptr};
// The ops a client asks (verb[0]), each of one kind; none takes an argument.
enum Op : uint8_t { kOpPull = 1, kOpSky, kOpToy, kOpEnd };
constexpr Kind kOpKind[] = {kKinds, kObelisk, kSky, kToy};
constexpr const char* kOpName[] = {"", "obelisk pull", "sky piece capture", "water toy start"};

constexpr uint8_t kActUse = 4;
constexpr uint8_t kOn = 1;                            // the one flag of a toy, a varg
constexpr uint8_t kAwake = 1, kLoose = 2;             // an obelisk
constexpr uint8_t kFurHas1 = 1, kFurHas2 = 2, kFurActive = 4;
constexpr float kPullTension = 350.f;                 // a hook's pull past this frees an obelisk
constexpr uint64_t kPullRetryMs = 500;                // a refused pull is asked again no sooner than this (a pace, not a verdict)
// Each verb's own reach, from the asker's body to the prop's bounds as every family's reachUU is read (the authority adds its pose slack
// to each): hook_C's maxDist for the pull and the use trace's 400 for the presses. The family's reachUU is the widest of them (the
// pull's); the judge holds the presses to their own.
constexpr float kPullReachUU = 500.f;
constexpr float kPressReachUU = 400.f;
constexpr int32_t kMaxDrops = 0xFFFF;                 // a sauce's drops (64 in a full one; a pour that hits nothing counts below 0), bounded for the receive check
constexpr uint64_t kFlashMs = 2000;                   // a woken furfur altar's light shows this long
constexpr const char* kDead = "a client's verb on a curio runs on its own copy alone, unasked, and the copies diverge";
constexpr const char* kTellDead = "a curio's own change on the host is told to no client, and a joiner's copy keeps the class default";
constexpr const char* kGateDead = "a client's copy of a curio runs a body that is the host's, and its copy goes its own way";

bool AskOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_act_port_ask_off);
    return s;
}
bool TellOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_act_port_tell_off);
    return s;
}
bool GateOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_act_port_gate_off);
    return s;
}
bool CancelOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_act_curio_cancel_off);
    return s;
}

uint32_t EidOf(void* prop) {
    const EL::ElementId eid = EL::Registry::Get().EidForActor(prop);
    return eid == EL::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}
int KindOf(void* o) { return K::KindIndex(o, kClasses); }
// The component `name` of `o` is active (UActorComponent::bIsActive); false for none.
bool CompActive(void* o, const wchar_t* name) {
    bool active = false;
    return CC::IsActive(K::Comp(o, name), active) && active;
}

// ---- what each side keeps ----

std::unordered_set<uint32_t> g_loose;              // HOST: obelisks a hook freed; CLIENT: the ones it let go
// CLIENT: each obelisk whose pull it asked. An ask asked and not answered, or granted, is asked no more; a refused one (or an ask not
// sent) is asked again at most once per kPullRetryMs, and at once when the host's next state of that obelisk arrives.
struct PullAsk {
    bool refused = false;
    uint64_t retryAt = 0;
};
std::unordered_map<uint32_t, PullAsk> g_pullAsks;
std::unordered_map<uint32_t, uint8_t> g_captures;  // HOST: each sky piece's captures; CLIENT: the count it last showed
std::unordered_map<uint32_t, bool> g_toyTold;      // CLIENT: each water toy's flight as the host told it
std::unordered_map<uint32_t, bool> g_toyFlying;    // HOST: each water toy's flight as its last told transition left it
struct Rest {
    int walk;          // the walk sphere's collision as the copy stood before a waking was written onto it (-1: unread)
    bool billboard;    // and the billboard's visibility
};
std::unordered_map<uint32_t, Rest> g_rest;         // CLIENT: what a woken copy goes back to when the host's word is asleep
void* g_applying = nullptr;                        // CLIENT: the copy a host's state is written onto; its own bodies run
struct Deadline {
    ue_wrap::CachedObjRef prop;
    uint64_t at;
};
std::vector<Deadline> g_flashes;   // CLIENT: a woken furfur altar's light, while it shows

// ---- the state ----

bool ReadKv(void* prop, K::Kv& kv) {
    const int kind = KindOf(prop);
    if (kind < 0) return false;
    kv = K::Kv{static_cast<uint8_t>(kind), 0, 0};
    switch (kind) {
    case kObelisk:
        kv.flags = static_cast<uint8_t>((CompActive(prop, L"obelisk_loop") ? kAwake : 0) | (g_loose.count(EidOf(prop)) ? kLoose : 0));
        return true;
    case kSky: {
        const auto it = g_captures.find(EidOf(prop));
        kv.flags = it == g_captures.end() ? 0 : it->second;
        return true;
    }
    case kToy: {
        // The host's flight is its zero-g component; a client's copy flies none (its flight is the host's motion): its whirr is
        // the flag the host told it.
        const auto it = g_toyTold.find(EidOf(prop));
        kv.flags = K::IsHost() ? (K::Comp(prop, L"a") ? kOn : 0) : (it != g_toyTold.end() && it->second ? kOn : 0);
        return true;
    }
    case kSauce: {
        // Each drop is told as it goes: the count's low byte is the change, the count itself the value.
        const int32_t* const d = K::IntAt(prop, L"drops");
        kv.value = d ? *d : 0;
        kv.flags = static_cast<uint8_t>(kv.value & 0xFF);
        return true;
    }
    case kVarg:  kv.flags = K::PropNameIs(prop, L"coal") ? kOn : 0; return true;
    case kFur:
        kv.flags = static_cast<uint8_t>((K::GetBool(prop, L"has_1") ? kFurHas1 : 0) | (K::GetBool(prop, L"has_2") ? kFurHas2 : 0) |
                                        (K::GetBool(prop, L"activated") ? kFurActive : 0));
        return true;
    default: return false;
    }
}

bool Read(void* prop, uint8_t* buf, uint8_t& len) {
    K::Kv kv;
    if (!ReadKv(prop, kv)) return false;
    K::Pack(kv, buf, len);
    return true;
}

bool Valid(const uint8_t* buf, uint8_t len) {
    K::Kv kv;
    if (!K::Unpack(buf, len, kv) || kv.kind >= kKinds) return false;
    switch (kv.kind) {
    case kObelisk: return kv.flags <= (kAwake | kLoose) && kv.value == 0;
    case kSky:     return kv.value == 0;   // its captures, as a byte counts them
    case kSauce:   return kv.value >= -kMaxDrops && kv.value <= kMaxDrops && kv.flags == static_cast<uint8_t>(kv.value & 0xFF);
    case kFur:     return kv.flags <= (kFurHas1 | kFurHas2 | kFurActive) && kv.value == 0;
    default:       return kv.flags <= kOn && kv.value == 0;
    }
}

uint64_t Signature(const uint8_t* buf, uint8_t len) { return K::Signature(buf, len, true); }

bool SetWalk(void* prop, uint8_t collision) {
    void* const w = K::Comp(prop, L"walk");
    ue_wrap::ParamFrame f(w ? R::FindDispatchFunctionCached(R::ClassOf(w), L"SetCollisionEnabled") : nullptr);
    return f.valid() && f.Set<uint8_t>(L"NewType", collision) && ue_wrap::Call(w, f);
}

// CLIENT: an obelisk freed by the host's pull, as its hookTension's body leaves it (the body itself needs a hook this copy has no
// tension of): a loose prop, its hum and its glow put out, and the thud it plays (Label_523 of its graph; a joiner's snapshot plays none).
void Loosen(void* o, bool play) {
    CC::CallParamlessNamed(o, L"setPropProps");
    CC::CallParamlessNamed(K::Comp(o, L"obelisk_loop"), L"Deactivate");
    CC::CallParamlessNamed(K::Comp(o, L"obelisk_on"), L"Deactivate");
    K::SetVisible(o, L"billboard", false);
    if (play) K::PlayAt(o, L"dirt_impact_Cue");
}

// The walk sphere's collision as the class leaves a fresh copy: its default component's, read through reflection (-1 when it does not
// read). The world obelisk's own spawner turns the sphere on after a copy is born (obelisk_C, SetCollisionEnabled(1) on the finished
// prop), so a fresh prop's sphere is off and no number is assumed here.
int ClassDefaultWalk() {
    void* const cdo = R::FindClassDefaultObject(kClasses[kObelisk]);
    void* const walk = cdo ? K::Comp(cdo, L"walk") : nullptr;
    return walk ? E::GetComponentCollisionEnabled(walk) : -1;
}

// CLIENT: the obelisk's waking written both ways. Awake: the walk sphere shut, the hum on, the billboard shown, as the waking's body
// leaves them. Asleep: what the copy stood at before it was woken (read once, when the first waking was written, else the class's
// default), as the host's word is that it is not woken (the copy never runs the body itself).
void WriteAwake(void* prop, bool awake) {
    const uint32_t eid = EidOf(prop);
    void* const walk = K::Comp(prop, L"walk");
    if (awake) {
        if (g_rest.find(eid) == g_rest.end()) {
            const int was = walk ? E::GetComponentCollisionEnabled(walk) : -1;
            g_rest[eid] = Rest{was >= 0 ? was : ClassDefaultWalk(), K::CompVisible(prop, L"billboard")};
        }
        SetWalk(prop, 0);
        CC::Activate(K::Comp(prop, L"obelisk_loop"));
        CC::Activate(K::Comp(prop, L"obelisk_on"));
        K::SetVisible(prop, L"billboard", true);
        return;
    }
    const auto it = g_rest.find(eid);
    const int restWalk = it != g_rest.end() ? it->second.walk : ClassDefaultWalk();
    if (restWalk >= 0) SetWalk(prop, static_cast<uint8_t>(restWalk));   // unread: the sphere is left as it stands, no number is guessed
    CC::CallParamlessNamed(K::Comp(prop, L"obelisk_loop"), L"Deactivate");
    CC::CallParamlessNamed(K::Comp(prop, L"obelisk_on"), L"Deactivate");
    if (it != g_rest.end()) K::SetVisible(prop, L"billboard", it->second.billboard);
}

void WriteSlots(void* prop, uint8_t flags, bool join) {
    // The host's slots, each shut to its piece once taken (the pieces' places cross as props), and its waking.
    const bool was = K::GetBool(prop, L"activated");
    for (int k = 0; k < 2; ++k) {
        const wchar_t* const has = k ? L"has_2" : L"has_1";
        const bool on = (flags & (1 << k)) != 0;
        if (!K::HasBool(prop, has) || K::GetBool(prop, has) == on) continue;
        K::SetBool(prop, has, on);
        if (void* const slot = K::Comp(prop, k ? L"2" : L"1")) {
            ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(slot), L"SetCollisionEnabled"));
            if (f.valid() && f.Set<uint8_t>(L"NewType", 1)) ue_wrap::Call(slot, f);
        }
    }
    K::SetBool(prop, L"activated", (flags & kFurActive) != 0);
    if ((flags & kFurActive) && !was && !join) {
        K::SetVisible(prop, L"pointlight", true);
        g_flashes.push_back({ue_wrap::CachedObjRef{}, coop::net::NowMs() + kFlashMs});
        g_flashes.back().prop.Set(prop);
        K::Play2D(prop, L"halloweenAmb_8", 2.f, 0.9f);
    }
}

// CLIENT: the host's state onto this copy, its own presentation run. `join`: a joiner's snapshot, which plays no transition.
bool Write(void* prop, const uint8_t* buf, uint8_t len, bool join) {
    K::Kv kv;
    if (!K::Unpack(buf, len, kv) || static_cast<int>(kv.kind) != KindOf(prop)) return false;
    const bool on = (kv.flags & kOn) != 0;
    const uint32_t eid = EidOf(prop);
    g_applying = prop;
    switch (kv.kind) {
    case kObelisk:
        // The host's next state of an obelisk lifts the wait of a refused pull (it may be asked again at once).
        if (const auto it = g_pullAsks.find(eid); it != g_pullAsks.end() && it->second.refused) g_pullAsks.erase(it);
        if (kv.flags & kLoose) {
            if (g_loose.insert(eid).second) Loosen(prop, !join);
        } else if (((kv.flags & kAwake) != 0) != CompActive(prop, L"obelisk_loop")) {
            WriteAwake(prop, (kv.flags & kAwake) != 0);
        }
        break;
    case kSky: {
        // A capture of the host's count; a joiner's snapshot only takes the count.
        const auto it = g_captures.find(eid);
        const bool fresh = !join && (it == g_captures.end() ? kv.flags != 0 : it->second != kv.flags);
        g_captures[eid] = kv.flags;
        if (fresh) CC::CallParamlessNamed(prop, L"Capture");
        break;
    }
    case kToy: {
        // The host's toy flies: its whirr here (its flight is the prop's motion).
        g_toyTold[eid] = on;
        void* const a = K::Comp(prop, L"audio");
        ue_wrap::ParamFrame f(a ? R::FindDispatchFunctionCached(R::ClassOf(a), on ? L"SetActive" : L"Deactivate") : nullptr);
        if (f.valid()) {
            if (on) {
                f.Set<bool>(L"bNewActive", true);
                f.Set<bool>(L"bReset", true);
            }
            ue_wrap::Call(a, f);
        }
        break;
    }
    case kSauce: {
        // The host's pour: its count, and its pour's sound for each drop gone. Drops only go: a count above this copy's is older.
        int32_t* const d = K::IntAt(prop, L"drops");
        if (!d || kv.value > *d) break;
        const bool poured = kv.value < *d;
        *d = kv.value;
        if (poured && !join) CC::CallParamlessNamed(K::Comp(prop, L"audio"), L"Play");
        break;
    }
    case kVarg:
        // The host's name on this copy, and its init for the look that follows it.
        if (K::PropNameIs(prop, L"coal") != on) {
            static R::InstanceOffset s_name(L"name");
            const int32_t off = s_name.Of(prop);
            if (off >= 0) {
                *reinterpret_cast<R::FName*>(static_cast<char*>(prop) + off) =
                    ue_wrap::fname_utils::StringToFName(on ? L"coal" : L"varg");
                CC::CallParamlessNamed(prop, L"init");
            }
        }
        break;
    case kFur: WriteSlots(prop, kv.flags, join); break;
    default: break;
    }
    g_applying = nullptr;
    return true;
}

// ---- the client's half ----

// A pull refused (or not sent) waits out the retry pace; the host's next state of the obelisk lifts the wait (Write).
void PullRefused(uint32_t eid) {
    PullAsk& a = g_pullAsks[eid];
    a.refused = true;
    a.retryAt = N::NowMs() + kPullRetryMs;
}

// CLIENT: the verb on a shared copy is asked of the host and cancelled here, whether or not the ask was sent (a refused ask is the
// host's refusal, never a verb that runs on this copy); the red lets it run on this copy, unasked. Every caller has tested the
// target is a shared element (ClientOwn).
sg::Verdict AskHost(void* prop, uint8_t op) {
    if (AskOff()) return sg::Verdict::Run;
    const bool ok = K::Ask(prop, EL::ElementType::Prop, N::PropActFamily::Curio, op);
    UE_LOGI("prop_act_curio: CLIENT %s of eid %u asked of the host (ok=%d)", kOpName[op], EidOf(prop), ok ? 1 : 0);
    if (!ok && op == kOpPull) PullRefused(EidOf(prop));
    return sg::Verdict::Cancel;
}

// A refused answer lets the pull be asked again at the retry pace (a granted one's answer is the host's state).
void OnReply(uint32_t eid, const PF::Verb& verb, bool granted) {
    K::OnReply(eid, verb, granted);
    if (!granted && static_cast<uint8_t>(verb[0]) == kOpPull) PullRefused(eid);
}

// Whether a call is a client's own on a shared copy (not the host's state being written, not a replay of ours).
bool ClientOwn(const sg::Call& c) {
    EL::ElementId eid = EL::kInvalidId;
    return K::IsClient() && c.object && c.object != g_applying && PF::SharedTarget(c.object, EL::ElementType::Prop, eid);
}

// The host's own sky piece capture is counted; a client's sky piece and toy are asked.
sg::Verdict PreUse(const sg::Call& c) {
    const int kind = KindOf(c.object);
    if (K::IsHost() && kind == kSky && K::ActionOf(c) == kActUse) {
        if (const uint32_t eid = EidOf(c.object)) ++g_captures[eid];
        return sg::Verdict::Run;
    }
    if (!ClientOwn(c)) return sg::Verdict::Run;
    if (K::ActionOf(c) != kActUse) return sg::Verdict::Run;
    return kind == kSky ? AskHost(c.object, kOpSky) : kind == kToy ? AskHost(c.object, kOpToy) : sg::Verdict::Run;
}

float TensionOf(const sg::Call& c) {
    void* const hook = K::ObjectParam(c, L"hook");
    const float* const t = hook && R::IsLive(hook) ? K::FloatAt(hook, L"tensionLinear") : nullptr;
    return t ? *t : 0.f;
}
// A hook's pull past 350 frees an obelisk: the host's own is noted (its state), a client's is asked once.
sg::Verdict PreObeliskHook(const sg::Call& c) {
    if (!c.object) return sg::Verdict::Run;
    const uint32_t eid = EidOf(c.object);
    if (K::IsHost()) {
        if (eid && TensionOf(c) > kPullTension) g_loose.insert(eid);
        return sg::Verdict::Run;
    }
    if (!ClientOwn(c) || GateOff()) return sg::Verdict::Run;
    if (!eid || TensionOf(c) <= kPullTension) return sg::Verdict::Cancel;
    const auto it = g_pullAsks.find(eid);
    if (it != g_pullAsks.end() && (!it->second.refused || N::NowMs() < it->second.retryAt)) return sg::Verdict::Cancel;   // asked, or waiting
    g_pullAsks[eid] = PullAsk{};   // asked now: nothing more until it is answered
    return AskHost(c.object, kOpPull);
}

// CLIENT: the host's bodies alone: a sauce's pour, a varg's coal and water, a furfur altar's slots and its waking.
// A SHARED sauce's tick is cancelled here: its drops, and the ignite they cause on what they fall on, are the host's (its own tick
// pours and ignites, and fire is the host's aspect); the count comes back in this family's state. prop_act_fire_ask's row on the same
// tick therefore sees only ticks that run: the host's, and a client's copy that is no shared element (the sauce in its own hand).
sg::Verdict PreHostOnly(const sg::Call& c) { return ClientOwn(c) && !GateOff() ? sg::Verdict::Cancel : sg::Verdict::Run; }

// CLIENT: an obelisk's waking is the host's (its own copy wakes at the overlap of every player's body and tells the hum), so a
// shared copy's own walk-sphere overlap is cancelled; the red lets it run, and its POST counts the runs (the drill reads them).
uint32_t g_localWakes = 0;
uint32_t g_localPulls = 0;
sg::Verdict PreWalk(const sg::Call& c) { return ClientOwn(c) && !CancelOff() ? sg::Verdict::Cancel : sg::Verdict::Run; }
void PostWalk(const sg::Call& c) {
    if (ClientOwn(c)) ++g_localWakes;
}

// ---- the host's watches: a body that moved the state tells it ----

void Tell(void* prop) {
    if (K::IsHost() && prop && !TellOff()) coop::prop_act_state::Changed(prop);
}
void PostTell(const sg::Call& c) { Tell(c.object); }

// A pull's body ran: on the host its state is told; on a client's shared copy it ran by itself (the red lets it), and is counted.
void PostHook(const sg::Call& c) {
    if (K::IsHost()) return Tell(c.object);
    if (ClientOwn(c)) ++g_localPulls;
}

// HOST: the water toy's flight is told at its transitions. Its start is `activate` (the zero-g component added, the tick enabled); its
// end is the tick's own branch where the component is gone (it deactivates the audio and disables the tick), so each tick's POST tells
// only when the flight it reads differs from the one last told, never every frame of a flight.
void PostToyStart(const sg::Call& c) {
    if (!K::IsHost()) return;
    if (const uint32_t eid = EidOf(c.object)) g_toyFlying[eid] = K::Comp(c.object, L"a") != nullptr;
    Tell(c.object);
}
void PostToyTick(const sg::Call& c) {
    if (!K::IsHost() || !c.object) return;
    const uint32_t eid = EidOf(c.object);
    if (!eid) return;
    const bool flying = K::Comp(c.object, L"a") != nullptr;
    const auto it = g_toyFlying.find(eid);
    if (it != g_toyFlying.end() && it->second == flying) return;
    g_toyFlying[eid] = flying;
    Tell(c.object);
}

// HOST: the obelisk's wake ends with the resume of its Delay(10) (the ubergraph's entry 15: `obelisk_loop` and `obelisk_on`
// activated, then the billboard's flicker through the 0.05 s resumes), which no other watch sees; its POST tells the state, which
// reads the loop active. The entry is kept at the call's PRE, by nesting depth, since a nested entry of the same graph overwrites the
// frame's value before the POST.
constexpr int32_t kWakeResumeEntry = 15;
constexpr int kMaxDepth = 16;
sg::EntryReader g_graphEntry;
int32_t g_depthEntry[kMaxDepth] = {};
sg::Verdict PreObeliskGraph(const sg::Call& c) {
    if (c.depth >= 0 && c.depth < kMaxDepth) g_depthEntry[c.depth] = g_graphEntry.Of(c);
    return sg::Verdict::Run;
}
void PostObeliskGraph(const sg::Call& c) {
    if (c.depth >= 0 && c.depth < kMaxDepth && g_depthEntry[c.depth] == kWakeResumeEntry) Tell(c.object);
}

// ---- the host's half ----

Op OpOf(const N::PropActRequestPayload& req) { return static_cast<Op>(static_cast<uint8_t>(req.verb[0])); }

// The tension a hook's own tick would have written (hook_C: the distance between its two ends past its cable length, at least 0,
// hook.cpp's graph Label_3233), read off the host's mirror of the asker's hook, whose own tick is off. False when its ends or cable do not read.
bool CableTension(void* hook, float& tension) {
    ue_wrap::hook::State st;
    ue_wrap::FVector a{}, b{};
    if (!ue_wrap::hook::ReadState(hook, st) || !ue_wrap::hook::EndLocations(hook, a, b)) return false;
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    const float over = std::sqrt(dx * dx + dy * dy + dz * dz) - st.dist;
    tension = over > 0.f ? over : 0.f;
    return true;
}

// The pull is a hook's: the asker's own hook, its head bitten into this prop (the host's mirror of it, which holds the cable), pulling
// past the threshold the game's hookTension tests. The game's own tick sets the field a body reads; the mirror's is off, so it is
// written here with what the tick would have computed.
void* PullingHook(void* prop, uint8_t slot) {
    void* const hook = coop::hook_sync::BitingMirrorFrom(slot, EidOf(prop));
    float tension = 0.f;
    return hook && CableTension(hook, tension) && tension > kPullTension ? hook : nullptr;
}

// Whether the asker's body is within `reach` of the prop, as the family's own reach gate reads it (prop_act_judge::ReadTarget).
bool WithinReach(N::Session& session, uint8_t slot, void* prop, float reach) {
    return EL::IntentTarget::ForClientIntent(session, slot, reach).Authorize(prop).outcome == EL::IntentOutcome::Ok;
}

std::optional<Tally> Judge(N::Session& session, uint8_t slot, const N::PropActRequestPayload& req, void* prop) {
    const Op op = OpOf(req);
    if (op == 0 || op >= kOpEnd || !K::ZeroFrom(req.verb, 1) || KindOf(prop) != kOpKind[op]) return Tally::FitFamilyArg;
    const uint32_t eid = EidOf(prop);
    const bool now = op == kOpPull   ? !g_loose.count(eid)                        // loose already
                   : op == kOpToy    ? !K::Comp(prop, L"a")                       // flying already
                                     : true;
    if (!now) return Tally::FitFamilyRule;
    if (op == kOpPull && !PullingHook(prop, slot)) return Tally::FitFamilyRule;   // its reach is the family's
    if (op != kOpPull && !WithinReach(session, slot, prop, kPressReachUU)) return Tally::FitFamilyRule;
    if (!coop::prop_act_judge::TakeBudget(static_cast<uint8_t>(N::PropActFamily::Curio), slot)) return Tally::FitFamilyBudget;
    return std::nullopt;
}

// The verb on the host's copy, as the asker's press would have run it, inside its feedback scope (the engine holds it).
bool ApplyHostRun(N::Session&, uint8_t slot, const N::PropActRequestPayload& req, void* prop) {
    const K::HostRunScope running;
    const Op op = OpOf(req);
    const uint32_t eid = EidOf(prop);
    switch (op) {
    case kOpToy:
        if (!RU::RunAction(prop, kActUse, RU::BodyOf(slot))) return false;
        break;
    case kOpPull: {
        // The game's own hookTension on this copy, with the asker's hook (its mirror) carrying the tension its tick would have
        // written: the body frees the prop, puts out the hum and the glow and plays its thud. Its PRE on the host notes the state.
        void* const hook = PullingHook(prop, slot);
        float tension = 0.f;
        float* const field = hook ? K::FloatAt(hook, L"tensionLinear") : nullptr;
        if (!field || !CableTension(hook, tension)) return false;
        *field = tension;
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(prop), kRowObeliskHook.Name()));
        if (!f.valid() || !f.Set<void*>(L"hook", hook) || !ue_wrap::Call(prop, f) || !g_loose.count(eid)) return false;
        break;
    }
    case kOpSky:
        CC::CallParamlessNamed(prop, L"Capture");
        ++g_captures[eid];
        break;
    default: return false;
    }
    UE_LOGI("prop_act_curio: HOST slot %u's %s of eid %u ran", static_cast<unsigned>(slot), kOpName[op], eid);
    coop::prop_act_state::Changed(prop);
    return true;
}

void OnDisconnect() {
    g_loose.clear();
    g_pullAsks.clear();
    g_captures.clear();
    g_toyTold.clear();
    g_toyFlying.clear();
    g_rest.clear();
    g_flashes.clear();
    g_applying = nullptr;
}

// ---- the registry's entry ----

const PF::WatchDef kWatches[] = {
    {kRowObeliskWalk, kTagBase + 7, &PreWalk, "obelisk waking", kGateDead, &PostWalk},
    {kRowObeliskHook, kTagBase + 8, &PreObeliskHook, "obelisk pull", kDead, &PostHook},
    {kRowSkyUse, kTagBase + 9, &PreUse, "sky piece capture", kDead, &PostTell},
    {kRowToyUse, kTagBase + 10, &PreUse, "water toy start", kDead, nullptr},
    {kRowToyStart, kTagBase + 11, nullptr, "water toy flight", kTellDead, &PostToyStart},
    {kRowToyTick, kTagBase + 12, nullptr, "water toy flight's end", kTellDead, &PostToyTick},
    {kRowSauceTick, kTagBase + 13, &PreHostOnly, "sauce pour", kGateDead, &PostTell},
    {kRowVargCoal, kTagBase + 14, &PreHostOnly, "varg to coal", kGateDead, &PostTell},
    {kRowVargWater, kTagBase + 15, &PreHostOnly, "varg in water", kGateDead, &PostTell},
    {kRowFurSlot1, kTagBase + 17, &PreHostOnly, "furfur altar slot", kGateDead, &PostTell},
    {kRowFurSlot2, kTagBase + 18, &PreHostOnly, "furfur altar slot", kGateDead, &PostTell},
    {kRowFurTick, kTagBase + 19, &PreHostOnly, "furfur altar waking", kGateDead, &PostTell},
    {kRowObeliskGraph, kTagBase + 20, &PreObeliskGraph, "obelisk waking's hum", kTellDead, &PostObeliskGraph},
};

const PF::Family kFamily = {
    .id = static_cast<uint8_t>(N::PropActFamily::Curio),
    .name = "curio",
    .target = EL::ElementType::Prop,
    .apply = PF::Apply::HostRun,
    .watches = kWatches,
    .watchCount = sizeof(kWatches) / sizeof(kWatches[0]),
    .judge = &Judge,
    .onDisconnect = &OnDisconnect,
    .budget = {4.0f, 2.0f},
    .applyHostRun = &ApplyHostRun,
    .reachUU = kPullReachUU,   // the widest verb's; the judge holds the presses to their own (WithinReach)
    .ignoresHold = true,   // a verb on a curio does not move it, which the host may carry
    .onReply = &OnReply,
    .stateKind = kStateKind,
    .stateClasses = kClasses,
    .read = &Read,
    .write = &Write,
    .valid = &Valid,
    .signature = &Signature,
};
const PF::Registrar kRegister(kFamily);

}  // namespace

// CLIENT: a furfur altar's flash ends. The list holds the few raised, read only at their deadlines.
void Tick() {
    if (g_flashes.empty()) return;
    const uint64_t now = N::NowMs();
    for (size_t i = 0; i < g_flashes.size();) {
        if (now < g_flashes[i].at) {
            ++i;
            continue;
        }
        if (void* const altar = g_flashes[i].prop.Get()) K::SetVisible(altar, L"pointlight", false);
        g_flashes.erase(g_flashes.begin() + static_cast<std::ptrdiff_t>(i));
    }
}

namespace dev {
uint32_t LocalWakeRuns() { return g_localWakes; }
uint32_t LocalPullRuns() { return g_localPulls; }
bool HostCableTension(uint8_t slot, uint32_t eid, float& tension) {
    void* const hook = coop::hook_sync::BitingMirrorFrom(slot, eid);
    return hook && CableTension(hook, tension);
}
}  // namespace dev

}  // namespace coop::prop_act_curio
