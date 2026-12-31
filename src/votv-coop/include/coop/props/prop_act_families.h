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
#include "ue_wrap/core/types.h"
#include "ue_wrap/facts/function_row.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace coop::net { class Session; }

namespace coop::prop_act_families {

using Verb = char[coop::net::kPropActVerbBytes];

// One watch on the client's verb: the body is cancelled at its PRE and asked of the host. `verb` names the act for the line
// a dead watch prints, `dead` says what a dead watch costs. `post` runs after the body, on either role: a family that keeps
// state tells it there (on the host), and the watch's peer role is the callback's to test. A client's copy that cannot take a
// state yet (its write did not land) is told to try again from a watch's post at the family's own event, by
// prop_act_state::Retry(its prop): the state is held for the eid meanwhile, and no timer retries it.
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
// (HostRun: the game's body runs on the host inside the asker's feedback scope, and the reservation ends there). None is a family
// with a state and no verb: the host's own game sets the state, the family's install() or watches tell the state engine
// (prop_act_state::Changed), and no peer asks, so the family has no judge, no ask and no apply. Its watches never ask: a client's
// PRE cancels the body that writes the state, and the host's POST tells.
enum class Apply : uint8_t { AtCommit, AtGrant, HostRun, None };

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
    // HOST: the per-slot budget of the asks this family's judge charges through prop_act_judge::TakeBudget, and of the reports of a
    // family that takes them (prop_act_state::OnReport charges one per report); zero for a family that charges none (soap and jar are
    // bounded by the hand lane's use count).
    coop::net::IntentBudget budget = {};
    // HOST: the pace this family's requests are served at, per slot: the burst and the rate of heads taken off the slot's queue. A
    // family that names none is served at its `budget`, so a press past it waits and is not refused; one with neither shares the
    // slot's ONE bucket at the lane's own {16, 8 a second}, as the three prop verbs do (MTA keeps one counter for a player,
    // CGame.cpp:4932-4946). A family whose judge must REFUSE past its budget names a faster pace here (omega take-off).
    coop::net::IntentBudget serveBudget = {};
    // HOST: how many requests the slot's queue holds when one of this family's arrives: the cap it is refused past (QueueFull); the same bound
    // is how many of a HostRun family's asks (no wanted state) one client keeps in flight for a target. Zero is the lane's own, 2.
    uint8_t queueDepth = 0;
    // HOST apply HostRun: the verb run on the host's copy for `slot`, inside the scope that sends the asker its hints and
    // sounds (the engine opens it); false when it could not run, and then the request is refused. Null for the other apply modes.
    bool (*applyHostRun)(coop::net::Session& session, uint8_t slot, const coop::net::PropActRequestPayload& req,
                         void* target) = nullptr;
    // HOST: the reach this family's target allows beyond its bounds, in uu; 0 is prop_act_judge::kActReachUU.
    float reachUU = 0.0f;
    // The classes (exact names, null-terminated) the target of a family with no state must be one of, which the shared judge checks;
    // null passes any target of the element type. A state family's `stateClasses` do this and more.
    const wchar_t* const* targetClasses = nullptr;
    // CLIENT, HostRun only: a press is a wanted state, not an act on the copy's present one. Each press is a new request id whose
    // verb carries the wanted state (the base of a toggle is the newest pending one, prop_act_request::NewestWanted); a press that
    // finds one pending for the same target supersedes it, and the superseded id's reply is counted and ignored. One given up or
    // superseded is withdrawn, so the host may never run it.
    bool wanted = false;
    // HOST, HostRun or AtGrant only: the request is judged and run beside whatever the slot or another slot has reserved, and
    // reserves nothing (a churn's crank never touches a pour's fields).
    bool ignoresReservation = false;
    // HOST, HostRun or AtGrant only: the request is judged beside whatever holds the target in the world (the host carrying it, a
    // hook pulling it, another slot driving it): a switch's toggle does not move its prop.
    bool ignoresHold = false;
    // CLIENT, HostRun only: the host's answer to this client's ask of the family, on the target `eid` and the verb the ask carried:
    // granted (the host ran the verb) or refused (a reason, a bad reply). The client's PRE cancelled the use and may have kept
    // something the answer settles (a coin in the hand, destroyed when granted and kept when refused). Not called for an ask whose
    // wait ran out or a wanted-state ask superseded: no answer reached it.
    void (*onReply)(uint32_t eid, const Verb& verb, bool granted) = nullptr;
    // HOST: the asker's hand is noted as the request ARRIVES (its owed state applied first) and stays with it in the queue, for the
    // judge to read by prop_act_host::HandAtArrival: a client that lets the item go behind its ask empties the hand before the
    // queue is served.
    bool notesHand = false;
    // HOST apply HostRun: the two bytes the family puts in its grant (PropActReplyPayload::detail and ::count), read right after
    // applyHostRun ran for `slot`; a refusal carries zeros. Null: zeros.
    void (*replyBytes)(uint8_t slot, uint8_t& detail, uint8_t& count) = nullptr;
    // CLIENT, HostRun only: the answer's two bytes, told after onReply on every answer of the family's, a late one too (a refusal
    // carries zeros and `granted` false).
    void (*onReplyBytes)(uint32_t eid, const Verb& verb, bool granted, uint8_t detail, uint8_t count) = nullptr;
    // The state this family's prop carries (coop/props/prop_act_state); stateKind 0 is a family with none, and the rest is unread.
    // The state is the family's own bytes (at most kMaxStateBytes). The wire kind (unique among the families); the classes (exact
    // names, null-terminated) the target must be one of, which the shared judge enforces too; `read` fills the prop's bytes and
    // their length; `valid` the receive check of a state's bytes (the family's exact length among them); `signature` the change
    // test (null: a hash of the bytes, so a hive's honey can be told in steps by a family that quantises).
    uint8_t stateKind = 0;
    const wchar_t* const* stateClasses = nullptr;
    bool (*read)(void* prop, uint8_t* buf, uint8_t& len) = nullptr;
    // CLIENT: the host's state onto this copy; `join` is a joiner's snapshot, which plays no transition. False when it did not land.
    bool (*write)(void* prop, const uint8_t* buf, uint8_t len, bool join) = nullptr;
    bool (*valid)(const uint8_t* buf, uint8_t len) = nullptr;
    uint64_t (*signature)(const uint8_t* buf, uint8_t len) = nullptr;
    // A state that is an EVENT, not a level (a churn's crank): it is told on every Changed with no change test, never held for a
    // copy not bound, never told again to a joiner or in a snapshot, and its write on a client runs the BP's own effect on the copy.
    bool event = false;
    // A state that is an ASPECT of any element, beside its class's own family (fire: a prop burns whatever its class is, and the
    // class keeps its own level family): a level with no classes, so it never enters the class map; its element is resolved by its
    // own type; and it sends its own snapshot, for the class sweep never reaches it. Apply::None only: a state no peer asks for.
    bool aspect = false;
    // HOST, an aspect's join snapshot: calls `emit(ctx, actor)` for each element the aspect holds a state for; the state engine reads
    // the state, builds the message and sends it to the joiner's slot. Null for a family that is not an aspect.
    void (*snapshotVisit)(void (*emit)(void* ctx, void* actor), void* ctx) = nullptr;
    // Once at the session's start, either role: the family's own declarations (the fields its state owns in the record lane).
    void (*install)() = nullptr;
    // HOST, an aspect only: a CLIENT's report of this aspect's state, the way MediaDeviceState is one kind both ways. Judges the
    // sender (`slot`: it must be the author of `prop`'s state) and writes the host's copy; `buf` may be corrected in place. Relay: the
    // state engine tells it to every other client. Quiet: the host's copy took it and it moved less than the family tells, so nothing
    // is relayed. Refused: the family counts and says why, and the sender is answered with the host's own state. The wire carries a
    // client's state of such a kind and no other (prop_act_state::OnReport). The family's `budget` bounds the reports per slot.
    enum class ReportVerdict : uint8_t { Refused, Relay, Quiet };
    ReportVerdict (*acceptReport)(uint8_t slot, void* prop, uint8_t* buf, uint8_t len) = nullptr;
    // CLIENT: the world under the session changed (prop_act_state::OnClientWorldReady): what the family keeps per element goes.
    void (*onWorldReady)() = nullptr;
    // HOST, a judged family: the place a request's reach is judged on instead of its target, read from the request's verb;
    // false when the target's is judged. Null: always the target's.
    bool (*reachPoint)(const Verb& verb, ue_wrap::FVector& out) = nullptr;
    // HOST, a judged family: a request of the family's was answered refused, with `reason`, by the engine's steps or by its
    // own judge; a request that waits has not been decided. Null: the family keeps nothing per request.
    void (*onRefused)(uint8_t slot, const coop::net::PropActRequestPayload& req, uint8_t reason) = nullptr;
    // HOST, a judged family: a request on the target the sender's held TV remote is linked to is judged without the reach: the
    // remote's right use runs its linked prop's own action from anywhere, so the press it makes asks from wherever its holder is.
    bool remoteReach = false;
};

