// coop/props/prop_act_critter.cpp -- the critters (family 34 of prop_act's registry, state kind 17): props whose own ticks,
// rolls and touches the host's copy alone runs, their look told to every peer, and three client verbs the host runs.
//
// 0.9.0n. A duck hops unseen to a random point and quacks on a 60-300 s loop (and when it falls out of the world), and quacks at
// action 4; a llama's scare timer launches it, its `h` set while its cry plays and its light shows; a dream plush's sphere sets the
// dream odds of whoever enters it, and fire and water set or clear `isevil`; a motion light shows its light for any body that moves
// past. An argm's use sets `taken`; a shrimp's hit feeds a radiant argem (`i`, a pulse, a hidden one revealed) and an unwise arir
// (`i`, a `shrimp_e`, by its odds a slap: `i` to none and a punch within 2 m); a dirt clump fills a pot (`dirtlevel`, at 5 its full
// kind); a shrimp's hit feeds an Arg2 (`size`, an egg past 25). A vaccine's `used` is the stock family's (state kind 12). Each ran on every
// copy, each its own roll. Now a client's copy runs none of these bodies; a client's quack, argm take and mining
// hit (below) are asked (Apply::HostRun) and run on the host's copy for the asker's body. The host's bodies that move the state are watched and tell it (coop/props/
// prop_act_state); a joiner takes it in the snapshot. The state is six bytes (prop_act_kit). Every peer runs a dream plush's sphere
// for its own player alone. Ported from Ghezra/Multivoid's prop verb lane (#312-#349), whose 250 ms host sweep these replace.

#include "coop/props/prop_act_critter.h"

#include "mynet_spark.h"  // co-located private headers
#include "prop_act_kit.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_judge.h"
#include "coop/props/prop_act_run.h"
#include "coop/props/prop_act_state.h"
#include "coop/props/prop_drive_host.h"  // ClientSyncerOf: who moves a Mynet let go
#include "coop/props/remote_prop.h"      // IsDrivenBy: whose hand one is in

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/hit_result.h"
#include "ue_wrap/facts/function_row.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <optional>
#include <unordered_map>

