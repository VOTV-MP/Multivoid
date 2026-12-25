// coop/creatures/creature_show_host.cpp -- see coop/creatures/creature_show_host.h.
// A show is a native every Blueprint calls, so each has a pre hook whose first question is one word: is a shown run
// open on this thread? Then whose it is, through the gate's scope marks. MTA sends a ped's animation at the server's
// own call (reference/mtasa-blue/Server/mods/deathmatch/logic/CStaticFunctionDefinitions.cpp:4492-4539) and gives a
// joiner the running one with the element
// (reference/mtasa-blue/Server/mods/deathmatch/logic/packets/CEntityAddPacket.cpp:953-960); here the call is the
// Blueprint's, so it is taken at the native.

#include "coop/creatures/creature_show_host.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/creature_show_table.h"
#include "coop/creatures/creature_show_wire.h"
#include "coop/creatures/npc_mirror_brain.h"
#include "coop/creatures/npc_sync.h"  // OnHostNpcSpawnSent
#include "coop/creatures/npc_world_enum.h"  // BirthWaits
#include "coop/dev/show_red.h"  // [dev] the drill's red arms
#include "coop/element/registry.h"
#include "coop/net/intent_bucket.h"
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "creature_look.h"  // Forget
#include "creature_show_looks.h"
#include "npc_mirror_families.h"  // ParkedFamilyOf: ownStates, the looks

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_path.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/ufunction_hook.h"
#include "ue_wrap/engine/creature_presenter.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_skel_physics.h"  // AttachedSpawnPlace
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/facts/function_row.h"

#include <cstring>
#include <unordered_map>
#include <vector>

