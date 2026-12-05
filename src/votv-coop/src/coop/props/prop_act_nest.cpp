// coop/props/prop_act_nest.cpp -- the wasp nest (family 18) of prop_act's registry: its wake is the host's state.
//
// 0.9.0n prop_waspnest_C: `hitted` (a hit, a dig, a physics damage) sets `active`, shows its swarm cloud (`ParticleSystem`) and
// buzz (`wasps_Cue`) and starts a loop that mints a waspSwarm_C while player 0 is near; `enterWater` clears `active` and turns
// the cloud and the buzz off (the one clear but its load). Each copy woke on the hit its own machine saw. The host's copy is the one
// writer (a client's PRE cancels both bodies), the host's POST tells the state engine, and a client's copy takes the byte by
// setting `active` and turning the cloud and the buzz on or off with it: the game's own presentation of the wake, with no swarm
// loop of its own, since the swarms are the host's (they cross on the world-actor lane). `loadData` writes `active` from the
// record, so the field is declared owned elsewhere on every peer; a joiner takes the host's level in its snapshot, with no
// transition. A client's own hit wakes nothing until the host's authority over a client's hit is built.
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

#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <cstdint>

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
constexpr int kTagHitted = 0x504E5701, kTagWater = 0x504E5702;   // "PNW" 1 and 2

constexpr const wchar_t* kNest = L"prop_waspnest_C";
constexpr const wchar_t* kNestClasses[] = {kNest, nullptr};
constexpr const char* kHittedDead = "a client's wasp nest wakes on its own hit and the host's wake is told to no client";
constexpr const char* kWaterDead = "a client's wasp nest is put out by its own water and the host's is told to no client";

Counts g_counts;
bool g_nestSaid = false;

R::BoolOffset s_active(L"active");
R::InstanceOffset s_cloud(L"ParticleSystem"), s_cue(L"wasps_Cue");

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

bool IsClient() {
    N::Session* const s = RQ::internal::LinkedSession();
    return s && s->role() == N::Role::Client;
}

// ---- the state ----

bool ReadNest(void* prop, uint8_t* buf, uint8_t& len) {
    bool on = false;
    if (!ReadFlag(prop, s_active, on)) return false;
    buf[0] = on ? 1 : 0;
    len = 1;
    return true;
}

// CLIENT: the host's wake onto this copy. `hitted` is never called: it would start the swarm loop. The cloud and the buzz are the
// two components the game itself turns on and off with `active` (entry 565 of its graph; `enterWater`'s body). A live and a joiner's
// write are the same: the nest has no transition.
bool WriteNest(void* prop, const uint8_t* buf, uint8_t len, bool /*join*/) {
    if (len != 1) return false;
    void* const cloud = ComponentOf(prop, s_cloud);
    void* const cue = ComponentOf(prop, s_cue);
    if (!cloud || !cue) return false;
    const bool on = buf[0] != 0;
    WriteFlag(prop, s_active, on);
    const bool cloudOk = CC::SetActive(cloud, on, on);
    const bool cueOk = CC::SetActive(cue, on, on);
    return cloudOk && cueOk;
}

bool ValidNest(const uint8_t* buf, uint8_t len) { return len == 1 && buf[0] <= 1; }

// ---- the watches ----

// CLIENT: the bodies that write `active` are the host's: a client's copy runs neither, whatever reaches it (a hit, a dig, a
// physics damage, a water volume's overlap).
sg::Verdict PreNest(const sg::Call& c) {
    if (!IsClient() || !c.object || WritersOn()) return sg::Verdict::Run;
    ++g_counts.nestCancelled;
    if (!g_nestSaid) {
        g_nestSaid = true;
        UE_LOGI("prop_act_nest: CLIENT a wasp nest's own wake or soak is cancelled (the host's nest writes `active`; said once)");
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
}

const PF::WatchDef kWatches[] = {{kRowHitted, kTagHitted, &PreNest, "wasp nest wake", kHittedDead, &PostChanged},
                                 {kRowWater, kTagWater, &PreNest, "wasp nest soak", kWaterDead, &PostChanged}};

const PF::Family kFamily = {
    .id = static_cast<uint8_t>(N::PropActFamily::WaspNest),
    .name = "wasp nest",
    .target = EL::ElementType::Prop,
    .apply = PF::Apply::None,
    .watches = kWatches,
    .watchCount = 2,
    .onDisconnect = &OnDisconnect,
    .stateKind = kNestKind,
    .stateClasses = kNestClasses,
    .read = &ReadNest,
    .write = &WriteNest,
    .valid = &ValidNest,
    .install = &Install,
};
const PF::Registrar kRegister(kFamily);

}  // namespace

Counts Read() { return g_counts; }

}  // namespace coop::prop_act_nest