namespace coop::prop_act_critter {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace sg = ue_wrap::script_gate;
namespace PF = coop::prop_act_families;
namespace K  = coop::prop_act_kit;
namespace CC = ue_wrap::component_calls;
namespace MS = coop::mynet_spark;
using coop::prop_act_host::Tally;

UE_FACT_FN(kRowDucGraph, "prop_act_critter", L"prop_duc_C", L"ExecuteUbergraph_prop_duc", Declared);
UE_FACT_FN(kRowDucTick, "prop_act_critter", L"prop_duc_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowDucUse, "prop_act_critter", L"prop_duc_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowLlamaCheck, "prop_act_critter", L"prop_llama_C", L"checkJump", Declared);
// The llama's jump clears `h` and the motion light hides its light after a delay, in a latent resume of the graph.
UE_FACT_FN(kRowLlamaGraph, "prop_act_critter", L"prop_llama_C", L"ExecuteUbergraph_prop_llama", Declared);
UE_FACT_FN(kRowDreamIn, "prop_act_critter", L"prop_dreamplush_C",
           L"BndEvt__prop_dreamplush_dreamrad_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowDreamOut, "prop_act_critter", L"prop_dreamplush_C",
           L"BndEvt__prop_dreamplush_dreamrad_K2Node_ComponentBoundEvent_1_ComponentEndOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowDreamFire, "prop_act_critter", L"prop_dreamplush_C", L"fireDamage", Declared);
UE_FACT_FN(kRowDreamWater, "prop_act_critter", L"prop_dreamplush_C", L"enteredTheWater", Declared);
UE_FACT_FN(kRowMotionSense, "prop_act_critter", L"prop_motionLight_C", L"Overlap", Declared);
UE_FACT_FN(kRowMotionGraph, "prop_act_critter", L"prop_motionLight_C", L"ExecuteUbergraph_prop_motionLight", Declared);
UE_FACT_FN(kRowArgmUse, "prop_act_critter", L"prop_argm_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowRadHit, "prop_act_critter", L"prop_radArgem_C",
           L"BndEvt__StaticMesh_K2Node_ComponentBoundEvent_0_ComponentHitSignature__DelegateSignature", Declared);
UE_FACT_FN(kRowUnwiseHit, "prop_act_critter", L"prop_unwiseArir_C",
           L"BndEvt__StaticMesh_K2Node_ComponentBoundEvent_0_ComponentHitSignature__DelegateSignature", Declared);
UE_FACT_FN(kRowPotDirt, "prop_act_critter", L"prop_emptyFillablePot_C",
           L"BndEvt__prop_emptyFillablePot_dirtCollide_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowPotBroken, "prop_act_critter", L"prop_emptyFillablePot_C", L"broken", Declared);
UE_FACT_FN(kRowPotFire, "prop_act_critter", L"prop_emptyFillablePot_C", L"broken_fire", Declared);
// A pickaxe's hit on a crystal or a vein (the iron vein's body is the coal vein's): it counts the hit and, past enough of them, drops
// one ore where the hit struck and ends the prop with its last. The body reads its player's `holding_name` for the pickaxe. A crystal's
// begin play rolls its `crystals`, a vein's its scale and its `coals`.
UE_FACT_FN(kRowMineCrystal, "prop_act_critter", L"prop_radCrystal_C", L"damageByPlayer", Declared);
UE_FACT_FN(kRowMineQuartz, "prop_act_critter", L"prop_radCrystal_quartz_C", L"damageByPlayer", Declared);
UE_FACT_FN(kRowMineVein, "prop_act_critter", L"prop_coalVein_C", L"damageByPlayer", Declared);
UE_FACT_FN(kRowArg2Hit, "prop_act_critter", L"prop_arg2_C",
           L"BndEvt__StaticMesh_K2Node_ComponentBoundEvent_0_ComponentHitSignature__DelegateSignature", Declared);
// A switched-off Mynet struck hard sparks at the point struck and bounces: the machine that moves its body alone feels the hit.
UE_FACT_FN(kRowMynetHit, "prop_act_critter", L"prop_kerfurOmega_mynet_C",
           L"BndEvt__prop_kerfurOmega_mynet_StaticMesh_K2Node_ComponentBoundEvent_0_ComponentHitSignature__DelegateSignature", Declared);
constexpr int kTagBase = 0x504D4B00;   // "PMK" + the watch's place

// The classes of the state, in the order a prop's kind byte names them. The argem and the arir are found before the argm: a class
// beneath the argm that is one of them is theirs.
enum Kind : uint8_t { kDuc, kLlama, kDream, kMotion, kRad, kUnwise, kPot, kArgm, kArg2, kVein, kCrystal, kQuartz, kMynet, kKinds };
constexpr const wchar_t* kClasses[] = {L"prop_duc_C", L"prop_llama_C", L"prop_dreamplush_C", L"prop_motionLight_C",
                                       L"prop_radArgem_C", L"prop_unwiseArir_C", L"prop_emptyFillablePot_C", L"prop_argm_C",
                                       L"prop_arg2_C", L"prop_coalVein_C", L"prop_radCrystal_C", L"prop_radCrystal_quartz_C",
                                       L"prop_kerfurOmega_mynet_C", nullptr};
bool IsMined(int kind) { return kind == kVein || kind == kCrystal || kind == kQuartz; }
constexpr const wchar_t* kPickaxe = L"prop_pickaxe_C";
constexpr const wchar_t* kPickaxeRow = L"pickaxe";   // the `holding_name` the mined bodies ask for
// verb[0]; a mining hit's and a Mynet's struck point follows (three floats)
enum Op : uint8_t { kOpQuack = 1, kOpArgm, kOpMine, kOpSpark, kOpEnd };
constexpr const char* kOpName[] = {"", "duck quack", "argm take", "mining hit", "Mynet sparks"};
constexpr uint8_t kActUse = 4;
constexpr uint8_t kOn = 1;              // a llama's `h`, a plush's `isevil`, a motion light shown, an argm taken
constexpr int32_t kRadShown = 1 << 30;  // a hidden argem's reveal, in the radiant argem's value
constexpr uint8_t kPotFull = 5;         // the dirt level at which a pot turns into its full kind
constexpr int32_t kMaxSize = 0xFFFF;    // an Arg2's size, bounded for the receive check
constexpr float kScaleUnit = 10000.f;   // a vein's scale in 1/10000ths: its X in the value's top 16 bits, its Y (and Z) in the low
constexpr float kMineCm = 300.f;        // a mining hit strikes this near the prop's own place (a vein stands up to 2.5 times its size)
constexpr uint64_t kSparkMs = 300;      // a Mynet scraping along a wall sparks for the others this often at most
constexpr float kSlapCm = 200.f;        // an unwise arir's slap reaches a body this near
constexpr const char* kDead = "a client's verb on a critter runs on its own copy alone, unasked, and the copies diverge";
constexpr const char* kTellDead = "a critter's own change on the host is told to no client, and a joiner's copy keeps the class default";
constexpr const char* kGateDead = "a client's copy of a critter runs its own roll or touch, and its copy goes its own way";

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

std::unordered_map<uint32_t, uint8_t> g_quacks;   // HOST: each duck's quacks; CLIENT: the count it last played
std::unordered_map<uint32_t, bool> g_quacking;    // HOST: each duck's quack as its last body left it
std::unordered_map<uint32_t, uint8_t> g_feeds;    // HOST: an unwise arir's feeds; CLIENT: as last shown
std::unordered_map<uint32_t, int32_t> g_slaps;    // HOST: an unwise arir's slaps; CLIENT: as last shown
std::unordered_map<uint32_t, int32_t> g_sparkAt;  // HOST: where each Mynet's last sparks flew (mynet_spark::Pack)
std::unordered_map<uint32_t, uint64_t> g_sparkMs; // either: when its last were told or asked
int32_t g_unwiseBefore = 0;                       // HOST: an unwise arir's `i` before the hit it is running
void* g_applying = nullptr;                       // CLIENT: the copy a host's state is written onto

// ---- the state ----

bool ReadKv(void* prop, K::Kv& kv) {
    const int kind = KindOf(prop);
    if (kind < 0) return false;
    kv = K::Kv{static_cast<uint8_t>(kind), 0, 0};
    const uint32_t eid = EidOf(prop);
    switch (kind) {
    case kDuc: {
        const auto it = g_quacks.find(eid);
        kv.flags = it == g_quacks.end() ? 0 : it->second;
        return true;
    }
    case kMynet: {
        const auto it = g_quacks.find(eid);
        const auto at = g_sparkAt.find(eid);
        kv.flags = it == g_quacks.end() ? 0 : it->second;
        kv.value = at == g_sparkAt.end() ? 0 : at->second;
        return true;
    }
    case kLlama:   kv.flags = K::GetBool(prop, L"h") ? kOn : 0; return true;
    case kDream:   kv.flags = K::GetBool(prop, L"isevil") ? kOn : 0; return true;
    case kMotion:  kv.flags = K::CompVisible(prop, L"pointlight") ? kOn : 0; return true;
    case kRad: {
        // A hidden argem (prop_radArgem_3_C) shows once a hit reveals it (`b`, its `set`): bit 30 of the value, the flags' top bit.
        const int32_t* const i = K::IntAt(prop, L"i");
        const bool revealed = K::GetBool(prop, L"b");
        kv.value = (i ? *i : 0) | (revealed ? kRadShown : 0);
        kv.flags = static_cast<uint8_t>(((i ? *i : 0) & 0x7F) | (revealed ? 0x80 : 0));
        return true;
    }
    case kUnwise: {
        // Its feeds (counted here, its `i` falling back to none on a slap), then its slaps and its `i` packed.
        const auto f = g_feeds.find(eid);
        const auto s = g_slaps.find(eid);
        const int32_t* const i = K::IntAt(prop, L"i");
        kv.flags = f == g_feeds.end() ? 0 : f->second;
        kv.value = ((s == g_slaps.end() ? 0 : s->second) << 16) | ((i ? *i : 0) & 0xFFFF);
        return true;
    }
    case kPot: {
        const uint8_t* const d = K::ByteAt(prop, L"dirtlevel");
        kv.flags = d ? *d : 0;
        return true;
    }
    case kArgm:    kv.flags = K::GetBool(prop, L"taken") ? kOn : 0; return true;
    case kArg2: {
        const int32_t* const n = K::IntAt(prop, L"size");
        kv.value = n ? *n : 0;
        kv.flags = static_cast<uint8_t>(kv.value & 0xFF);
        return true;
    }
    case kVein: {
        const ue_wrap::FVector sc = E::GetActorScale3D(prop);
        const auto unit = [](float f) { return static_cast<uint32_t>(std::lround(std::fmin(std::fmax(f * kScaleUnit, 0.f), 65535.f))); };
        const int32_t* const coals = K::IntAt(prop, L"coals");
        kv.value = static_cast<int32_t>((unit(sc.X) << 16) | unit(sc.Y));
        kv.flags = static_cast<uint8_t>(coals ? (*coals < 0 ? 0 : *coals > 0xFF ? 0xFF : *coals) : 0);
        return true;
    }
    case kCrystal:
    case kQuartz: {
        const int32_t* const n = K::IntAt(prop, L"crystals");
        kv.flags = static_cast<uint8_t>(n ? (*n < 0 ? 0 : *n > 0xFF ? 0xFF : *n) : 0);
        return true;
    }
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
    case kDuc:    return kv.value == 0;   // its quacks, as a byte counts them
    case kRad:    return kv.value >= 0 && kv.flags == static_cast<uint8_t>((kv.value & 0x7F) | ((kv.value & kRadShown) ? 0x80 : 0));
    case kUnwise:
    case kMynet:  return kv.value >= 0;
    case kPot:    return kv.flags <= kPotFull && kv.value == 0;
    case kArg2:   return kv.value >= 0 && kv.value <= kMaxSize && kv.flags == static_cast<uint8_t>(kv.value & 0xFF);
    case kVein:   return (static_cast<uint32_t>(kv.value) >> 16) != 0 && (kv.value & 0xFFFF) != 0;
    case kCrystal:
    case kQuartz: return kv.value == 0;   // its ores left
    default:      return kv.flags <= kOn && kv.value == 0;
    }
}

uint64_t Signature(const uint8_t* buf, uint8_t len) { return K::Signature(buf, len, true); }

// CLIENT: an unwise arir's slap of this player, as the host's copy punches the host's: its own body within 2 m.
void SlapMe(void* o) {
    void* const me = coop::players::Registry::Get().Local();
    void* const s = K::Comp(o, L"s");
    ue_wrap::FVector from{}, to{};
    if (!me || !s || !E::TryGetActorLocation(me, to) || !E::TryGetComponentLocation(s, from)) return;
    const float dx = to.X - from.X, dy = to.Y - from.Y, dz = to.Z - from.Z;
    const float len = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (len <= 0.f || len >= kSlapCm) return;
    const ue_wrap::FVector push{dx / len * 500.f, dy / len * 500.f, dz / len * 500.f};
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(me), L"punch"));
    if (!f.valid()) return;
    f.Set<ue_wrap::FVector>(L"fullBody", push);
    f.Set<ue_wrap::FVector>(L"boneImp", push);
    f.Set<R::FName>(L"bn1", ue_wrap::fname_utils::StringToFName(L"chest"));
    ue_wrap::Call(me, f);
}

// CLIENT: the host's state onto this copy. `join`: a joiner's snapshot takes the counts without playing them.
bool Write(void* prop, const uint8_t* buf, uint8_t len, bool join) {
    K::Kv kv;
    if (!K::Unpack(buf, len, kv) || static_cast<int>(kv.kind) != KindOf(prop)) return false;
    const bool on = (kv.flags & kOn) != 0;
    const uint32_t eid = EidOf(prop);
    g_applying = prop;
    switch (kv.kind) {
    case kDuc: {
        const auto it = g_quacks.find(eid);
        const bool fresh = !join && (it == g_quacks.end() ? kv.flags != 0 : it->second != kv.flags);
        g_quacks[eid] = kv.flags;
        if (fresh) CC::Activate(K::Comp(prop, L"qwak"));
        break;
    }
    case kMynet: {
        const auto it = g_quacks.find(eid);
        const bool fresh = !join && (it == g_quacks.end() ? kv.flags != 0 : it->second != kv.flags);
        g_quacks[eid] = kv.flags;
        if (fresh && !MS::InMyHand(prop)) MS::Show(prop, kv.value);   // the player that struck it saw its own
        break;
    }
    case kLlama:
        // The host's scare: its cry and its light while `h`.
        if (K::GetBool(prop, L"h") != on) {
            K::SetBool(prop, L"h", on);
            if (on && !join) CC::Activate(K::Comp(prop, L"audio"));
            K::SetVisible(prop, L"pointlight", on);
        }
        break;
    case kDream:
        if (K::GetBool(prop, L"isevil") != on) {
            K::SetBool(prop, L"isevil", on);
            CC::CallParamlessNamed(prop, L"upd");
        }
        break;
    case kMotion:
        if (K::CompVisible(prop, L"pointlight") != on) K::SetVisible(prop, L"pointlight", on);
        break;
    case kRad: {
        if (kv.value & kRadShown)
            if (K::HasBool(prop, L"b") && !K::GetBool(prop, L"b")) {
                K::SetBool(prop, L"b", true);
                CC::CallParamlessNamed(prop, L"set");
            }
        // The host's feed: its count, a pulse of its light and its eat (once, where the host's plays ten).
        const int32_t count = kv.value & ~kRadShown;
        int32_t* const i = K::IntAt(prop, L"i");
        const bool fed = i && count > *i && !join;
        if (i) *i = count;
        if (fed) {
            if (void* const a = K::Comp(prop, L"a")) CC::CallParamlessNamed(a, L"PlayFromStart");
            K::PlayAt(prop, L"eat");
        }
        break;
    }
    case kUnwise: {
        const auto f = g_feeds.find(eid);
        const auto s = g_slaps.find(eid);
        const int32_t slaps = kv.value >> 16;
        const bool fed = !join && (f == g_feeds.end() ? kv.flags != 0 : f->second != kv.flags);
        const bool slapped = !join && (s == g_slaps.end() ? slaps != 0 : s->second != slaps);
        g_feeds[eid] = kv.flags;
        g_slaps[eid] = slaps;
        if (int32_t* const i = K::IntAt(prop, L"i")) *i = kv.value & 0xFFFF;
        if (fed) K::PlayAt(prop, L"eat");
        if (slapped) {
            CC::Activate(K::Comp(prop, L"s"));
            SlapMe(prop);
        }
        break;
    }
    case kPot:
        if (uint8_t* const d = K::ByteAt(prop, L"dirtlevel"); d && *d != kv.flags) {
            *d = kv.flags;
            CC::CallParamlessNamed(prop, L"updateDirt");
        }
        break;
    case kArgm:
        K::SetBool(prop, L"taken", on);
        break;
    case kArg2:
        if (int32_t* const n = K::IntAt(prop, L"size"); n && *n != kv.value) {
            *n = kv.value;
            CC::CallParamlessNamed(prop, L"upd");
        }
        break;
    case kVein: {
        const uint32_t v = static_cast<uint32_t>(kv.value);
        const float x = static_cast<float>(v >> 16) / kScaleUnit, y = static_cast<float>(v & 0xFFFF) / kScaleUnit;
        E::SetActorScale3D(prop, ue_wrap::FVector{x, y, y});
        if (int32_t* const coals = K::IntAt(prop, L"coals")) *coals = kv.flags;
        break;
    }
    case kCrystal:
    case kQuartz:
        if (int32_t* const n = K::IntAt(prop, L"crystals")) *n = kv.flags;
        break;
    default: break;
    }
    g_applying = nullptr;
    return true;
}

// ---- the client's half ----

bool ClientOwn(const sg::Call& c) {
    EL::ElementId eid = EL::kInvalidId;
    return K::IsClient() && c.object && c.object != g_applying && PF::SharedTarget(c.object, EL::ElementType::Prop, eid);
}

// CLIENT: the verb on a shared copy is asked of the host and cancelled here, whether or not the ask was sent (a refused ask is the
// host's refusal, never a verb that runs on this copy); the red lets it run on this copy, unasked. Every caller has tested the
// target is a shared element (ClientOwn).
sg::Verdict AskHost(void* prop, uint8_t op, const void* arg = nullptr, size_t argLen = 0) {
    if (AskOff()) return sg::Verdict::Run;
    const bool ok = K::Ask(prop, EL::ElementType::Prop, N::PropActFamily::Critter, op, arg, argLen);
    UE_LOGI("prop_act_critter: CLIENT %s of eid %u asked of the host (ok=%d)", kOpName[op], EidOf(prop), ok ? 1 : 0);
    return sg::Verdict::Cancel;
}

// A duck's hops are the host's: its begin play's loop comes back from each delay with no Blueprint frame calling (the latent
// resume), and its tick's fall-out teleport runs per frame; both are cancelled here, so only the host's copy hops (and crosses as
// the prop's motion). The hop is taken while the duck is not recently rendered (the BP's WasRecentlyRendered test): the camera that
// decides it is the host's, and a client's view sees the hop, so a duck in a client's view hops when the host's is looking away.
sg::Verdict PreDucGraph(const sg::Call& c) { return ClientOwn(c) && !c.callerObject && !GateOff() ? sg::Verdict::Cancel : sg::Verdict::Run; }
sg::Verdict PreDucUse(const sg::Call& c) {
    return ClientOwn(c) && K::ActionOf(c) == kActUse ? AskHost(c.object, kOpQuack) : sg::Verdict::Run;
}
sg::Verdict PreArgm(const sg::Call& c) {
    return ClientOwn(c) && KindOf(c.object) == kArgm && !K::GetBool(c.object, L"taken") ? AskHost(c.object, kOpArgm) : sg::Verdict::Run;
}
// A pickaxe's hit of this machine's own player on a shared crystal or vein. A hit by anything else drops nothing (the body says its
// hint and ends), so it runs here.
sg::Verdict PreMine(const sg::Call& c) {
    void* const me = coop::players::Registry::Get().Local();
    void* const hand = coop::hand_item::LocalHandActor();
    if (!ClientOwn(c) || K::ObjectParam(c, L"player") != me || !K::IsKind(hand, kPickaxe)) return sg::Verdict::Run;
    if (N::Session* const s = K::Linked()) coop::hand_item::AnnounceHeldNow(*s, me, hand);   // a pickaxe just taken up is told first
    static R::ParamOffset s_hit(L"hit");
    const int32_t off = s_hit.Of(c.function), size = R::FindParamSize(c.function, L"hit");
    ue_wrap::hit_result::Hit hit;
    ue_wrap::FVector at{};
    const uint8_t* const out = off >= 0 ? sg::OutParamPtr(c, off) : nullptr;
    if (off >= 0 && size > 0 && ue_wrap::hit_result::Parse(out ? out : c.locals + off, size, &hit)) at = hit.location;
    else E::TryGetActorLocation(c.object, at);
    const float point[3] = {at.X, at.Y, at.Z};
    return AskHost(c.object, kOpMine, point, sizeof(point));
}
// A body of the host's alone: a duck's tick, a llama's scare, a plush's fire and water, a light's sensor, the hits and touches.
sg::Verdict PreHostOnly(const sg::Call& c) { return ClientOwn(c) && !GateOff() ? sg::Verdict::Cancel : sg::Verdict::Run; }

// EVERY PEER, not a host's body: the sphere's overlap writes this machine's own gamemode's dreamProbability, the odds of the dream
// this machine's player has, so every peer runs it for its own player alone and none asks the host. Only this machine's own
// player's entry and leaving count; another player's body (a puppet) sets its own machine's.
sg::Verdict PreDream(const sg::Call& c) {
    if (!K::Linked()) return sg::Verdict::Run;
    void* const other = K::ObjectParam(c, L"OtherActor");
    return !other || other == coop::players::Registry::Get().Local() ? sg::Verdict::Run : sg::Verdict::Cancel;
}

// A Mynet's hit. This client's own body runs while its player holds it, and is asked for the others; a copy nobody here moves
// sparks by the host's word alone.
bool SparkDue(uint32_t eid) {
    const uint64_t now = N::NowMs();
    uint64_t& last = g_sparkMs[eid];
    if (now - last < kSparkMs) return false;
    last = now;
    return true;
}
sg::Verdict PreMynet(const sg::Call& c) {
    if (!ClientOwn(c) || GateOff()) return sg::Verdict::Run;
    if (!MS::InMyHand(c.object)) return sg::Verdict::Cancel;
    ue_wrap::FVector at{};
    if (MS::HardHit(c, at) && SparkDue(EidOf(c.object))) {
        const float point[3] = {at.X, at.Y, at.Z};
        AskHost(c.object, kOpSpark, point, sizeof(point));
    }
    return sg::Verdict::Run;
}

// ---- the host's watches: a body that moved the state tells it ----

void Tell(void* prop) {
    if (K::IsHost() && prop && !TellOff()) coop::prop_act_state::Changed(prop);
}
void PostTell(const sg::Call& c) { Tell(c.object); }

// HOST: a duck's quack (its loop's, its fall's, a use's) is the rise of its `qwak` as its body leaves it, counted.
void PostDuc(const sg::Call& c) {
    if (!K::IsHost() || !c.object) return;
    const uint32_t eid = EidOf(c.object);
    if (!eid) return;
    bool on = false;
    CC::IsActive(K::Comp(c.object, L"qwak"), on);
    bool& was = g_quacking[eid];
    if (on && !was) ++g_quacks[eid];
    was = on;
    Tell(c.object);
}

void PostMynet(const sg::Call& c) {
    ue_wrap::FVector at{};
    const uint32_t eid = K::IsHost() && c.object ? EidOf(c.object) : 0;
    if (!eid || !MS::HardHit(c, at) || !SparkDue(eid)) return;
    g_sparkAt[eid] = MS::Pack(c.object, at);
    ++g_quacks[eid];
    Tell(c.object);
}

// The arir's hit. HOST: its `i` noted before the hit runs, and its eat and slap counted after: up one an eat, back to none an eat and
// a slap. CLIENT: cancelled, as the argem's.
sg::Verdict PreUnwise(const sg::Call& c) {
    if (K::IsHost()) {
        const int32_t* const i = K::IntAt(c.object, L"i");
        g_unwiseBefore = i ? *i : 0;
        return sg::Verdict::Run;
    }
    return PreHostOnly(c);
}
void PostUnwise(const sg::Call& c) {
    if (!K::IsHost() || !c.object) return;
    const int32_t* const i = K::IntAt(c.object, L"i");
    const int32_t now = i ? *i : 0;
    const uint32_t eid = EidOf(c.object);
    if (!eid || now == g_unwiseBefore) return;
    ++g_feeds[eid];
    if (now == 0) ++g_slaps[eid];
    Tell(c.object);
}

// ---- the host's half ----

ue_wrap::FVector StruckPoint(const N::PropActRequestPayload& req) {
    float p[3];
    std::memcpy(p, &req.verb[1], sizeof(p));
    return ue_wrap::FVector{p[0], p[1], p[2]};
}

// The game's own body for the asker's puppet, whose `holding_name` names the pickaxe the judge found in the asker's hand while it
// runs: the ore is the host's birth, the prop's end its destroy, and the sounds go to the asker (the engine's feedback scope).
bool Mine(void* prop, void* body, const ue_wrap::FVector& at) {
    static R::InstanceOffset s_hold(L"holding_name");
    const int32_t off = body ? s_hold.Of(body) : -1;
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(prop), L"damageByPlayer"));
    if (off < 0 || !f.valid() || !f.Set<void*>(L"player", body) ||
        !ue_wrap::hit_result::Write(f, L"hit", prop, E::RootComponentOf(prop), at))
        return false;
    R::FName* const held = reinterpret_cast<R::FName*>(static_cast<char*>(body) + off);
    const R::FName before = *held;
    *held = ue_wrap::fname_utils::StringToFName(kPickaxeRow);
    const bool ran = ue_wrap::Call(prop, f);
    *held = before;
    return ran;
}

