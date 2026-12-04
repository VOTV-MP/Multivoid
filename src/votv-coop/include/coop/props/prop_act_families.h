// coop/props/prop_act_families.h -- the families of prop_act beyond its own three verbs: a client's verb on a shared target,
// asked of the host, granted, run or replayed, committed, judged and applied per family.
//
// A family is one entry the file that owns the verb registers (coop/props/prop_act_omega.cpp is the first): the wire byte
// it answers to, the element type its target is (a prop, an NPC), its watches on the client's verb, how the verb runs and what
// its result is, and on the host its judge and when its result is written (at the grant, at the client's commit, or by the
// host's own run of the verb). prop_act_request and prop_act_host reach every family through this table and name none of them, so a
// new family is a new file with an entry, a wire byte in protocol.h and a line in the source list, and nothing else in
// prop_act changes. The verb's argument rides the request in a family-neutral field (PropActRequestPayload::verb): the
// Omega's family puts a list_kerfurDrip row there, the chest's puts its op. A family whose prop carries state of its own (a
// chest's lid, a hive's honey) also names the state: its kind on the wire, its classes and how a prop's state reads and
// writes; coop/props/prop_act_state keeps it the same on every peer. Game thread.

#pragma once

#include "coop/element/element.h"
#include "coop/net/intent_bucket.h"
#include "coop/net/protocol.h"
#include "coop/props/prop_act_host.h"

#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <cstddef>
#include <cstdint>
#include <optional>

namespace coop::net { class Session; }

