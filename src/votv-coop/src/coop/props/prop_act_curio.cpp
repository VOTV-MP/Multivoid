// coop/props/prop_act_curio.cpp -- the curios (family 33 of prop_act's registry, state kind 16): seven props whose look the
// host keeps, and the client verbs on them the host runs. See coop/props/prop_act_curio.h. The wasp nest, the arir crate's
// alarm, the arir lamp, the rune and the dodecahedron are upstream's (its WaspNest, Crate, Rune and Dodec families and the
// switch's lamp kind).
//
// 0.9.0n. An obelisk wakes for a step into its walk box and a hook's pull past 350 frees
// it; a sky piece's action 4 captures, a water toy's starts its flight, a sauce upside down pours a drop at a time. A varg lit
// turns to coal and back in water; a ritual knife's stab bloodies it; a furfur altar takes its two pieces and wakes. Each ran on
// the machine that touched it. Now a client's verb is cancelled and asked (Apply::HostRun): the host runs it on its copy for the
// asker's body, inside its feedback scope. A client's copy runs none of the host's own bodies (a sauce's pour, a varg's change,
// the altar's slots). The host's bodies that move the state are watched and tell it (coop/props/prop_act_state); a joiner takes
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
UE_FACT_FN(kRowKnifeUpd, "prop_act_curio", L"prop_ritualKnife_C", L"upd", Declared);
UE_FACT_FN(kRowFurSlot1, "prop_act_curio", L"prop_furfurPAltar_C",
           L"BndEvt__prop_furfurPAltar_1_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature", Declared);
UE_FACT_FN(kRowFurSlot2, "prop_act_curio", L"prop_furfurPAltar_C",
           L"BndEvt__prop_furfurPAltar_2_K2Node_ComponentBoundEvent_1_ComponentBeginOverlapSignature__DelegateSignature", Declared);
UE_FACT_FN(kRowFurTick, "prop_act_curio", L"prop_furfurPAltar_C", L"ReceiveTick", Declared);
constexpr int kTagBase = 0x504D4300;   // "PMC" + the watch's place

// The classes of the state, in the order a prop's kind byte names them.
enum Kind : uint8_t { kObelisk, kSky, kToy, kSauce, kVarg, kKnife, kFur, kKinds };
constexpr const wchar_t* kClasses[] = {L"prop_obelisk_C", L"prop_skypiece_C", L"prop_watoy_C", L"prop_sauce_C",
                                       L"prop_varg_C", L"prop_ritualKnife_C", L"prop_furfurPAltar_C", nullptr};
// The ops a client asks (verb[0]), each of one kind; none takes an argument.
enum Op : uint8_t { kOpWake = 1, kOpPull, kOpSky, kOpToy, kOpBlood, kOpEnd };
constexpr Kind kOpKind[] = {kKinds, kObelisk, kObelisk, kSky, kToy, kKnife};
constexpr const char* kOpName[] = {"", "obelisk waking", "obelisk pull", "sky piece capture", "water toy start", "ritual knife blood"};