std::optional<Tally> Judge(N::Session& session, uint8_t slot, const N::PropActRequestPayload& req, void* prop) {
    const uint8_t op = static_cast<uint8_t>(req.verb[0]);
    if (op == 0 || op >= kOpEnd || !K::ZeroFrom(req.verb, op == kOpMine || op == kOpSpark ? 1 + 3 * sizeof(float) : 1))
        return Tally::FitFamilyArg;
    if (op == kOpMine) {
        ue_wrap::FVector own{};
        if (!IsMined(KindOf(prop)) || !E::TryGetActorLocation(prop, own)) return Tally::FitFamilyArg;
        const ue_wrap::FVector at = StruckPoint(req);
        const float dx = at.X - own.X, dy = at.Y - own.Y, dz = at.Z - own.Z;
        if (!(dx * dx + dy * dy + dz * dz <= kMineCm * kMineCm)) return Tally::FitFamilyArg;   // false for a NaN too
        coop::hand_item::ApplyOwedNow(session, slot);
        if (!coop::hand_item::HeldClassIsA(slot, kPickaxe)) return Tally::FitFamilyHand;
    } else if (KindOf(prop) != (op == kOpQuack ? kDuc : op == kOpSpark ? kMynet : kArgm)) return Tally::FitFamilyArg;
    if (op == kOpSpark) {
        if (!MS::Near(prop, StruckPoint(req))) return Tally::FitFamilyArg;
        if (!coop::remote_prop::IsDrivenBy(prop, slot) && coop::prop_drive_host::ClientSyncerOf(EidOf(prop)) != slot)
            return Tally::FitFamilyHand;   // neither in its hand nor thrown by it
    }
    if (op == kOpArgm && K::GetBool(prop, L"taken")) return Tally::FitFamilyRule;   // taken already
    if (!coop::prop_act_judge::TakeBudget(static_cast<uint8_t>(N::PropActFamily::Critter), slot)) return Tally::FitFamilyBudget;
    return std::nullopt;
}