namespace coop::prop_act_families {

using Verb = char[coop::net::kPropActVerbBytes];

// One watch on the client's verb: the body is cancelled at its PRE and asked of the host. `verb` names the act for the line
// a dead watch prints, `dead` says what a dead watch costs. `post` runs after the body, on either role: a family that keeps
// state tells it there (on the host), and the watch's peer role is the callback's to test.
struct WatchDef {
    const ue_wrap::facts::Function& row;
    int tag;
    ue_wrap::script_gate::PreFn pre;
    const char* verb;
    const char* dead;
    ue_wrap::script_gate::PostFn post = nullptr;
};

// When the host writes the family's result: at the client's commit, after its replay ran; at the grant, with no replay and no
// commit (the host writes the result itself, and the reservation ends there); or by the host's own run of the verb on its copy
// (HostRun: the game's body runs on the host inside the asker's feedback scope, and the reservation ends there).
enum class Apply : uint8_t { AtCommit, AtGrant, HostRun };

struct Family {
    uint8_t id;                    // the PropActFamily byte this entry answers to
    const char* name;
    coop::element::ElementType target;   // the element type the request's eid names
    Apply apply;
    // The client's watches on this verb (the family's own PREs ask through prop_act_request::Ask).
    const WatchDef* watches;
    size_t watchCount;
    // CLIENT, a granted request that replays (apply AtCommit): the verb as the player runs it, under prop_act's latch, and
    // the commit word after it (1 or 0; the target is never destroyed). Null for the other apply modes.
    bool (*runVerb)(void* target, void* local, const Verb& verb);
    uint8_t (*commitWord)(void* target, const Verb& verb);
    // HOST: the family's own conditions after prop_act's live, hold and reach steps: the term that refuses the request,
    // none when it fits. May record what the apply needs for the slot until onRelease.
    std::optional<coop::prop_act_host::Tally> (*judge)(coop::net::Session& session, uint8_t slot,
                                                       const coop::net::PropActRequestPayload& req, void* target);
    // HOST apply AtGrant: the result, written before the grant is answered; false when it could not be written, and then the
    // request is refused. Null for the other apply modes.
    bool (*applyAtGrant)(uint8_t slot, void* target);
    // HOST apply AtCommit: the result, written at the client's commit of 1; the term that refused it, none when written.
    std::optional<coop::prop_act_host::Tally> (*applyAtCommit)(uint8_t slot, void* target);
    // HOST: the client's commit was 0: put its copy back.
    void (*aborted)(uint8_t slot, void* target);
    void (*onRelease)(uint8_t slot);     // the slot's reservation ended
    void (*onPeerGone)(uint8_t slot);    // the slot left
    void (*onDisconnect)();              // the session ended
    // HOST: the per-slot budget of the asks this family's judge charges through prop_act_judge::TakeBudget; zero for a family that
    // charges none (soap and jar are bounded by the hand lane's use count).
    coop::net::IntentBudget budget = {};
    // HOST apply HostRun: the verb run on the host's copy for `slot`, inside the scope that sends the asker its hints and
    // sounds (the engine opens it); false when it could not run, and then the request is refused. Null for the other apply modes.
    bool (*applyHostRun)(coop::net::Session& session, uint8_t slot, const coop::net::PropActRequestPayload& req,
                         void* target) = nullptr;
    // HOST: the reach this family's target allows beyond its bounds, in uu; 0 is prop_act_judge::kActReachUU.
    float reachUU = 0.0f;
    // The state this family's prop carries (coop/props/prop_act_state); stateKind 0 is a family with none, and the rest is unread.
    // The wire kind (unique among the families); the classes (exact names, null-terminated) the target must be one of, which the
    // shared judge enforces too; read and write of a prop's state; `valid` the receive check of a state's flags and value;
    // `signature` the value part of the change test (null: the value itself, so a hive's honey can be told in steps).
    uint8_t stateKind = 0;
    const wchar_t* const* stateClasses = nullptr;
    bool (*read)(void* prop, uint8_t& flags, int32_t& value) = nullptr;
    // CLIENT: the host's state onto this copy; `join` is a joiner's snapshot, which plays no transition.
    void (*write)(void* prop, uint8_t flags, int32_t value, bool join) = nullptr;
    bool (*valid)(uint8_t flags, int32_t value) = nullptr;
    int32_t (*signature)(uint8_t flags, int32_t value) = nullptr;
    // Once at the session's start, either role: the family's own declarations (the fields its state owns in the record lane).
    void (*install)() = nullptr;
};

// Registers an entry at static initialisation. A file's entries are registered by one `static const Registrar` each; the
// table holds kMaxFamilies, and an entry past it, a second entry for one byte, a second state kind, or one whose apply mode lacks
// a pointer it needs (the judge always; runVerb, commitWord, applyAtCommit and aborted for AtCommit; applyAtGrant for AtGrant;
// applyHostRun for HostRun; stateClasses, read, write and valid for a state family) is refused and said.
class Registrar {
public:
    explicit Registrar(const Family& family);
};
inline constexpr size_t kMaxFamilies = 48;
inline constexpr size_t kMaxStateClasses = 4;   // the classes one state family may name

// The entry for a wire byte, or null (the three prop verbs are not in the table).
const Family* Find(uint8_t family);
// The entry's place in the table, below kMaxFamilies; kMaxFamilies when the byte has no entry. What a per-family array is indexed by.
size_t IndexOf(uint8_t family);

// The state families: the entry for a state kind, and the entry whose classes `actor` is one of (null for neither).
const Family* FindState(uint8_t stateKind);
const Family* StateFamilyOf(void* actor);
// Whether `actor` is of one of the family's state classes (its class pointer is one the family's names resolved to); true for a family with
// none. Game thread.
bool InStateClasses(const Family& family, void* actor);
// Every registered state family, in registration order.
// The state classes are resolved to class pointers once and again when the class set moves (RefreshStateClasses, game thread; the
// two lookups above refresh first); StateFamilyOfClass reads the pointers alone and may run on any thread, which is how a host's
// prop births are told apart off the game thread. StateClassPtr is the family's j-th class, null until loaded.
void RefreshStateClasses();
const Family* StateFamilyOfClass(void* cls);
void* StateClassPtr(const Family& family, size_t j);
size_t StateFamilyCount();
const Family& StateFamilyAt(size_t i);

// Every registered watch, in registration order.
size_t WatchCount();
const WatchDef& WatchAt(size_t i);

// The fan-outs of the host's slot events.
void OnRelease(uint8_t slot);
void OnPeerGone(uint8_t slot);
void OnDisconnect();
// The families' install, once per process (a repeat is a no-op); the state engine calls it at the session's start.
void InstallFamilies();

// CLIENT, for a family's PRE: whether `actor` is the shared mirror of an element of `type` (its eid returned), so the
// client's verb on it is the host's to grant. A copy the host does not own (the client's own) is left to the game.
bool SharedTarget(void* actor, coop::element::ElementType type, coop::element::ElementId& eid);

}  // namespace coop::prop_act_families
