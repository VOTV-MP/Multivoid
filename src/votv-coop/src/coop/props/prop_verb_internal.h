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

#include <cstdint>
#include <string>

namespace coop::net {
class Session;
}

namespace coop::prop_verb_sync::internal {

struct Family {
    const wchar_t* name;            // for the log: "the treasure chest and the bee box"
    const wchar_t* const* classes;  // the prop classes (exact names), null-terminated
    // The prop's kind on the wire (PropVerbState.kind), from its class; 0 for a class of no kind of this family.
    uint8_t (*kindOf)(void* prop);
    // HOST: the prop's state into `p` (flags, value); false when it does not read.
    bool (*read)(void* prop, coop::net::PropVerbStatePayload& p);
    // CLIENT: the host's state onto this copy, its own presentation run (a lid opened, a hive repainted). `join`: the
    // joiner's snapshot, which plays no transition.
    void (*write)(void* prop, const coop::net::PropVerbStatePayload& p, bool join);
    // HOST: an ask of one of this family's verbs, the sender's world, life, prop and reach already judged. Runs the verb,
    // grants it (Grant) or refuses it (Refuse). False keeps the ask at its sender's queue head (a seam not standing yet).
    bool (*judge)(coop::net::Session& s, uint8_t slot, void* prop, uint8_t op);
    // HOST: a holder's answer to a grant, at the receive edge; the holder already checked and its reservation ended.
    void (*answer)(coop::net::Session& s, uint8_t slot, void* prop, uint8_t op, const std::wstring& heldClass);
    // CLIENT: a grant on this copy: its own body run, the answer op returned.
    uint8_t (*runGrant)(void* prop, uint8_t grant);
    // The op a grant's answers come back as, both ways: answerDone(grant) is "done", answerNot(grant) "not done"; 0 for a
    // grant this family does not make.
    uint8_t (*answerDone)(uint8_t grant);
    uint8_t (*answerNot)(uint8_t grant);
    // Whether `op` is one of this family's verbs (an ask the queue takes).
    bool (*ownsVerb)(uint8_t op);
    // Whether `op` is one of this family's answers (taken at the receive edge).
    bool (*ownsAnswer)(uint8_t op);
    // The watches: registered once, settled once (each family says its own live or dead line).
    void (*install)();
    bool (*settle)();
    // The save-record fields the family owns, declared at Install (prop_record_claims).
    void (*declareFields)();
};

// The families, each defined in its own file, and their list (in the core), null-terminated.
extern const Family kChestHive;  // prop_verb_chest_hive.cpp
const Family* const* Families();

// ---- the core's helpers for a family ----

bool IsHost();
bool IsClient();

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

}  // namespace coop::prop_verb_sync::internal
