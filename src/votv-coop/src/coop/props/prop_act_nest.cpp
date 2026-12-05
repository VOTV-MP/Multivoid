// coop/props/prop_act_nest.cpp -- the wasp nest (family 18) and the dodecahedron (family 19) of prop_act's registry: what wakes
// each is the host's state.
//
// 0.9.0n prop_waspnest_C: `hitted` (a hit, a dig) sets `active`, shows its swarm cloud and buzz and starts a loop that mints a
// waspSwarm_C; `enterWater` clears `active` and turns the cloud and buzz off. prop_dodec_C: fire damage past 300 runs
// `activate(true)`, which sets `isActive`, enables its tick and starts its glow; the tick lifts it and a timer mints a
// doohickeyLazer_C per shot, and when the shots are spent the tick fades its light and runs `activate(false)`. Each copy woke on
// what its own machine saw. The host's copy is the one writer (a client's PRE cancels these bodies, the host's POST tells the
// state engine) and a copy takes the byte through the game's own presentation, never the bodies: the swarms and lasers are the
// host's, on the world-actor lane. A client's own hit wakes nothing until the host's authority over a client's hit is built.
// Prior art for the shape: MTA's element data, set on the server and broadcast on change (CGame.cpp:2768).

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_nest.h"
#include "coop/props/prop_act_request.h"
#include "coop/props/prop_act_state.h"
#include "coop/props/prop_record_claims.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <cstdint>
#include <unordered_set>

namespace coop::prop_act_nest {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace EL = coop::element;
namespace sg = ue_wrap::script_gate;
namespace RQ = coop::prop_act_request;
namespace PF = coop::prop_act_families;
namespace CC = ue_wrap::component_calls;

UE_FACT_FN(kRowHitted, "prop_act_nest", L"prop_waspnest_C", L"hitted", Declared);
UE_FACT_FN(kRowWater, "prop_act_nest", L"prop_waspnest_C", L"enterWater", Declared);
UE_FACT_FN(kRowNestGraph, "prop_act_nest", L"prop_waspnest_C", L"ExecuteUbergraph_prop_waspnest", Declared);
constexpr int kTagHitted = 0x504E5701, kTagWater = 0x504E5702, kTagNestGraph = 0x504E5703;   // "PNW" 1, 2 and 3
// The ubergraph's resumes after a latent Delay (the bytecode's `$skip` linkages, verified in the offsets dump): the begin play's
// Delay(0) resumes at 565, which shows the cloud and buzz of an awake nest and then, when `bees` is set, mints three swarms (or
// else waits into the loop), and the loop's own Delay resumes at 35, which mints a swarm and waits again.
constexpr int32_t kLoopEntry = 35, kBeginEntry = 565;

constexpr const wchar_t* kNest = L"prop_waspnest_C";
constexpr const wchar_t* kNestClasses[] = {kNest, nullptr};
constexpr const char* kHittedDead = "a client's wasp nest wakes on its own hit and the host's wake is told to no client";
constexpr const char* kWaterDead = "a client's wasp nest is put out by its own water and the host's is told to no client";
constexpr const char* kLoopDead = "a client's wasp nest awake at its begin play mints its own swarms, whose births are refused";

UE_FACT_FN(kRowActivate, "prop_act_nest", L"prop_dodec_C", L"activate", Declared);
constexpr int kTagActivate = 0x50444F01;   // "PDO" 1

constexpr const wchar_t* kDodec = L"prop_dodec_C";
constexpr const wchar_t* kDodecClasses[] = {kDodec, nullptr};
constexpr const char* kActivateDead = "a client's dodecahedron is woken by its own fire damage and the host's is told to no client";

// The dodecahedron's state is `isActive`. Its light's class default intensity is 0 and the shutdown fade (the BP's label 1511,
// 1500 * power^2) ends at 0 too, so a woken and shut-down copy and a never-woken one look the same: the byte is two values.
constexpr float kFadeEnd = 0.0f;

Counts g_counts;
bool g_nestSaid = false, g_dodecSaid = false;
std::unordered_set<uintptr_t> g_writeSeen;   // the (nest, value) pairs whose write read its components back once, this session

R::BoolOffset s_active(L"active"), s_isActive(L"isActive");
R::InstanceOffset s_cloud(L"ParticleSystem"), s_cue(L"wasps_Cue");
R::InstanceOffset s_glow(L"eff_doohickey"), s_light(L"PointLight");

// The red of the verb drill's own-call legs (prop_act_client_writers_on), read once: a client's copy runs the bodies that write the
// host's states, so the drill's nest and dodecahedron legs must say FAIL.
bool WritersOn() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_act_client_writers_on);
    return s;
}