// Registers an entry at static initialisation. A file's entries are registered by one `static const Registrar` each; the
// table holds kMaxFamilies, and an entry past it, a second entry for one byte, a second state kind, or one whose apply mode lacks
// a pointer it needs (the judge always, but an Apply::None family has none and refuses any pointer of a verb; runVerb,
// commitWord, applyAtCommit and aborted for AtCommit; applyAtGrant for AtGrant;
// applyHostRun for HostRun; stateClasses, read, write and valid for a state family; read, write, valid and snapshotVisit, and no
// classes, for an aspect) is refused and said. So is a state family that
// names a class an earlier LEVEL family names (the same exact name; event families stand beside a level one): a class has one level
// family and any number of event families, and the descendants
// of the names it resolves to are its own too. `wanted`, `onReply`, `replyBytes` and `onReplyBytes` are HostRun's alone and `ignoresReservation` and `ignoresHold` HostRun's or AtGrant's.
class Registrar {
public:
    explicit Registrar(const Family& family);
};
inline constexpr size_t kMaxFamilies = 64;
inline constexpr size_t kMaxStateClasses = 16;   // the class names one family may give (stateClasses or targetClasses)
inline constexpr size_t kMaxStateBytes = coop::net::kPropActStateMaxBytes;   // the bytes of a family's state