constexpr uint8_t kActUse = 4;
constexpr uint8_t kOn = 1;                            // the one flag of a toy, a varg, a knife
constexpr uint8_t kAwake = 1, kLoose = 2;             // an obelisk
constexpr uint8_t kFurHas1 = 1, kFurHas2 = 2, kFurActive = 4;
constexpr float kPullTension = 350.f;                 // a hook's pull past this frees an obelisk
// Each verb's own reach, from the asker's body to the prop's bounds as every family's reachUU is read (the authority adds its pose slack
// to each): the walk sphere's radius (the obelisk Blueprint's template) and a body's capsule for the wake, hook_C's maxDist for the
// pull, and the use trace's 400 for the presses. The family's reachUU is the widest of them; the judge holds each op to its own.
constexpr float kWalkSphereUU = 1000.f;
constexpr float kCapsuleUU = 100.f;
constexpr float kWakeReachUU = kWalkSphereUU + kCapsuleUU;
constexpr float kPullReachUU = 500.f;
constexpr float kPressReachUU = 400.f;
constexpr int32_t kMaxDrops = 0xFFFF;                 // a sauce's drops (64 in a full one), bounded for the receive check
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
std::unordered_set<uint32_t> g_pullAsked;          // CLIENT: obelisks whose pull it asked
std::unordered_set<uint32_t> g_bloodAsked;         // CLIENT: knives whose blood it asked
std::unordered_map<uint32_t, uint8_t> g_captures;  // HOST: each sky piece's captures; CLIENT: the count it last showed
std::unordered_map<uint32_t, bool> g_toyTold;      // CLIENT: each water toy's flight as the host told it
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
    case kKnife: kv.flags = K::GetBool(prop, L"bloody") ? kOn : 0; return true;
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
    case kSauce:   return kv.value >= 0 && kv.value <= kMaxDrops && kv.flags == static_cast<uint8_t>(kv.value & 0xFF);
    case kFur:     return kv.flags <= (kFurHas1 | kFurHas2 | kFurActive) && kv.value == 0;
    default:       return kv.flags <= kOn && kv.value == 0;
    }
}

uint64_t Signature(const uint8_t* buf, uint8_t len) { return K::Signature(buf, len, true); }

// An obelisk freed: a loose prop, its hum and its glow put out.
void Loosen(void* o) {
    CC::CallParamlessNamed(o, L"setPropProps");
    CC::CallParamlessNamed(K::Comp(o, L"obelisk_loop"), L"Deactivate");
    CC::CallParamlessNamed(K::Comp(o, L"obelisk_on"), L"Deactivate");
    K::SetVisible(o, L"billboard", false);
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
        if ((kv.flags & kLoose) && g_loose.insert(eid).second) {
            Loosen(prop);
        } else if ((kv.flags & kAwake) && !(kv.flags & kLoose) && !CompActive(prop, L"obelisk_loop")) {
            void* const w = K::Comp(prop, L"walk");
            ue_wrap::ParamFrame f(w ? R::FindDispatchFunctionCached(R::ClassOf(w), L"SetCollisionEnabled") : nullptr);
            if (f.valid() && f.Set<uint8_t>(L"NewType", 0)) ue_wrap::Call(w, f);
            CC::Activate(K::Comp(prop, L"obelisk_loop"));
            CC::Activate(K::Comp(prop, L"obelisk_on"));
            K::SetVisible(prop, L"billboard", true);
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
    case kKnife:
        if (K::HasBool(prop, L"bloody") && K::GetBool(prop, L"bloody") != on) {
            K::SetBool(prop, L"bloody", on);
            g_bloodAsked.insert(eid);   // the host's word: its upd here asks nothing back
            CC::CallParamlessNamed(prop, L"upd");
        }
        break;
    case kFur: WriteSlots(prop, kv.flags, join); break;
    default: break;
    }
    g_applying = nullptr;
    return true;
}

// ---- the client's half ----

