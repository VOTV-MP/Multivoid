// coop/props/prop_act_kit.h -- IMPLEMENTATION-PRIVATE (src tree, not include/): what the families ported from Ghezra/Multivoid's prop
// verb lane share (prop_act_curio and its kin): a property by name as a pointer into a
// prop, a component's state, a parameterless call, a sound, a watched call's parameters, the session's role, a family's ask, and
// the six bytes most of their states are (the prop's place in its family's class list, a byte of flags and an int32 value).
// Each reads the class by name at the call; a family that reads the same field every frame keeps an offset of its own. Game
// thread.

#pragma once

#include "coop/net/protocol.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_port_dev.h"   // the counts the drill reads

#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"

#include <cstddef>
#include <cstdint>

namespace coop::net { class Session; }

namespace coop::prop_act_kit {

// ---- the prop's own fields and components ----

// `o` is of class `cls` or of one of its subclasses (a data-only child, whose verbs are its parent's).
bool IsKind(void* o, const wchar_t* cls);
// The index of the first class of `classes` (null-terminated) that `o` is of, or -1.
int KindIndex(void* o, const wchar_t* const* classes);
// A property of `o` by name, as a pointer into it; null when the class has none.
int32_t* IntAt(void* o, const wchar_t* name);
float* FloatAt(void* o, const wchar_t* name);
uint8_t* ByteAt(void* o, const wchar_t* name);
// A bool property by name, through its byte and mask (a Blueprint's bools may share a byte): read, and written; HasBool is
// whether the class has it.
bool GetBool(void* o, const wchar_t* name);
void SetBool(void* o, const wchar_t* name, bool v);
bool HasBool(void* o, const wchar_t* name);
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
// A sound asset by name, played at `o`, or for this machine's own player alone (2D) at a volume and a pitch.
void PlayAt(void* o, const wchar_t* sound);
void Play2D(void* ctx, const wchar_t* sound, float volume, float pitch);
// A watched call's parameter: its `action` byte (0 when it has none), an object parameter by name.
uint8_t ActionOf(const ue_wrap::script_gate::Call& c);
void* ObjectParam(const ue_wrap::script_gate::Call& c, const wchar_t* name);
// The gamemode's own spawn of a prop row at `at`, as the spawn menu makes one: the host's, so it reaches every player.
void* SpawnRow(const wchar_t* row, const ue_wrap::FVector& at);
// The sender's body on the host, or null.
void* BodyOf(uint8_t slot);

// HOST: a ported family's verb runs for a client now (its applyHostRun): the game's body it calls is the host's own run, which
// another family's watch on the same prop lets through (the verb's reservation is the asker's, not another's).
struct HostRunScope {
    HostRunScope();
    ~HostRunScope();
    bool outer;
};
bool InHostRun();

// ---- the session ----

coop::net::Session* Linked();   // the session while its link is up, either role
bool IsHost();
bool IsClient();

// ---- a family's ask ----

// CLIENT: `op` of `target`, a shared element of `type`, asked of `family`'s host with `arg` (at most 27 bytes) after the op byte.
// False when the target is no shared element (a copy of this client's own) or the ask was not sent.
bool Ask(void* target, coop::element::ElementType type, coop::net::PropActFamily family, uint8_t op, const void* arg = nullptr,
         size_t argLen = 0);
// The verb's bytes from `from` on are all zero.
bool ZeroFrom(const coop::prop_act_families::Verb& v, size_t from);
// CLIENT: a HostRun family's answer to an ask of the ported families' (its Family::onReply); an ask is counted by dev::NoteAsked.
void OnReply(uint32_t eid, const coop::prop_act_families::Verb& verb, bool granted);

// ---- the six-byte state ----

struct Kv {
    uint8_t kind = 0;    // the prop's place in its family's class list
    uint8_t flags = 0;
    int32_t value = 0;
};
inline constexpr uint8_t kKvLen = 6;
void Pack(const Kv& kv, uint8_t* buf, uint8_t& len);
bool Unpack(const uint8_t* buf, uint8_t len, Kv& kv);   // false for any length but kKvLen
// The change a family tells: the kind and the flags, and the value too unless `flagsOnly` (a fuel or a count that moves too
// often to tell each move rides along with the next change of its flags).
uint64_t Signature(const uint8_t* buf, uint8_t len, bool flagsOnly);

}  // namespace coop::prop_act_kit