bool ReadFlag(void* o, R::BoolOffset& f, bool& on) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!o || !f.Of(o, off, mask)) return false;
    on = (*(static_cast<const uint8_t*>(o) + off) & mask) != 0;
    return true;
}

void WriteFlag(void* o, R::BoolOffset& f, bool on) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!o || !f.Of(o, off, mask)) return;
    uint8_t& b = *(static_cast<uint8_t*>(o) + off);
    b = on ? static_cast<uint8_t>(b | mask) : static_cast<uint8_t>(b & ~mask);
}

// The component an object property of the prop names, or null while it is none or not live.
void* ComponentOf(void* o, R::InstanceOffset& f) {
    const int32_t off = o ? f.Of(o) : -1;
    void* const v = off >= 0 ? *reinterpret_cast<void**>(static_cast<char*>(o) + off) : nullptr;
    return v && R::IsLive(v) ? v : nullptr;
}

// A copy the host owns, on a client: the host's body alone writes its state. A copy the host does not own is the game's.
bool PeerCopy(void* o) {
    N::Session* const s = RQ::internal::LinkedSession();
    EL::ElementId eid = EL::kInvalidId;
    return s && s->role() == N::Role::Client && o && PF::SharedTarget(o, EL::ElementType::Prop, eid);
}

// ---- the state ----

// The cloud and the buzz as the game's own `active` shows them: SetActive, with a reset when turned on (entry 565 turns them on,
// `enterWater` off; a copy of the host's takes the same calls).
bool ShowCloud(void* cloud, void* cue, bool on) {
    const bool cloudOk = CC::SetActive(cloud, on, on);
    const bool cueOk = CC::SetActive(cue, on, on);
    return cloudOk && cueOk;
}

// Whether the component is active, as the engine's own `IsActive` reads it; false when it did not read.
bool CompActive(void* comp, bool& on) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(comp), L"IsActive"));
    if (!f.valid() || !ue_wrap::Call(comp, f)) return false;
    on = f.Get<bool>(L"ReturnValue");
    return true;
}

bool ReadNest(void* prop, uint8_t* buf, uint8_t& len) {
    bool on = false;
    if (!ReadFlag(prop, s_active, on)) return false;
    buf[0] = on ? 1 : 0;
    len = 1;
    return true;
}

// CLIENT: the host's wake onto this copy. `hitted` is never called: it would start the swarm loop. The cloud and the buzz are the
// two components the game itself turns on and off with `active` (entry 565 of its graph; `enterWater`'s body). A live and a joiner's
// write are the same: the nest has no transition. Once per copy the evidence line says what the engine reads back.
bool WriteNest(void* prop, const uint8_t* buf, uint8_t len, bool /*join*/) {
    if (len != 1) return false;
    void* const cloud = ComponentOf(prop, s_cloud);
    void* const cue = ComponentOf(prop, s_cue);
    if (!cloud || !cue) return false;
    const bool on = buf[0] != 0;
    WriteFlag(prop, s_active, on);
    const bool ok = ShowCloud(cloud, cue, on);
    if (g_writeSeen.insert(reinterpret_cast<uintptr_t>(prop) | (on ? 1u : 0u)).second) {   // an actor is 8-aligned: bit 0 is free
        bool cloudOn = false, cueOn = false;
        const bool read = CompActive(cloud, cloudOn) && CompActive(cue, cueOn);
        UE_LOGI("prop_act_nest: CLIENT nest %p written active=%d: cloud IsActive=%d cue IsActive=%d read=%d (once per copy and value)",
                prop, on ? 1 : 0, cloudOn ? 1 : 0, cueOn ? 1 : 0, read ? 1 : 0);
    }
    return ok;
}