// CLIENT: the verb on a shared copy is asked of the host and cancelled here, whether or not the ask was sent (a refused ask is the
// host's refusal, never a verb that runs on this copy); the red lets it run on this copy, unasked. Every caller has tested the
// target is a shared element (ClientOwn).
sg::Verdict AskHost(void* prop, uint8_t op) {
    if (AskOff()) return sg::Verdict::Run;
    const bool ok = K::Ask(prop, EL::ElementType::Prop, N::PropActFamily::Curio, op);
    UE_LOGI("prop_act_curio: CLIENT %s of eid %u asked of the host (ok=%d)", kOpName[op], EidOf(prop), ok ? 1 : 0);
    return sg::Verdict::Cancel;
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

// An obelisk's waking is the host's: this machine's own player's step into its box is asked, as that player's body.
sg::Verdict PreObeliskWalk(const sg::Call& c) {
    if (!ClientOwn(c) || GateOff()) return sg::Verdict::Run;
    void* const other = K::ObjectParam(c, L"OtherActor");
    if (other && other == coop::players::Registry::Get().Local() && !CompActive(c.object, L"obelisk_loop")) AskHost(c.object, kOpWake);
    return sg::Verdict::Cancel;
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
    if (eid && TensionOf(c) > kPullTension && g_pullAsked.insert(eid).second) AskHost(c.object, kOpPull);
    return sg::Verdict::Cancel;
}

// CLIENT: the host's bodies alone: a sauce's pour, a varg's coal and water, a furfur altar's slots and its waking.
// A SHARED sauce's tick is cancelled here: its drops, and the ignite they cause on what they fall on, are the host's (its own tick
// pours and ignites, and fire is the host's aspect); the count comes back in this family's state. prop_act_fire_ask's row on the same
// tick therefore sees only ticks that run: the host's, and a client's copy that is no shared element (the sauce in its own hand).
sg::Verdict PreHostOnly(const sg::Call& c) { return ClientOwn(c) && !GateOff() ? sg::Verdict::Cancel : sg::Verdict::Run; }

// ---- the host's watches: a body that moved the state tells it ----

void Tell(void* prop) {
    if (K::IsHost() && prop && !TellOff()) coop::prop_act_state::Changed(prop);
}
void PostTell(const sg::Call& c) { Tell(c.object); }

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

// CLIENT: a knife's blood is asked once a knife, after its own upd bloodied this copy (the stab is this player's own); HOST: told.
void PostKnife(const sg::Call& c) {
    if (K::IsHost()) return Tell(c.object);
    if (!ClientOwn(c) || !K::GetBool(c.object, L"bloody")) return;
    if (const uint32_t eid = EidOf(c.object); eid && g_bloodAsked.insert(eid).second) AskHost(c.object, kOpBlood);
}

// ---- the host's half ----

Op OpOf(const N::PropActRequestPayload& req) { return static_cast<Op>(static_cast<uint8_t>(req.verb[0])); }

// The obelisk's waking is its walk sphere's begin-overlap, which the engine raises only while the sphere's collision is on (the
// waking turns it off) and only for a body inside it: the asker's body must be in the sphere, as the game's own overlap test sees
// the capsule.
bool InWalkBox(void* prop, uint8_t slot) {
    void* const walk = K::Comp(prop, L"walk");
    void* const body = RU::BodyOf(slot);
    ue_wrap::FVector at{};
    if (!walk || !body || E::GetComponentCollisionEnabled(walk) <= 0 || !E::TryGetComponentLocation(walk, at)) return false;
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(walk), L"GetScaledSphereRadius"));
    if (!f.valid() || !ue_wrap::Call(walk, f)) return false;
    const float radius = f.Get<float>(L"ReturnValue");
    return radius > 0.f && K::CapsuleNear(body, at, radius);
}

// The pull is a hook's: the host's hook of the asker, pulling this prop (the tie lives on the host, coop/items/hook_constraint). The
// cable's tension past 350, which the game's own hookTension tests, is the asker's own reading: the host reads no tension of the
// asker's hook that it could judge by (hook_C computes it in its own tick), so the tie is what the host proves.
bool PulledByAskersHook(void* prop, uint8_t slot) { return coop::hook_sync::PlayerHookHolders(prop).Has(slot); }

// Whether the asker's body is within `reach` of the prop, as the family's own reach gate reads it (prop_act_judge::ReadTarget).
bool WithinReach(N::Session& session, uint8_t slot, void* prop, float reach) {
    return EL::IntentTarget::ForClientIntent(session, slot, reach).Authorize(prop).outcome == EL::IntentOutcome::Ok;
}

