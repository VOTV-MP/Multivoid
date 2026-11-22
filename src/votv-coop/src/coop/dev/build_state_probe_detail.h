// coop/dev/build_state_probe_detail.h -- the building-state probe's private seams between its files (src tree, not
// include/); see coop/dev/build_state_probe.h.

#pragma once

#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/types.h"

#include <cstdint>
#include <string>
#include <vector>

namespace coop::dev::build_state_probe::detail {

// An act's tick answer: still going, or finished (measured, or said unmeasured).
enum class Res : uint8_t { Working, Done };

constexpr const char* kTag = "build-probe";

// ---- build_state_probe_log.cpp: lines, labels, field reads, state strings ----

// "build-probe: ..." at info and at warning level.
void Info(const char* fmt, ...);
void Warn(const char* fmt, ...);
// An ordered event: the line begins with its sequence number, the pump tick and the world clock in seconds.
void Event(const char* fmt, ...);
// An act that could not measure: a warning, counted; the probe goes on to its next act.
void Unmeasured(const char* act, const char* fmt, ...);
uint32_t UnmeasuredCount();

// One per pump tick: the probe's own frame count, which the engine wrapper does not expose.
void NextTick();
uint32_t PumpTick();
// The tick count and the sequence start over.
void ResetLog();

std::string Narrow(const std::wstring& w);
std::wstring Widen(const std::string& s);
// A key a wire field and a one-line signal can carry: not empty, not "None", no space.
bool WireableKey(const std::wstring& k);
std::string ClassOrNull(void* obj);

// A name for an actor of the probe's own, so a line can say which nail it is about.
void Label(void* actor, const char* name);
std::string LabelOf(void* actor);

// A float, an int, a bool, an FName or an object field of `obj` by name, through reflection. False (or -1, empty,
// null) when the field does not resolve.
bool ReadFloatField(void* obj, const wchar_t* name, float& out);
bool WriteFloatField(void* obj, const wchar_t* name, float value);
bool ReadIntField(void* obj, const wchar_t* name, int32_t& out);
bool WriteIntField(void* obj, const wchar_t* name, int32_t value);
int ReadBoolField(void* obj, const wchar_t* name);
std::wstring ReadNameField(void* obj, const wchar_t* name);
void* ReadObjectField(void* obj, const wchar_t* name);

// The UFunction `obj` would dispatch for `name`, or null.
void* FnOf(void* obj, const wchar_t* name);

// The nail's end keys, classes, flags and its constraint, in one line.
std::string NailState(void* nail);
// The nail's constraint component: IsBroken's answer (1, 0), or -1 when it cannot be asked.
int ConstraintBroken(void* nail);
// "loc=(x,y,z) rot=(p,y,r) scale=(x,y,z)" of an actor.
std::string TransformOf(void* actor);
// The wall mesh's `crack` scalar on its first material, or why it cannot be read.
std::string CrackOf(void* wall);
// One line per non-empty group of the record, and its transform and key.
void SayRecord(const char* label, const ue_wrap::save_record::SaveRecord& r);

// ---- build_state_probe_place.cpp ----

// Where acts stand: the client's puppet and the direction it faces. False while the puppet is not placed.
bool Anchor(ue_wrap::FVector& at, ue_wrap::FVector& forward);
// The spot of lane `lane` ahead of an anchor: in the air, lanes side by side so no two acts share space.
ue_wrap::FVector Spot(const ue_wrap::FVector& at, const ue_wrap::FVector& forward, int lane);

// ---- build_state_probe_watch.cpp ----

// Registers the nail body watches and the finish-of-spawn hook, retried each second. True once every one has settled
// (live, or dead and said). Game thread.
bool InstallWatches();
// How many times the nail's constraint-broken body ran.
uint32_t BreakBodyFires();
// How many times the nail's aea body ran, on any nail.
uint32_t NailAeaFires();
// How many times each of the nail's end-of-life bodies ran on any nail: the delegate on its first end, on its second,
// and its own destroy body.
enum class NailEnd : uint8_t { D1, D2, Destroyed };
uint32_t NailEndFires(NailEnd which);

// ---- build_state_probe_nail.cpp ----

Res TickNails();
void ResetNails();

// The verbs the nail acts put a nail in by, shared with the second nail round.
// Two props of one class standing side by side along the world X axis, touching.
struct Pair {
    void*                 a = nullptr;
    void*                 b = nullptr;
    float                 halfX = 0.f;
    ue_wrap::FVector      centreA{};
};
// `tag` + "A" and `tag` + "B" label the two; false when the first did not stand.
bool MakePair(void* boxCls, const ue_wrap::FVector& at, const char* tag, Pair& p);
// A deferred spawn of the nail class at `loc`, a `length` written before the finish when positive, labelled before the
// finish so the watches name it.
void* SpawnNail(void* nailCls, const char* label, const ue_wrap::FVector& loc, float length,
                const ue_wrap::FRotator& rot = {});
// nailNail and attach take `a` and answer `fail`.
bool CallVerb(void* nail, const wchar_t* name, bool& fail);
// The nail's own n(): where its segment runs.
void SaySegment(void* nail);
// A nail the two-prop way, as the projectile puts one in: a spawn with a length that reaches the second prop, read from
// the pair's bounds as they stand now, then nailNail. Says its own UNMEASURED line under `act` when it cannot.
bool NailThePair(const char* act, const char* label, void* nailCls, const Pair& p, void*& nail);
// A nail the held way, as the held prop puts one in: a prop, a nail before its face, then attach. Labels `tag` and `tag` + "A".
// `length` is written to the nail before its finish when positive (0: the nail's own default length).
bool PutHeldNail(const char* act, const char* tag, void* nailCls, void* boxCls, const ue_wrap::FVector& at, void*& nail,
                 void*& box, float length = 0.f);

// ---- build_state_probe_nailb.cpp ----

// The second nail round: a pair nailed over mirrors, moved, an end destroyed, and the other births. Both roles, over the
// folder handshake.
Res TickNailsBHost();
Res TickNailsBClient();
void ResetNailsB();

// ---- build_state_probe_nailc.cpp ----

// The third nail round: a nailed pair, one box carried by the host's hand, and what the prop lane streams of the other. Both
// roles, over the folder handshake.
Res TickNailsCHost();
Res TickNailsCClient();
void ResetNailsC();

// ---- build_state_probe_carry.cpp ----

// What the third and fourth nail rounds share: a box's place, the prop lane's view of a box this host made, the engine's own
// answer on a body, a prop's element id, and a held box's view raised off the floor.
std::string Loc(void* actor);
bool LocOf(void* actor, ue_wrap::FVector& v);
std::string BodyOf(void* actor, uint32_t eid);
std::string MotionOf(void* actor);
uint32_t EidOf(void* actor);
void RaiseView(void* player);
// AddImpulse on `actor`'s root, a velocity change of `cmPerS` along +Y. False when the call did not run.
bool PushRoot(void* actor, float cmPerS);

// A bounded wait on a peer's signal: the signal's text, when the wait began (0 while none is open) and the next poll.
struct PeerWait {
    uint64_t    nextPollMs = 0;
    uint64_t    startMs = 0;
    std::string text;
};
// True at most every 250 ms.
bool PollDue(PeerWait& w, uint64_t nowMs);
// 1 when `signal` is there (its text in w.text), 0 while waiting, -1 when the wait gave up: said under `act` as
// UNMEASURED "<what> never came".
int AwaitPeer(PeerWait& w, const char* act, const char* signal, const char* what, uint64_t boundMs);

// ---- build_state_probe_constraints.cpp ----

// Every live PhysicsConstraintComponent (the class and its subclasses), counted and said: the total, the count per owner class,
// the walk's microseconds, and for each one a nail owns, what it holds. `when` labels the lines. Game thread.
void SayConstraintCensus(const char* when);

// ---- build_state_probe_naild.cpp ----

// The fourth nail round: the constraint census at its start and its end, and a nailed pair a CLIENT carries by the real verb.
// Both roles, over the folder handshake.
Res TickNailsDHost();
Res TickNailsDClient();
void ResetNailsD();

// ---- build_state_probe_naile.cpp ----

// The fifth nail round: a broken nail's joint (a client's copy of it, a constraint break, the constraint-broken body) and a
// nail put in straight down into the ground. Both roles, over the folder handshake.
Res TickNailsEHost();
Res TickNailsEClient();
void ResetNailsE();

// ---- build_state_probe_wall.cpp ----

Res TickWalls();
void ResetWalls();
// An unfinished wall of `cls` (the customWall_unfinished_C class) spawned at `loc` as the wallbuilder's addWall spawns it,
// scaled and turned as the wall acts' are, labelled `label`; null when it did not stand.
void* SpawnUnfinishedWall(void* cls, const ue_wrap::FVector& loc, const char* label);

// ---- build_state_probe_keys.cpp ----

// The host's half: the prop box near the client, and the keys told to it.
Res TickKeysHost();
// Whether the host named its keys to the client, so a reply is owed.
bool KeysSent();
// The client's reply once it came, said; true when it came.
bool KeysHostReplied();
// The client's half: the two lookups, then the reply to the host.
Res TickKeysClient();
void ResetKeys();

// ---- build_state_probe_p3a.cpp ----

// The third part's measure: what the host can perform for a client's act on a piece that stands (fix, a poster's take,
// dismantle, the toolgun's build, a swing's damage), and what a client's held wallfixer costs while its fix is cancelled.
// Both roles, over the folder handshake.
Res TickP3aHost();
Res TickP3aClient();
void ResetP3a();

// What the third part's two files share: the live instances of a class (no default object), a piece's key a signal can
// carry (else "none"), and a wall's health and crack in one line.
std::vector<void*> Live(const wchar_t* cls);
std::string Key(void* actor);
std::string Health(void* wall);

// ---- build_state_probe_take.cpp: the poster take's watches ----

// Registers the pickupObjectDirect watch and the finish and destroy hooks (disarmed), retried each tick: true once every one
// has settled (live, or dead and said). Game thread.
bool TakeWatchSettled();
// Arms the finish and destroy hooks and clears the births; every finish, destroy and pickup is said until TakeCallEnd.
void TakeBegin();
// The take's call returned: the finishes stop being recorded, a destroy of one of them is still said.
void TakeCallEnd();
// One line per actor finished in the call: live or gone, its place.
void TakeSay(const char* when);
// The live actor of class `cls` the call finished, or null.
void* TakeBirthOfClass(const std::wstring& cls);
// Disarms the hooks and forgets the births.
void TakeEnd();
void ResetTake();

// ---- build_state_probe_p3a_fix.cpp: p6 and the customWall_C::fix watch ----

// The fix watch, retried each tick: true once it has settled (live, or dead and said). It says every fix PRE under the act
// P3aFixAct names.
bool P3aWatchFix();
void P3aFixAct(const char* act);
// The host: a wall and a wallfixer before the client's puppet (false when they did not stand, said and the client told), the
// client told their place once the tool has a key (1 sent, 0 waiting, -1 gave up, said and the client told), the client told
// nothing was staged, and the wait for the client's p6 to end (AwaitPeer's answer).
bool P3aFixStage(const ue_wrap::FVector& at, const ue_wrap::FVector& fwd);
int P3aFixSend();
void P3aFixNoStage();
int P3aFixAwait(PeerWait& w);
// The client: p6 from the host's word to the release, then it tells the host.
Res P3aFixClient();
void ResetP3aFix();

}  // namespace coop::dev::build_state_probe::detail
