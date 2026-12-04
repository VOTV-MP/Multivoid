// coop/props/prop_verb_internal.h -- the prop verb lane's core, as its families see it (co-located private header).
//
// A family (prop_verb_chest_hive.cpp, the treasure chest and the bee box) is a table of what the core cannot know: its
// classes and kind, how its state reads off a prop and writes onto a copy, how the host judges an ask of each of its
// verbs and a holder's answer to a grant, what a client's copy runs for a grant, and its watches. The core holds the rest:
// the per-sender queue and its judge (the sender's world, its life, the prop, its reach), the reservations of the
// two-phase verbs, the state's sends and the held states, the joiner's snapshot. Game thread.
#pragma once

#include "coop/net/protocol.h"
#include "coop/props/prop_verb_sync.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace coop::net {
class Session;
}


namespace coop::prop_verb_sync::internal {

struct Family {
    const wchar_t* name = nullptr;            // for the log: "the treasure chest and the bee box"
    const wchar_t* const* classes = nullptr;  // the prop classes, null-terminated; a family's kindOf says whether a subclass is its
    // The prop's kind on the wire (PropVerbState.kind), from its class; 0 for a class of no kind of this family.
    uint8_t (*kindOf)(void* prop) = nullptr;
    // Whether `kind` is one of this family's (a client's check of a state before any copy is looked up).
    bool (*ownsKind)(uint8_t kind) = nullptr;
    // HOST: the prop's state into `p` (flags, value); false when it does not read.
    bool (*read)(void* prop, coop::net::PropVerbStatePayload& p) = nullptr;
    // CLIENT: the host's state onto this copy, its own presentation run (a lid opened, a hive repainted). `join`: the
    // joiner's snapshot, which plays no transition.
    void (*write)(void* prop, const coop::net::PropVerbStatePayload& p, bool join) = nullptr;
    // CLIENT: whether a state of one of this family's kinds is well formed (its flags, grant and value in range).
    bool (*valid)(const coop::net::PropVerbStatePayload& p) = nullptr;
    // HOST: the family's props are read every sweep (a quarter second) and a change is sent: the state its own ticks and
    // touches move on the host, which no verb of the lane runs. `flagsOnly`: a change is a change of the flags alone, the
    // value riding along (a fuel or a count that moves too often to send each move).
    bool swept = false;
    bool flagsOnly = false;
    // HOST: an ask of one of this family's verbs, the sender's world, life, prop and reach already judged (`prop` null for
    // an op of no prop). Runs the verb, grants it (Grant) or refuses it (Refuse). False keeps the ask at its sender's queue
    // head (a seam not standing yet).
    bool (*judge)(coop::net::Session& s, uint8_t slot, void* prop, const coop::net::PropVerbAskPayload& p) = nullptr;
    // HOST: a holder's answer to a grant, at the receive edge; the holder already checked and its reservation ended.
    void (*answer)(coop::net::Session& s, uint8_t slot, void* prop, uint8_t op, const std::wstring& heldClass) = nullptr;
    // CLIENT: a grant on this copy: its own body run, the answer op returned.
    uint8_t (*runGrant)(void* prop, uint8_t grant) = nullptr;
    // The op a grant's answers come back as, both ways: answerDone(grant) is "done", answerNot(grant) "not done"; 0 for a
    // grant this family does not make.
    uint8_t (*answerDone)(uint8_t grant) = nullptr;
    uint8_t (*answerNot)(uint8_t grant) = nullptr;
    // Whether `op` is one of this family's verbs (an ask the queue takes).
    bool (*ownsVerb)(uint8_t op) = nullptr;
    // Whether `op` is one of this family's answers (taken at the receive edge).
    bool (*ownsAnswer)(uint8_t op) = nullptr;
    // Whether `op` names no prop (its eid 0: a car's alarm, a rune altar near the sender): the judge has no prop to resolve
    // or reach, and the family judges the rest.
    bool (*targetless)(uint8_t op) = nullptr;
    // Whether `op` may name `prop`, a prop of no family (a food a knife slices, a prop a spatula flips): the core resolves
    // and reaches it as its own, and the family judges the rest.
    bool (*targets)(void* prop, uint8_t op) = nullptr;
    // The reach of `op` in cm, when it is not the use trace's (a knife's held copy, a gun's shot); 0 for the default.
    float (*reachOf)(uint8_t op) = nullptr;
    // Whether `op` is judged at the receive edge, not queued: a stream of the sender's own (a tripod's turns, each sent as
    // its angles move) that the queue's budget would refuse.
    bool (*immediate)(uint8_t op) = nullptr;
    // The watches: registered once, settled once (each family says its own live or dead line).
    void (*install)() = nullptr;
    bool (*settle)() = nullptr;
    // The save-record fields the family owns, declared at Install (prop_record_claims).
    void (*declareFields)() = nullptr;
    // Per frame on every peer while the session runs (a host's timed alarm, a client's flash), and at the session's end
    // or a client's new world (its own memory cleared).
    void (*tick)(uint64_t nowMs) = nullptr;
    void (*reset)() = nullptr;
    // CLIENT: an event cue of the family's (a host's car alarm), true when it is one.
    bool (*cue)(const coop::net::EventCuePayload& p) = nullptr;
};

// The families, each defined in its own file, and their list (in the core), null-terminated.
extern const Family kChestHive;  // prop_verb_chest_hive.cpp
extern const Family kWaspNest;   // prop_verb_wasp_nest.cpp
extern const Family kArirCrate;  // prop_verb_arir_crate.cpp
extern const Family kLampRune;  // prop_verb_lamp_rune.cpp
extern const Family kObelisk;  // prop_verb_obelisk.cpp
extern const Family kDuckLlama;  // prop_verb_duck_llama.cpp
extern const Family kArgmArgemArirPot;  // prop_verb_argm_argem_arir_pot.cpp
extern const Family kKnifeAltars;  // prop_verb_knife_altars.cpp
extern const Family kPizzaSlice;  // prop_verb_pizza_slice.cpp
extern const Family kSpatula;  // prop_verb_spatula.cpp
extern const Family kScubaMask;  // prop_verb_scuba_mask.cpp
extern const Family kVidcamTripod;  // prop_verb_vidcam_tripod.cpp
extern const Family kBrickStackRoll;  // prop_verb_brick_stack_roll.cpp
extern const Family kBananaFoodBox;  // prop_verb_banana_food_box.cpp
extern const Family kCompostBucket;  // prop_verb_compost_bucket.cpp
extern const Family kVargTio;  // prop_verb_varg_tio.cpp
extern const Family kCopperWire;  // prop_verb_copper_wire.cpp
extern const Family kBalloonGoose;  // prop_verb_balloon_goose.cpp
extern const Family kDirtyJar;  // prop_verb_dirty_jar.cpp
extern const Family kSafeArg2Takes;  // prop_verb_safe_arg2_takes.cpp
extern const Family kLambertClock;  // prop_verb_lambert_clock.cpp
extern const Family kIgpBoar;  // prop_verb_igp_boar.cpp
extern const Family kSoftPhysgun;  // prop_verb_soft_physgun.cpp
extern const Family kGasTank;  // prop_verb_gas_tank.cpp
extern const Family kCookinator;  // prop_verb_cookinator.cpp
extern const Family kYogurtKeys;  // prop_verb_yogurt_keys.cpp
extern const Family kZerogDisint;  // prop_verb_zerog_disint.cpp
extern const Family kDiscBox;  // prop_verb_disc_box.cpp
extern const Family kBunnyEgg;  // prop_verb_bunny_egg.cpp
const Family* const* Families();

// ---- the core's helpers for a family ----

bool IsHost();
bool IsClient();
// The lane's session (null before Install): a family's own send outside a judge (a host's own press).
coop::net::Session* LaneSession();

// CLIENT: the prop whose body runs for the host's state or grant: the family's watches let it through.
void* Applying();
struct ApplyScope {
    explicit ApplyScope(void* prop);
    ~ApplyScope();
    void* outer;
};

uint32_t EidOf(void* prop);

// CLIENT: this verb is asked of the host: Cancel when it was sent, Run when it could not be (the prop has no element id
// yet), said once. Honors the gate's red arm (prop_verb_gate_off), which runs every verb here.
bool AskOrRun(void* prop, uint8_t op);

// HOST: refused, counted and said; the asker answered with the host's state (where the prop is known) and cued for a
// reason it could not foresee.
void Refuse(coop::net::Session& s, uint8_t slot, uint32_t eid, Why why, void* prop);

// HOST: the prop reserved for `slot` and the grant sent to it; `heldClass` is the class the grant's spend will take.
void Grant(coop::net::Session& s, uint8_t slot, void* prop, uint8_t grant, const std::wstring& heldClass);
bool Reserved(uint32_t eid);

// HOST: the prop's state to every client (`slot` -1) or to one, `granted` for a grant, `quiet` for a repeat with nothing
// new to say (a refusal's answer, a join).
bool SendState(void* prop, int slot, uint8_t granted, bool quiet, bool join = false);

// HOST: a prop of a family changed (a verb ran, its own tick moved it): every client is told when its state differs from
// what they were last told.
void Changed(void* prop);

// The asker's hand on the host (its owed hold applied first): the held item's name and class.
std::wstring HeldItem(coop::net::Session& s, uint8_t slot);
std::wstring HeldClass(uint8_t slot);

// The sender's body on the host, or null.
void* BodyOf(uint8_t slot);

// The game's refusal cue for this machine's own player.
void LocalDeny();

// The counters the families add to.
Counts& CountsRef();

// ---- the families' reflection and send helpers (prop_verb_helpers.cpp) ----

// A client whose session is connected: the watches' refusals and asks run there.
bool Live();
// `o` is of class `cls` or of one of its subclasses (a data-only child, whose verbs are its parent's).
bool IsKind(void* o, const wchar_t* cls);
// A property of `o` by name, as a pointer into it; null when the class has none.
bool* BoolAt(void* o, const wchar_t* name);
int32_t* IntAt(void* o, const wchar_t* name);
float* FloatAt(void* o, const wchar_t* name);
uint8_t* ByteAt(void* o, const wchar_t* name);
bool GetBool(void* o, const wchar_t* name);
// The prop's row name (prop_C::name) is `want`.
bool PropNameIs(void* o, const wchar_t* want);
// `o`'s function `fn` with no parameters (upd, init, set).
void Run0(void* o, const wchar_t* fn);
// A component property of `o`, live, or null; whether it is active or visible; its visibility set.
void* Comp(void* o, const wchar_t* name);
bool CompActive(void* o, const wchar_t* name);
bool CompVisible(void* o, const wchar_t* name);
void SetVisible(void* o, const wchar_t* name, bool v);
// A sound or particle component of `o` activated (from its start) or deactivated.
void Sound(void* o, const wchar_t* name, bool on);
// A sound asset by name, played at `o`.
void PlayAt(void* o, const wchar_t* sound);
// A watched call's parameter: its `action` byte (0 when it has none), an object parameter by name.
uint8_t ActionOf(const ue_wrap::script_gate::Call& c);
void* ObjectParam(const ue_wrap::script_gate::Call& c, const wchar_t* name);
// A family's watches, registered at its install and settled at its settle (said live, or dead, by the family's name).
struct Watch {
    const ue_wrap::facts::Function* row;
    int tag;
    ue_wrap::script_gate::PreFn pre;
    ue_wrap::script_gate::PostFn post;
};
void InstallWatches(const Watch* w, size_t n, const wchar_t* family);
bool SettleWatches(const Watch* w, size_t n, const wchar_t* family);
// The live instances of `cls` (exactly, or `kind`: with its subclasses), from the object index, into `out`.
std::vector<void*>& InstancesOf(const wchar_t* cls, bool kind, std::vector<void*>& out);
// CLIENT: `op` of `prop` (or of no prop, `prop` null) asked of the host, with its argument bytes; false when unsent.
bool Ask(void* prop, uint8_t op, uint8_t a0 = 0, uint8_t a1 = 0, uint8_t a2 = 0);

}  // namespace coop::prop_verb_sync::internal