std::optional<Tally> Judge(N::Session& session, uint8_t slot, const N::PropActRequestPayload& req, void* prop) {
    const Op op = OpOf(req);
    if (op == 0 || op >= kOpEnd || !K::ZeroFrom(req.verb, 1) || KindOf(prop) != kOpKind[op]) return Tally::FitFamilyArg;
    const uint32_t eid = EidOf(prop);
    const bool now = op == kOpWake   ? !CompActive(prop, L"obelisk_loop") && !g_loose.count(eid)
                   : op == kOpPull   ? !g_loose.count(eid)                        // loose already
                   : op == kOpToy    ? !K::Comp(prop, L"a")                       // flying already
                   : op == kOpBlood  ? !K::GetBool(prop, L"bloody")
                                     : true;
    if (!now) return Tally::FitFamilyRule;
    if (op == kOpWake && !InWalkBox(prop, slot)) return Tally::FitFamilyRule;
    if (op == kOpPull && !PulledByAskersHook(prop, slot)) return Tally::FitFamilyRule;
    if (op != kOpWake && !WithinReach(session, slot, prop, op == kOpPull ? kPullReachUU : kPressReachUU)) return Tally::FitFamilyRule;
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
    case kOpWake: {
        // Its walk box's touch, as that player's body: the box shuts and the 10 s wake runs here.
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(prop), kRowObeliskWalk.Name()));
        if (!f.valid() || !f.Set<void*>(L"OtherActor", RU::BodyOf(slot)) || !ue_wrap::Call(prop, f)) return false;
        break;
    }
    case kOpPull:
        g_loose.insert(eid);
        Loosen(prop);
        break;
    case kOpSky:
        CC::CallParamlessNamed(prop, L"Capture");
        ++g_captures[eid];
        break;
    case kOpBlood:
        K::SetBool(prop, L"bloody", true);
        CC::CallParamlessNamed(prop, L"upd");
        break;
    default: return false;
    }
    UE_LOGI("prop_act_curio: HOST slot %u's %s of eid %u ran", static_cast<unsigned>(slot), kOpName[op], eid);
    coop::prop_act_state::Changed(prop);
    return true;
}

void OnDisconnect() {
    g_loose.clear();
    g_pullAsked.clear();
    g_bloodAsked.clear();
    g_captures.clear();
    g_toyTold.clear();
    g_flashes.clear();
    g_applying = nullptr;
}

// ---- the registry's entry ----

const PF::WatchDef kWatches[] = {
    {kRowObeliskWalk, kTagBase + 7, &PreObeliskWalk, "obelisk waking", kDead, &PostTell},
    {kRowObeliskHook, kTagBase + 8, &PreObeliskHook, "obelisk pull", kDead, &PostTell},
    {kRowSkyUse, kTagBase + 9, &PreUse, "sky piece capture", kDead, &PostTell},
    {kRowToyUse, kTagBase + 10, &PreUse, "water toy start", kDead, nullptr},
    {kRowToyStart, kTagBase + 11, nullptr, "water toy flight", kTellDead, &PostTell},
    {kRowToyTick, kTagBase + 12, nullptr, "water toy flight's end", kTellDead, &PostTell},
    {kRowSauceTick, kTagBase + 13, &PreHostOnly, "sauce pour", kGateDead, &PostTell},
    {kRowVargCoal, kTagBase + 14, &PreHostOnly, "varg to coal", kGateDead, &PostTell},
    {kRowVargWater, kTagBase + 15, &PreHostOnly, "varg in water", kGateDead, &PostTell},
    {kRowKnifeUpd, kTagBase + 16, nullptr, "ritual knife blood", kDead, &PostKnife},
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
    .reachUU = kWakeReachUU,   // the widest verb's; the judge holds each op to its own (WithinReach, InWalkBox)
    .ignoresHold = true,   // a verb on a curio does not move it, which the host may carry
    .onReply = &K::OnReply,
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

}  // namespace coop::prop_act_curio