// Whether the registrar takes the entry: every pointer its apply mode or its state needs is set, and nothing a mode refuses is.
// The registrar's own test, public for the selftest.
bool IsComplete(const Family& family);

// The entry for a wire byte, or null (the three prop verbs are not in the table).
const Family* Find(uint8_t family);
// The entries the registrar refused, for any of its reasons. A refused family's verbs and state do nothing, so the selftest
// holds this at zero.
size_t RefusedCount();
// The entry's place in the table, below kMaxFamilies; kMaxFamilies when the byte has no entry. What a per-family array is indexed by.
size_t IndexOf(uint8_t family);

// The state families: the entry for a state kind, and the LEVEL family whose classes `actor` is one of (null for neither; the events
// beside it are found by their kind).
const Family* FindState(uint8_t stateKind);
const Family* StateFamilyOf(void* actor);
// Whether `actor` is of one of the family's classes (its stateClasses, or its targetClasses when it has no state): a class the
// names resolved to or a loaded descendant of one; true for a family naming none. Game thread.
bool InStateClasses(const Family& family, void* actor);
// The classes are resolved by name to class pointers, with every loaded descendant of each, and the sets grow as the class index lists
// more classes (RefreshStateClasses, game thread, each tick and by the lookups above; it reads only the classes listed since its last
// look, and starts over when a class unloads or a missing name loads). A set is built apart and published by one
// atomic swap, the old one kept until no reader holds it: StateFamilyOfClass reads the published set alone and may
// run on any thread. A class that two level families' sets both hold goes to the earlier family, said once.
void RefreshStateClasses();
const Family* StateFamilyOfClass(void* cls);
// The names of the classes in the family's resolved set (its own and its loaded descendants'), a copy; empty for a family with none.
std::vector<std::wstring> ResolvedClassNames(const Family& family);
// The name of `cls` when it is in the family's resolved set, else empty. Game thread.
std::wstring ResolvedClassName(const Family& family, void* cls);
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

// CLIENT, for a PRE whose target may be no mirror: whether it may still be the host's, not bound yet: a keyed actor with no
// element before the world of `inWorld` (the call's object) is announced. A verb on it would run on this copy alone.
bool NotBoundYet(void* actor, void* inWorld);

}  // namespace coop::prop_act_families
