// coop/dev/build_state_probe_detail.h -- the building-state probe's private seams between its files (src tree, not
// include/); see coop/dev/build_state_probe.h.

#pragma once

#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/types.h"

#include <cstdint>
#include <string>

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

// ---- build_state_probe_nail.cpp ----

Res TickNails();
void ResetNails();

// ---- build_state_probe_wall.cpp ----

Res TickWalls();
void ResetWalls();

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

}  // namespace coop::dev::build_state_probe::detail