bool ApplyHostRun(N::Session&, uint8_t slot, const N::PropActRequestPayload& req, void* prop) {
    const K::HostRunScope running;
    const uint8_t op = static_cast<uint8_t>(req.verb[0]);
    if (op == kOpQuack) {
        // Its own quack, and its count told.
        CC::Activate(K::Comp(prop, L"qwak"));
        const uint32_t eid = EidOf(prop);
        ++g_quacks[eid];
        g_quacking[eid] = true;
    } else if (op == kOpSpark) {
        const uint32_t eid = EidOf(prop);
        g_sparkAt[eid] = MS::Pack(prop, StruckPoint(req));
        ++g_quacks[eid];
        MS::Show(prop, g_sparkAt[eid]);
    } else if (op == kOpMine) {
        const bool ran = Mine(prop, coop::prop_act_run::BodyOf(slot), StruckPoint(req));
        UE_LOGI("prop_act_critter: HOST slot %u's %s ran (ok=%d)", static_cast<unsigned>(slot), kOpName[op], ran ? 1 : 0);
        return ran;   // the body's watch told the state
    } else {
        K::SetBool(prop, L"taken", true);
    }
    UE_LOGI("prop_act_critter: HOST slot %u's %s of eid %u ran", static_cast<unsigned>(slot), kOpName[op], EidOf(prop));
    coop::prop_act_state::Changed(prop);
    return true;
}