namespace coop::creature_show_host {
namespace {

namespace N  = coop::net;
namespace B  = coop::npc_mirror_brain;
namespace T  = coop::creature_show_table;
namespace W  = coop::creature_show_wire;
namespace L  = coop::creature_show_looks;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
namespace H  = ue_wrap::ufunction_hook;
namespace CP = ue_wrap::creature_presenter;

// ---- The natives ----

UE_FACT_FN(kRowPlayAt, "creature_show_host", L"GameplayStatics", L"PlaySoundAtLocation", Declared);
UE_FACT_FN(kRowSpawnSoundAt, "creature_show_host", L"GameplayStatics", L"SpawnSoundAtLocation", Declared);
UE_FACT_FN(kRowEmitterAt, "creature_show_host", L"GameplayStatics", L"SpawnEmitterAtLocation", Declared);
UE_FACT_FN(kRowMontage, "creature_show_host", L"PlayMontageCallbackProxy", L"CreateProxyObjectForPlayMontage",
           Declared);
UE_FACT_FN(kRowSoundOn, "creature_show_host", L"GameplayStatics", L"SpawnSoundAttached", Declared);
UE_FACT_FN(kRowAudioPlay, "creature_show_host", L"AudioComponent", L"Play", Declared);
UE_FACT_FN(kRowAudioSetSound, "creature_show_host", L"AudioComponent", L"SetSound", Declared);
UE_FACT_FN(kRowAudioStop, "creature_show_host", L"AudioComponent", L"Stop", Declared);
UE_FACT_FN(kRowActivate, "creature_show_host", L"ActorComponent", L"Activate", Declared);
UE_FACT_FN(kRowDeactivate, "creature_show_host", L"ActorComponent", L"Deactivate", Declared);

// The verbs from kAudioPlay on run on a component. The others name their owner in a parameter; kSoundOn's is its caller.
enum Verb : int {
    kPlayAt, kSpawnSoundAt, kEmitterAt, kMontage, kSoundOn, kAudioPlay, kAudioSetSound, kAudioStop, kActivate,
    kDeactivate, kVerbs
};

enum Param : int {
    kOwner, kAsset, kPlace, kTurn, kScale, kVolume, kPitch, kAtten, kPosition, kSection, kReset, kRule, kParams
};

struct Native {
    const ue_wrap::facts::Function* row;
    const wchar_t* param[kParams];
};
const Native kNative[kVerbs] = {
    {&kRowPlayAt, {L"WorldContextObject", L"Sound", L"Location", nullptr, nullptr, L"VolumeMultiplier",
                   L"PitchMultiplier", L"AttenuationSettings"}},
    {&kRowSpawnSoundAt, {L"WorldContextObject", L"Sound", L"Location", nullptr, nullptr, L"VolumeMultiplier",
                         L"PitchMultiplier", L"AttenuationSettings"}},
    {&kRowEmitterAt, {L"WorldContextObject", L"EmitterTemplate", L"Location", L"Rotation", L"Scale"}},
    {&kRowMontage, {L"InSkeletalMeshComponent", L"MontageToPlay", nullptr, nullptr, nullptr, nullptr, L"PlayRate",
                    nullptr, L"StartingPosition", L"StartingSection"}},
    {&kRowSoundOn, {L"AttachToComponent", L"Sound", L"Location", nullptr, nullptr, L"VolumeMultiplier",
                    L"PitchMultiplier", L"AttenuationSettings", nullptr, nullptr, nullptr, L"LocationType"}},
    {&kRowAudioPlay, {}},
    {&kRowAudioSetSound, {}},
    {&kRowAudioStop, {}},
    {&kRowActivate, {nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
                     L"bReset"}},
    {&kRowDeactivate, {}},
};

struct Installed {
    void* fn = nullptr;
    bool refused = false;
    int32_t at[kParams] = {};
};
Installed g_hook[kVerbs];

// ---- What is kept ----

// One show as the engine's call gave it, before it is encoded by the class's lists.
struct Act {
    uint8_t op = 0;
    bool restart = false;
    bool looping = false;
    void* asset = nullptr;
    void* atten = nullptr;
    void* component = nullptr;
    float place[3] = {};
    float turn[3] = {};
    float scale[3] = {};
    float volume = 0.f;
    float pitch = 0.f;
    float position = 0.f;
    R::FName section{};  // a montage call's starting section; none for a state, placed by its position
    R::FName plays{};    // the section a montage plays or starts
};

// What is kept per creature that has shown something or was enrolled while the hooks are on.
struct Creature {
    ue_wrap::CachedObjRef actor;
    N::IntentBucket acts, states;
    // What is to be read again, for every guest (place 0) or for the guest of a slot alone.
    uint64_t marked[N::kMaxPeers] = {};  // components, by their index in the lists
    uint16_t looksMarked = 0;            // a bit per slot
    uint64_t nextRead = 0;               // no read of the marked before it
    L::Told told;                        // the looks every guest was told
};

// An audio component's verbs inside one shown run, read when the run ends.
struct AudioCall {
    ue_wrap::CachedObjRef creature, component;
    int depth = 0;
    bool restart = false;
    bool stopped = false;
    bool played = false;  // Play or Activate, with no stop after it
};

// An act made inside a birth, kept until the creature's EntitySpawn is sent.
struct BirthAct {
    ue_wrap::CachedObjRef actor;
    Act act;
    bool lost = false;  // [dev] red birth: it is not put on the wire
};

constexpr N::IntentBudget kCreatureBudget{12.f, 8.f};  // a creature's acts, and again its states
constexpr N::IntentBudget kAllBudget{64.f, 64.f};      // all creatures' acts
constexpr int kMaxCalls = 32;
constexpr int kBirthActs = 8;  // of one birth
constexpr size_t kMaxBirthActs = 64;
constexpr size_t kMaxCreatures = 128;  // past it, the ones whose actor died are dropped
constexpr size_t kMaxUnlisted = 32;
constexpr size_t kMaxComponents = 64;  // the marks' width
constexpr uint64_t kRereadMs = 125;    // between two reads of a creature's marked states

N::Session* g_session = nullptr;
bool g_armed = false;
uintptr_t g_runBit = 0, g_shownBit = 0;
std::unordered_map<uint32_t, Creature> g_creatures;  // by eid
AudioCall g_calls[kMaxCalls];
int g_callCount = 0;
std::vector<BirthAct> g_births;
std::vector<void*> g_unlisted;
size_t g_unlistedSaid = 0;
N::IntentBucket g_allActs;
bool g_anyMarked = false;
uint32_t g_sent = 0;
const void* g_struck = nullptr;  // the creature a swing is held round (ScopedSwing)
ue_wrap::FVector g_struckAt{};
int g_swinger = -1;              // that swing's guest; under 1 none
SentObserver g_observer = nullptr;  // [dev] the drill's
bool g_sendingKept = false;         // [dev] an act a birth kept is going out
bool g_losing = false;              // [dev] red birth: that act is not put on the wire

enum class Why : uint8_t {
    NoLists, Kind, Component, Invalid, Budget, Refused, BirthFull, NotEnrolled, CallsFull, Count
};
constexpr const char* kWhyName[static_cast<int>(Why::Count)] = {
    "the class has no lists",
    "its asset is in no list, or another kind",
    "its component is in no member of the class",
    "a value is outside what a guest takes",
    "past the budget of acts",
    "the send was refused",
    "a birth keeps no more acts",
    "the birth it was made in was not enrolled",
    "too many audio components in open runs"};
uint32_t g_dropped[static_cast<int>(Why::Count)] = {};

void Drop(Why why) {
    const uint32_t n = ++g_dropped[static_cast<int>(why)];
    if (n != 1 && n != 2 && n != 4 && n != 8) return;
    UE_LOGW("creature_show: HOST a show was not sent -- %s (%u so far)", kWhyName[static_cast<int>(why)], n);
}

// Named at the next tick: a hook renders no name.
void NoteUnlisted(void* asset) {
    for (void* known : g_unlisted)
        if (known == asset) return;
    if (g_unlisted.size() < kMaxUnlisted) g_unlisted.push_back(asset);
}

bool IsState(const Act& act) {
    return act.op == N::kCreatureShowMontage || act.op == N::kCreatureShowAudioStop ||
           (act.op == N::kCreatureShowAudioPlay && act.looping);
}

Creature& RecordOf(uint32_t eid, void* actor) {
    auto it = g_creatures.find(eid);
    if (it == g_creatures.end()) {
        if (g_creatures.size() >= kMaxCreatures)
            for (auto c = g_creatures.begin(); c != g_creatures.end();)
                c = c->second.actor.Alive() ? std::next(c) : g_creatures.erase(c);
        it = g_creatures.emplace(eid, Creature{}).first;
        it->second.actor.Set(actor);
    } else if (!it->second.actor.Is(actor)) {
        it->second = Creature{};
        it->second.actor.Set(actor);
    }
    return it->second;
}

// ---- Encoding and sending ----

// The place of `asset` among the lists' assets of `kind`, -1 when it is in none; `note` has one in no list named.
int ListedAt(const T::Lists& lists, void* asset, T::AssetKind kind, bool note = true) {
    const int at = T::AssetIndex(lists, asset);
    if (at < 0 && note) NoteUnlisted(asset);
    return at >= 0 && lists.assets[at].kind == kind ? at : -1;
}

bool Encode(const T::Lists& lists, void* creature, uint32_t eid, const Act& act, N::CreatureShowPayload& out) {
    const uint16_t tag = lists.tag;
    int component = -1;
    if (act.component) {
        component = T::ComponentIndex(lists, creature, act.component);
        if (component < 0 || component >= N::kCreatureShowNoComponent) {
            Drop(Why::Component);
            return false;
        }
    }
    const uint8_t at = static_cast<uint8_t>(component);
    int asset = -1;
    switch (act.op) {
    case N::kCreatureShowSoundAt: {
        asset = ListedAt(lists, act.asset, T::AssetKind::Sound);
        const int atten = act.atten ? ListedAt(lists, act.atten, T::AssetKind::Attenuation) : N::kCreatureShowNone;
        if (asset < 0 || atten < 0) break;
        out = W::SoundAt(eid, tag, static_cast<uint16_t>(asset), static_cast<uint16_t>(atten), act.place, act.volume,
                         act.pitch);
        return true;
    }
    case N::kCreatureShowEffectAt:
        asset = ListedAt(lists, act.asset, T::AssetKind::Effect);
        if (asset < 0) break;
        out = W::EffectAt(eid, tag, static_cast<uint16_t>(asset), act.place, act.turn, act.scale);
        return true;
    case N::kCreatureShowMontage: {
        asset = ListedAt(lists, act.asset, T::AssetKind::Montage);
        if (asset < 0) break;
        const int from = CP::MontageSectionIndex(act.asset, act.section);
        const int plays = CP::MontageSectionIndex(act.asset, act.plays);  // a call that names none starts the first
        out = W::Montage(eid, tag, static_cast<uint16_t>(asset), at,
                         from < 0 ? N::kCreatureShowNone : static_cast<uint16_t>(from), act.pitch, act.position,
                         CP::MontageSectionLoops(act.asset, plays < 0 ? 0 : plays));
        return true;
    }
    case N::kCreatureShowAudioPlay:
        // A sound no list holds is the component's own: the copy plays what its component holds.
        asset = act.asset ? ListedAt(lists, act.asset, T::AssetKind::Sound, /*note=*/false) : -1;
        out = W::AudioPlay(eid, tag, asset < 0 ? N::kCreatureShowNone : static_cast<uint16_t>(asset), at, act.volume,
                           act.pitch, act.restart, act.looping);
        return true;
    case N::kCreatureShowAudioStop:
        out = W::AudioStop(eid, tag, at);
        return true;
    case N::kCreatureShowBurst:
        out = W::Burst(eid, tag, at, act.place, act.restart);
        return true;
    default:
        break;
    }
    Drop(Why::Kind);
    return false;
}

// The guest a show passes by: the swinger, for a sound or an effect of the creature he struck placed where he struck.
int SwingerOf(const void* creature, const Act& act) {
    if (g_swinger < 1 || creature != g_struck) return -1;
    if (act.op != N::kCreatureShowSoundAt && act.op != N::kCreatureShowEffectAt) return -1;
    return std::memcmp(act.place, &g_struckAt, sizeof(act.place)) == 0 ? g_swinger : -1;
}

// To `slot`, or to every world-ready guest (-1) but `skip`. With no world-ready guest there is nobody to tell: a joiner
// reads the states.
bool Put(const N::CreatureShowPayload& p, int slot, int skip = -1) {
    N::Session* const s = g_session;
    if (!s) return false;
    if (skip >= 1) {
        if (g_observer) g_observer(p, skip, /*held=*/true);
        if (!s->AnyWorldReadyPeer(skip)) return true;  // the striker is the only guest
    }
    if (g_losing || coop::dev::show_red::SendsNothing()) {
        if (g_observer) g_observer(p, slot, /*held=*/false);
        return true;
    }
    const int length = static_cast<int>(sizeof(p));
    if (slot >= 0) {
        if (!s->SendReliableToSlot(slot, N::ReliableKind::CreatureShow, &p, length)) return false;
    } else {
        if (!s->AnyWorldReadyPeer(skip)) return true;
        if (!s->SendReliable(N::ReliableKind::CreatureShow, &p, length, skip)) return false;
    }
    ++g_sent;
    if (g_observer) g_observer(p, slot, /*held=*/false);
    return true;
}

// Send one show of `creature`. A state that cannot go is marked and read again at a later tick; an act is lost.
void Send(void* creature, uint32_t eid, const Act& act, int slot) {
    const T::Lists* const lists = T::Peek(R::ClassOf(creature));
    if (!lists) return Drop(Why::NoLists);
    N::CreatureShowPayload p{};
    if (!Encode(*lists, creature, eid, act, p)) return;
    if (W::Check(p) != W::Reject::None) return Drop(Why::Invalid);
    Creature& record = RecordOf(eid, creature);
    const uint64_t now = coop::net::NowMs();
    const bool state = IsState(act);
    const bool affordable = state ? record.states.Take(kCreatureBudget, now)
                                  : record.acts.Take(kCreatureBudget, now) && g_allActs.Take(kAllBudget, now);
    if (affordable && Put(p, slot, slot < 0 ? SwingerOf(creature, act) : -1)) return;
    if (!state) return Drop(affordable ? Why::Refused : Why::Budget);
    if (p.component < kMaxComponents) record.marked[slot < 0 ? 0 : slot] |= uint64_t{1} << p.component;
    g_anyMarked = true;
}

void KeepBirth(void* creature, const Act& act) {
    int held = 0;
    for (const BirthAct& b : g_births)
        if (b.actor.Is(creature)) ++held;
    if (held >= kBirthActs || g_births.size() >= kMaxBirthActs) return Drop(Why::BirthFull);
    g_births.emplace_back();
    g_births.back().actor.Set(creature);
    g_births.back().act = act;
    g_births.back().lost = coop::dev::show_red::DropsBirthActs();
}

// A show at its call: sent for an enrolled creature, an act kept for one whose birth waits (its states are read from it
// once it is enrolled).
void Emit(void* creature, const Act& act) {
    const coop::element::ElementId eid = coop::element::Registry::Get().EidForActor(creature);
    if (eid != coop::element::kInvalidId) return Send(creature, static_cast<uint32_t>(eid), act, -1);
    if (!IsState(act) && coop::npc_world_enum::BirthWaits(creature)) KeepBirth(creature, act);
}

// ---- The hooks ----

// The creature that `object` is, or is a component of, whose innermost marked run is a shown one, and that run's depth.
void* ShownCreature(void* object, int& depth) {
    for (int i = 0; object && i < 2; ++i, object = R::OuterOf(object)) {
        uintptr_t bits = 0;
        depth = sg::FindMarkedScope(object, g_runBit, &bits);
        if (depth > 0) return (bits & g_shownBit) ? object : nullptr;
    }
    return nullptr;
}

void NoteAudio(int verb, void* creature, void* component, int depth, bool reset) {
    AudioCall* call = nullptr;
    for (int i = 0; i < g_callCount && !call; ++i)
        if (g_calls[i].depth == depth && g_calls[i].component.Is(component)) call = &g_calls[i];
    if (!call) {
        if (g_callCount >= kMaxCalls) return Drop(Why::CallsFull);
        call = &g_calls[g_callCount++];
        *call = AudioCall{};
        call->creature.Set(creature);
        call->component.Set(component);
        call->depth = depth;
    }
    if (verb == kAudioStop || verb == kDeactivate) {
        call->stopped = true;
        call->played = false;
    } else if (verb == kAudioPlay || verb == kActivate) {
        call->stopped = false;
        call->played = true;
        call->restart = call->restart || verb == kAudioPlay || reset;
    } else if (!call->restart) {  // SetSound starts a playing component over
        call->restart = ue_wrap::engine::IsAudioComponentPlaying(component);
    }
}

void OnComponentCall(int verb, void* component, const uint8_t* parms) {
    int depth = 0;
    void* const creature = ShownCreature(component, depth);
    if (!creature) return;
    const bool reset = H::ReadParam<uint8_t>(parms, g_hook[verb].at[kReset], 0) != 0;
    if (verb == kActivate || verb == kDeactivate) {
        // Activation of any other class of component (movement, light, shape) is no show.
        if (CP::IsAudioComponent(component)) return NoteAudio(verb, creature, component, depth, reset);
        if (verb != kActivate || !CP::IsParticleComponent(component)) return;
        Act act;
        act.op = N::kCreatureShowBurst;
        act.component = component;
        act.restart = reset;
        const ue_wrap::FVector relative = ue_wrap::engine::GetComponentRelativeLocation(component);
        std::memcpy(act.place, &relative, sizeof(act.place));
        return Emit(creature, act);
    }
    NoteAudio(verb, creature, component, depth, reset);
}

// A sound spawned on a component, as the world place it starts at: a guest plays it there once. False: nothing is sent.
// A looping one is not: a place cannot follow the thing and nothing would stop it. [dev] follower_red=meow: none is.
bool PlaceAttached(Act& act, void* component, const uint8_t* parms, ue_wrap::FVector& place) {
    static const bool s_red = coop::config::ResolveEnum(::coop::config_registry::rows::follower_red) == "meow";
    float duration = 0.f;
    CP::ReadSound(act.asset, duration, act.looping);
    static uint32_t s_looping = 0;
    if (act.looping && s_looping++ == 0) UE_LOGW("creature_show: HOST a looping attached sound is not sent (said once)");
    const uint8_t type = H::ReadParam<uint8_t>(parms, g_hook[kSoundOn].at[kRule], 0);
    return !s_red && !act.looping && ue_wrap::engine::AttachedSpawnPlace(component, type, place);
}

void OnCall(int verb, void* context, void* caller, const uint8_t* parms) {
    if (verb >= kAudioPlay) return OnComponentCall(verb, context, parms);
    const int32_t* const at = g_hook[verb].at;
    void* const owner = H::ReadParam<void*>(parms, at[kOwner], nullptr);
    int depth = 0;
    // A sound spawned on a component is its caller's show: a stolen thing is no part of the creature. A library's own
    // call (a footstep) has the library as its object and is not sent: the copy makes that step itself.
    void* const creature = ShownCreature(verb == kSoundOn ? caller : owner, depth);
    if (!creature) return;
    Act act;
    act.asset = H::ReadParam<void*>(parms, at[kAsset], nullptr);
    if (!act.asset) return;  // the call plays nothing
    ue_wrap::FVector place = H::ReadParam<ue_wrap::FVector>(parms, at[kPlace], {});
    if (verb == kSoundOn && !PlaceAttached(act, owner, parms, place)) return;
    std::memcpy(act.place, &place, sizeof(act.place));
    if (verb == kEmitterAt) {
        act.op = N::kCreatureShowEffectAt;
        const ue_wrap::FRotator turn = H::ReadParam<ue_wrap::FRotator>(parms, at[kTurn], {});
        const ue_wrap::FVector scale = H::ReadParam<ue_wrap::FVector>(parms, at[kScale], {});
        std::memcpy(act.turn, &turn, sizeof(act.turn));
        std::memcpy(act.scale, &scale, sizeof(act.scale));
    } else if (verb == kMontage) {
        act.op = N::kCreatureShowMontage;
        act.component = owner;
        act.pitch = H::ReadParam<float>(parms, at[kPitch], 1.f);
        act.position = H::ReadParam<float>(parms, at[kPosition], 0.f);
        act.section = H::ReadParam<R::FName>(parms, at[kSection], R::FName{});
        act.plays = act.section;
    } else {
        act.op = N::kCreatureShowSoundAt;
        act.volume = H::ReadParam<float>(parms, at[kVolume], 1.f);
        act.pitch = H::ReadParam<float>(parms, at[kPitch], 1.f);
        act.atten = H::ReadParam<void*>(parms, at[kAtten], nullptr);
    }
    Emit(creature, act);
}

template <int V>
sg::Verdict Pre(void* context, void* sourceObject, const uint8_t* parms) {
    if (sg::ChainBits() & g_shownBit) OnCall(V, context, sourceObject, parms);
    return sg::Verdict::Run;
}
constexpr H::PreNativeCallback kPre[kVerbs] = {&Pre<0>, &Pre<1>, &Pre<2>, &Pre<3>, &Pre<4>,
                                               &Pre<5>, &Pre<6>, &Pre<7>, &Pre<8>, &Pre<9>};

// Install what is not in yet, disarmed; the number that are in.
int InstallHooks() {
    int in = 0;
    for (int v = 0; v < kVerbs; ++v) {
        Installed& hook = g_hook[v];
        if (hook.fn) ++in;
        if (hook.fn || hook.refused) continue;
        const ue_wrap::facts::Resolved fn = ue_wrap::facts::Resolve(*kNative[v].row);
        if (!fn) continue;
        for (int p = 0; p < kParams; ++p) {
            const wchar_t* const name = kNative[v].param[p];
            hook.at[p] = name ? R::FindParamOffset(fn.Fn(), name) : -1;
            if (name && hook.at[p] < 0)
                UE_LOGW("creature_show: HOST %ls has no parameter %ls -- it reads as default", kNative[v].row->Name(),
                        name);
        }
        if (!H::InstallPreHook(fn, kPre[v], /*armed=*/false)) {
            hook.refused = true;
            UE_LOGE("creature_show: HOST the pre hook on %ls was refused -- its shows are not sent",
                    kNative[v].row->Name());
            continue;
        }
        hook.fn = fn.Fn();
        ++in;
    }
    return in;
}

void SetHooksArmed(bool armed) {
    for (int v = 0; v < kVerbs; ++v)
        if (g_hook[v].fn) H::SetArmed(g_hook[v].fn, kPre[v], armed);
}

// ---- Reading states ----

// The state of the component at `index`. A read for a joiner or a birth says what plays for good; a read of a marked
// component says what it is now, a stop included.
void SendState(void* creature, uint32_t eid, const T::Lists& lists, size_t index, int slot, bool marked) {
    void* const component =
        *reinterpret_cast<void**>(static_cast<uint8_t*>(creature) + lists.components[index].offset);
    if (!component || !R::IsLive(component)) return;
    Act act;
    act.component = component;
    if (CP::IsMeshComponent(component)) {
        CP::PlayingMontage playing{};
        if (!CP::ActiveMontage(component, playing)) return;
        act.op = N::kCreatureShowMontage;
        act.asset = playing.montage;
        act.pitch = playing.rate;
        act.position = playing.position;  // absolute in the montage: it places the copy in its section
        act.plays = playing.section;
    } else if (CP::IsAudioComponent(component)) {
        if (ue_wrap::engine::IsAudioComponentPlaying(component)) {
            act.op = N::kCreatureShowAudioPlay;
            act.asset = CP::AudioSound(component);
            act.volume = CP::AudioVolume(component);
            act.pitch = CP::AudioPitch(component);
            float duration = 0.f;
            CP::ReadSound(act.asset, duration, act.looping);
            if (!act.looping && !marked) return;
        } else {
            if (!marked) return;
            act.op = N::kCreatureShowAudioStop;
        }
    } else {
        return;
    }
    Send(creature, eid, act, slot);
}

// The row's looks: the changed ones to every guest, or all of them to the joiner of `slot` or behind a birth.
void SendLooks(void* creature, uint32_t eid, const B::Family& family, int slot, bool all) {
    if (!family.lookCount) return;
    Creature& record = RecordOf(eid, creature);
    // While any guest is still owed the whole set, no single row goes ahead of it: the retry gives everybody the set.
    if (!all && record.looksMarked) {
        record.looksMarked |= 1u;
        g_anyMarked = true;
        return;
    }
    const T::Lists* const lists = T::Peek(R::ClassOf(creature));
    const L::Way way{lists, record.states, kCreatureBudget,
                     [](const N::CreatureShowPayload& p, int to) { return Put(p, to); },
                     [] { Drop(Why::Invalid); }};
    if (!L::Send(creature, eid, family, slot, all, record.told, way)) {
        record.looksMarked |= static_cast<uint16_t>(1u << (slot < 0 ? 0 : slot));
        g_anyMarked = true;
    }
}

// Everything the creature holds as a state, read from it.
void SendStates(void* creature, uint32_t eid, const B::Family& family, int slot) {
    if (slot >= 0 && coop::dev::show_red::DropsStates()) return;
    // The looks first: a new mesh starts its animation over, so it is worn before any montage is played on it.
    SendLooks(creature, eid, family, slot, /*all=*/true);
    const T::Lists* const lists = T::Peek(R::ClassOf(creature));
    if (lists && !family.ownStates)
        for (size_t i = 0; i < lists->components.size() && i < kMaxComponents; ++i)
            SendState(creature, eid, *lists, i, slot, /*marked=*/false);
}

bool Marked(const Creature& record) {
    for (const uint64_t m : record.marked)
        if (m) return true;
    return record.looksMarked != 0;
}

// The marked states, each read for whom it did not reach; a creature's once in kRereadMs at most, asked first.
void ReadMarked() {
    g_anyMarked = false;
    const uint64_t now = coop::net::NowMs();
    for (auto& [eid, record] : g_creatures) {
        if (!Marked(record)) continue;
        if (now < record.nextRead) {
            g_anyMarked = true;
            continue;
        }
        record.nextRead = now + kRereadMs;
        void* const creature = record.actor.Get();
        if (!creature) continue;
        const T::Lists* const lists = T::Peek(R::ClassOf(creature));
        const B::Family* const family = B::ParkedFamilyOf(R::ClassOf(creature));
        for (int who = 0; who < N::kMaxPeers; ++who) {
            const uint64_t marked = record.marked[who];
            const bool looks = (record.looksMarked & (1u << who)) != 0;
            record.marked[who] = 0;
            record.looksMarked &= static_cast<uint16_t>(~(1u << who));
            if (!family) continue;
            const int slot = who ? who : -1;
            if (looks) SendLooks(creature, eid, *family, slot, /*all=*/true);
            if (lists)
                for (size_t i = 0; i < lists->components.size() && i < kMaxComponents; ++i)
                    if (marked & (uint64_t{1} << i)) SendState(creature, eid, *lists, i, slot, /*marked=*/true);
        }
    }
}

// ---- The subscriptions ----

// A creature's EntitySpawn was sent (or had nobody to go to): its lists are built here, outside any hook; what its
// birth showed goes behind the spawn, then its states.
void OnSpawnSent(uint32_t eid, void* actor, const char* /*className*/, size_t /*classLen*/, bool sent, int slot) {
    if (!g_armed || !actor) return;
    void* const cls = R::ClassOf(actor);
    const B::Family* const family = cls ? B::ParkedFamilyOf(cls) : nullptr;
    if (!family) return;
    T::Of(cls);  // a class whose lists fail still sends its asset-less looks
    RecordOf(eid, actor);
    if (slot < 0) {
        for (auto b = g_births.begin(); b != g_births.end();) {
            if (!b->actor.Is(actor)) {
                ++b;
                continue;
            }
            if (sent) {
                g_sendingKept = true;
                g_losing = b->lost;
                Send(actor, eid, b->act, -1);
                g_sendingKept = false;
                g_losing = false;
            }
            b = g_births.erase(b);
        }
    }
    if (sent) SendStates(actor, eid, *family, slot);
}

void OnRunBegin(void* /*creature*/, int32_t /*entry*/, int /*depth*/, B::Listing /*listing*/, bool /*shown*/) {
    // With no marked run above it, what is still recorded was left by a run that never ended.
    if (g_callCount && !(sg::ChainBits() & g_runBit)) g_callCount = 0;
}

void OnRunEnd(void* creature, int depth) {
    if (!g_armed) return;
    for (int i = 0; i < g_callCount;) {
        AudioCall& call = g_calls[i];
        if (call.depth != depth || !call.creature.Is(creature)) {
            ++i;
            continue;
        }
        if (void* const component = call.component.Get()) {
            Act act;
            act.component = component;
            // A one-shot out of the host's hearing ends at once: it was played all the same.
            if (call.played || ue_wrap::engine::IsAudioComponentPlaying(component)) {
                act.op = N::kCreatureShowAudioPlay;
                act.restart = call.restart;
                act.asset = CP::AudioSound(component);
                act.volume = CP::AudioVolume(component);
                act.pitch = CP::AudioPitch(component);
                float duration = 0.f;
                CP::ReadSound(act.asset, duration, act.looping);
                Emit(creature, act);
            } else if (call.stopped) {
                act.op = N::kCreatureShowAudioStop;
                Emit(creature, act);
            }
        }
        call = g_calls[--g_callCount];
    }
    const B::Family* const family = B::ParkedFamilyOf(R::ClassOf(creature));
    if (!family || !family->lookCount) return;
    // The looks are read when the creature's whole run is over. A run may run the graph again inside itself (a
    // timeline's first update comes while the call that plays it is still on the stack), and in the middle of it the
    // creature is half changed: shown, its climb not yet started. A post runs after its own scope ended, so a marked
    // run of this creature found here is one above this one.
    if (sg::FindMarkedScope(creature, g_runBit, nullptr) > 0) return;
    const coop::element::ElementId eid = coop::element::Registry::Get().EidForActor(creature);
    if (eid != coop::element::kInvalidId)
        SendLooks(creature, static_cast<uint32_t>(eid), *family, -1, /*all=*/false);
}

void Clear() {
    g_creatures.clear();
    g_callCount = 0;
    g_births.clear();
    g_unlisted.clear();
    g_unlistedSaid = 0;
    coop::creature_look::Forget();
    g_allActs.Reset();
    g_anyMarked = false;
}

void OnWorldChange() noexcept { Clear(); }

}  // namespace

void Install(N::Session* session) {
    g_session = session;
    static bool s_done = false;
    if (s_done) return;
    s_done = true;
    g_births.reserve(kMaxBirthActs);
    g_unlisted.reserve(kMaxUnlisted);
    if (!coop::npc_sync::OnHostNpcSpawnSent(&OnSpawnSent))
        UE_LOGE("creature_show: HOST no spawn-sent subscription -- a birth's shows and a joiner's states are not sent");
    B::SetShowRunListeners(&OnRunBegin, &OnRunEnd);
    B::SetBirthWaits(&coop::npc_world_enum::BirthWaits);
    ue_wrap::world_identity::AddWorldChangeListener(&OnWorldChange);
}

void Arm() {
    N::Session* const s = g_session;
    if (g_armed || !s || s->role() != N::Role::Host) return;
    if (!B::SetShowMarks(true)) {
        UE_LOGE("creature_show: HOST no scope bit is left -- no creature's show is sent");
        return;
    }
    g_runBit = B::HostRunBit();
    g_shownBit = B::HostShownBit();
    // The component classes resolve here, so a hook's class test looks nothing up.
    CP::IsAudioComponent(nullptr);
    CP::IsParticleComponent(nullptr);
    CP::IsMeshComponent(nullptr);
    const int hooks = InstallHooks();
    g_armed = true;
    SetHooksArmed(true);
    UE_LOGI("creature_show: HOST armed -- %d of %d natives hooked", hooks, static_cast<int>(kVerbs));
}

void Tick() {
    if (!g_armed) return;
    for (auto b = g_births.begin(); b != g_births.end();) {
        void* const actor = b->actor.Get();
        if (actor && coop::npc_world_enum::BirthWaits(actor)) {
            ++b;
            continue;
        }
        Drop(Why::NotEnrolled);
        b = g_births.erase(b);
    }
    if (g_anyMarked) ReadMarked();
    for (; g_unlistedSaid < g_unlisted.size(); ++g_unlistedSaid) {
        void* const asset = g_unlisted[g_unlistedSaid];
        if (R::IsLive(asset))
            UE_LOGW("creature_show: HOST %ls is in no list of its creature's class -- it is not named to the guests "
                    "(said once)", ue_wrap::object_path::Of(asset).c_str());
    }
}

void OnDisconnect() {
    if (g_armed) {
        g_armed = false;
        SetHooksArmed(false);
        B::SetShowMarks(false);
        uint32_t dropped = 0;
        for (uint32_t n : g_dropped) dropped += n;
        const L::Cost cost = L::TakeCost();
        UE_LOGI("creature_show: HOST disarmed -- %u show(s) sent, %u not sent; %u look(s) read in %llu us", g_sent,
                dropped, cost.reads, static_cast<unsigned long long>(cost.nanos / 1000));
    }
    for (uint32_t& n : g_dropped) n = 0;
    g_sent = 0;
    Clear();
}

void OnPeerLeft(int slot) {
    if (slot <= 0 || slot >= N::kMaxPeers) return;
    for (auto& [eid, record] : g_creatures) {
        record.marked[slot] = 0;
        record.looksMarked &= static_cast<uint16_t>(~(1u << slot));
    }
}

ScopedSwing::ScopedSwing(const void* creature, const ue_wrap::FVector& struck, int slot)
    : before_(g_struck), beforeStruck_(g_struckAt), beforeSlot_(g_swinger) {
    g_struck = creature;
    g_struckAt = struck;
    g_swinger = slot;
}

ScopedSwing::~ScopedSwing() {
    g_struck = before_;
    g_struckAt = beforeStruck_;
    g_swinger = beforeSlot_;
}

void SetSentObserver(SentObserver observer) { g_observer = observer; }

bool SendingKept() { return g_sendingKept; }

}  // namespace coop::creature_show_host