bool ValidNest(const uint8_t* buf, uint8_t len) { return len == 1 && buf[0] <= 1; }

bool SetIntensity(void* light, float v) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(light), L"SetIntensity"));
    return f.valid() && f.Set<float>(L"NewIntensity", v) && ue_wrap::Call(light, f);
}

bool ReadDodec(void* prop, uint8_t* buf, uint8_t& len) {
    bool active = false;
    if (!ReadFlag(prop, s_isActive, active)) return false;
    buf[0] = active ? 1 : 0;
    len = 1;
    return true;
}

// CLIENT: the host's state onto this copy. `isActive` and the glow follow it, and a false write puts the light at the fade's end
// (0), a joiner's included. The tick is never touched: it lifts the dodecahedron, runs the fade and arms `startFire`, whose laser is
// the host's. The collision follows `flameBase`, not `isActive`, so it is left to the game.
bool WriteDodec(void* prop, const uint8_t* buf, uint8_t len, bool /*join*/) {
    if (len != 1) return false;
    void* const glow = ComponentOf(prop, s_glow);
    void* const light = ComponentOf(prop, s_light);
    if (!glow || !light) return false;
    const bool on = buf[0] != 0;
    WriteFlag(prop, s_isActive, on);
    bool ok = CC::SetActive(glow, on, false);
    if (!on) ok = SetIntensity(light, kFadeEnd) && ok;
    return ok;
}

bool ValidDodec(const uint8_t* buf, uint8_t len) { return len == 1 && buf[0] <= 1; }

// ---- the watches ----

// CLIENT: the bodies that write `active` are the host's: a client's copy runs neither, whatever reaches it (a hit, a dig, a
// physics damage, a water volume's overlap).
sg::Verdict PreNest(const sg::Call& c) {
    if (!PeerCopy(c.object) || WritersOn()) return sg::Verdict::Run;
    ++g_counts.nestCancelled;
    if (!g_nestSaid) {
        g_nestSaid = true;
        UE_LOGI("prop_act_nest: CLIENT a wasp nest's own wake or soak is cancelled (the host's nest writes `active`; said once)");
    }
    return sg::Verdict::Cancel;
}

sg::EntryReader g_graphEntry;
bool g_loopSaid = false;   // said once a process: the loop's resumes are many

// CLIENT: the swarms are the host's. Entry 565 shows `active` and then mints swarms (`bees`) or starts the loop, and entry 35 is
// the loop; both are cancelled on a copy the host owns (the world-actor lane refuses the births). The one thing of 565 a copy
// keeps is the begin play's presentation: it is shown here, just before the cancel, from the copy's current `active` -- the
// moment the game itself activates the pair, after the components are registered. A false `active` leaves them as they are.
sg::Verdict PreNestGraph(const sg::Call& c) {
    if (!c.object || WritersOn()) return sg::Verdict::Run;
    const int32_t entry = g_graphEntry.Of(c);
    if (entry != kLoopEntry && entry != kBeginEntry) return sg::Verdict::Run;
    if (!PeerCopy(c.object)) return sg::Verdict::Run;
    if (entry == kBeginEntry) {
        bool on = false;
        void* const cloud = ComponentOf(c.object, s_cloud);
        void* const cue = ComponentOf(c.object, s_cue);
        if (cloud && cue && ReadFlag(c.object, s_active, on) && on) ShowCloud(cloud, cue, true);
    }
    if (!g_loopSaid) {
        g_loopSaid = true;
        UE_LOGI("prop_act_nest: CLIENT a wasp nest's own swarms are cancelled at its entry %d (the host's; said once)", entry);
    }
    return sg::Verdict::Cancel;
}