void OnDisconnect() {
    g_quacks.clear();
    g_quacking.clear();
    g_sparkAt.clear();
    g_sparkMs.clear();
    g_feeds.clear();
    g_slaps.clear();
    g_unwiseBefore = 0;
    g_applying = nullptr;
}

// ---- the registry's entry ----

const PF::WatchDef kWatches[] = {
    {kRowDucGraph, kTagBase + 0, &PreDucGraph, "duck hop", kGateDead, &PostDuc},
    {kRowDucTick, kTagBase + 1, &PreHostOnly, "duck fall", kGateDead},
    {kRowDucUse, kTagBase + 2, &PreDucUse, "duck quack", kDead, &PostDuc},
    {kRowLlamaCheck, kTagBase + 3, &PreHostOnly, "llama scare", kGateDead, &PostTell},
    {kRowLlamaGraph, kTagBase + 4, nullptr, "llama scare's end", kTellDead, &PostTell},
    {kRowDreamIn, kTagBase + 5, &PreDream, "dream plush sphere", kGateDead},
    {kRowDreamOut, kTagBase + 6, &PreDream, "dream plush sphere", kGateDead},
    {kRowDreamFire, kTagBase + 7, &PreHostOnly, "dream plush fire", kGateDead, &PostTell},
    {kRowDreamWater, kTagBase + 8, &PreHostOnly, "dream plush water", kGateDead, &PostTell},
    {kRowMotionSense, kTagBase + 9, &PreHostOnly, "motion light", kGateDead, &PostTell},
    {kRowMotionGraph, kTagBase + 10, nullptr, "motion light's end", kTellDead, &PostTell},
    {kRowArgmUse, kTagBase + 11, &PreArgm, "argm take", kDead, &PostTell},
    {kRowRadHit, kTagBase + 12, &PreHostOnly, "radiant argem feed", kGateDead, &PostTell},
    {kRowUnwiseHit, kTagBase + 13, &PreUnwise, "unwise arir feed", kGateDead, &PostUnwise},
    {kRowPotDirt, kTagBase + 14, &PreHostOnly, "fillable pot dirt", kGateDead, &PostTell},
    {kRowPotBroken, kTagBase + 15, &PreHostOnly, "fillable pot break", kGateDead},
    {kRowPotFire, kTagBase + 16, &PreHostOnly, "fillable pot burn", kGateDead},
    {kRowMineCrystal, kTagBase + 18, &PreMine, "crystal mining", kDead, &PostTell},
    {kRowMineQuartz, kTagBase + 19, &PreMine, "quartz mining", kDead, &PostTell},
    {kRowMineVein, kTagBase + 20, &PreMine, "vein mining", kDead, &PostTell},
    {kRowArg2Hit, kTagBase + 17, &PreHostOnly, "Arg2 feed", kGateDead, &PostTell},
    {kRowMynetHit, kTagBase + 28, &PreMynet, "Mynet sparks", kDead, &PostMynet},
};

const PF::Family kFamily = {
    .id = static_cast<uint8_t>(N::PropActFamily::Critter),
    .name = "critter",
    .target = EL::ElementType::Prop,
    .apply = PF::Apply::HostRun,
    .watches = kWatches,
    .watchCount = sizeof(kWatches) / sizeof(kWatches[0]),
    .judge = &Judge,
    .onDisconnect = &OnDisconnect,
    .budget = {4.0f, 2.0f},
    .applyHostRun = &ApplyHostRun,
    .reachUU = 400.0f,     // a press at the use trace's length past the prop's bounds
    .ignoresHold = true,   // a quack or a take does not move its prop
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
}  // namespace coop::prop_act_critter