// CLIENT: `activate` is the host's: a fire's damage reaches it on a copy as well, and a copy that woke itself would run the tick.
sg::Verdict PreDodec(const sg::Call& c) {
    if (!PeerCopy(c.object) || WritersOn()) return sg::Verdict::Run;
    ++g_counts.dodecCancelled;
    if (!g_dodecSaid) {
        g_dodecSaid = true;
        UE_LOGI("prop_act_nest: CLIENT a dodecahedron's own `activate` is cancelled (the host's writes `isActive`; said once)");
    }
    return sg::Verdict::Cancel;
}

// HOST: the body ran, whoever reached it: the state is told when it moved.
void PostChanged(const sg::Call& c) {
    N::Session* const s = RQ::internal::LinkedSession();
    if (s && s->role() == N::Role::Host && c.object) coop::prop_act_state::Changed(c.object);
}

// ---- the registry's entry ----

// The fields the nest's state owns of its save record, on every peer: `loadData` writes `active` from bools[1][1], and a copy
// born from a record would start the BP's own loop (its BeginPlay entry 565 reads `active`). The state kind is the only writer.
void Install() {
    using ue_wrap::save_record::RecordGroup;
    coop::prop_record_claims::DeclareFieldsOwnedElsewhere(kNest, {{RecordGroup::Bools, 1, 1, 1}},
                                                          coop::prop_record_claims::KeepScope::EveryPeer);
}

// The session ended: this session's counts and its once-said line go.
void OnDisconnect() {
    g_counts = Counts{};
    g_nestSaid = false;
    g_dodecSaid = false;
    g_writeSeen.clear();
}

const PF::WatchDef kNestWatches[] = {{kRowHitted, kTagHitted, &PreNest, "wasp nest wake", kHittedDead, &PostChanged},
                                     {kRowWater, kTagWater, &PreNest, "wasp nest soak", kWaterDead, &PostChanged},
                                     {kRowNestGraph, kTagNestGraph, &PreNestGraph, "wasp nest swarm loop", kLoopDead, nullptr}};
const PF::WatchDef kDodecWatches[] = {{kRowActivate, kTagActivate, &PreDodec, "dodecahedron activate", kActivateDead, &PostChanged}};

const PF::Family kNestFamily = {
    .id = static_cast<uint8_t>(N::PropActFamily::WaspNest),
    .name = "wasp nest",
    .target = EL::ElementType::Prop,
    .apply = PF::Apply::None,
    .watches = kNestWatches,
    .watchCount = 3,
    .onDisconnect = &OnDisconnect,   // the one reset of this file's counts, for both families
    .stateKind = kNestKind,
    .stateClasses = kNestClasses,
    .read = &ReadNest,
    .write = &WriteNest,
    .valid = &ValidNest,
    .install = &Install,
};
const PF::Registrar kRegisterNest(kNestFamily);

const PF::Family kDodecFamily = {
    .id = static_cast<uint8_t>(N::PropActFamily::Dodec),
    .name = "dodecahedron",
    .target = EL::ElementType::Prop,
    .apply = PF::Apply::None,
    .watches = kDodecWatches,
    .watchCount = 1,
    .stateKind = kDodecKind,
    .stateClasses = kDodecClasses,
    .read = &ReadDodec,
    .write = &WriteDodec,
    .valid = &ValidDodec,
};
const PF::Registrar kRegisterDodec(kDodecFamily);

}  // namespace

Counts Read() { return g_counts; }

}  // namespace coop::prop_act_nest
