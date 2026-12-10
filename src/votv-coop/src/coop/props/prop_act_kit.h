// coop/props/prop_act_kit.h -- IMPLEMENTATION-PRIVATE (src tree, not include/): what the families ported from Ghezra/Multivoid's prop
// verb lane share (prop_act_curio and its kin): a property by name as a pointer into a
// prop, a component, a watched call's action and object parameter, the session's role, a family's ask, and the six bytes their states are (the
// prop's place in its family's class list, a byte of flags and an int32 value; the kitchen's adds a float after them, ten bytes,
// and packs those itself). A property's offset and a prop's place in a class
// list are asked of the class once and kept per class object (the names are string literals: a pointer stands for its text).
// Game thread.

#pragma once

#include "coop/net/protocol.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_port_dev.h"   // the counts the drill reads

#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"

#include <cstddef>
#include <cstdint>
#include <string>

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
// A string property by name, or empty.
std::wstring StringAt(void* o, const wchar_t* name);
// A string property by name written (the engine-owned buffer is minted, the replaced one freed); false when the class has none.
bool SetString(void* o, const wchar_t* name, const std::wstring& s);
// Whether a sphere of radius `reach` at `point` overlaps the character `body`'s capsule, which the game's own overlap test
// (SphereOverlapActors) asks of a pawn: the capsule's axis widened by its radius. False for a body with no capsule read.
bool CapsuleNear(void* body, const ue_wrap::FVector& point, float reach);
// The prop's row name (prop_C::name) is `want`.
bool PropNameIs(void* o, const wchar_t* want);
// A component property of `o`, live, or null; whether it is visible; its visibility set.
void* Comp(void* o, const wchar_t* name);
bool CompVisible(void* o, const wchar_t* name);
void SetVisible(void* o, const wchar_t* name, bool v);
// A sound asset by name (found once, a miss too), played at `o`, or for this machine's own player alone (2D) at a volume and a pitch.
void PlayAt(void* o, const wchar_t* sound);
void Play2D(void* ctx, const wchar_t* sound, float volume, float pitch);
// A watched call's `action` byte (0 when it has none).
uint8_t ActionOf(const ue_wrap::script_gate::Call& c);
// A watched call's object parameter by name, or null.
void* ObjectParam(const ue_wrap::script_gate::Call& c, const wchar_t* name);
// The gamemode's own spawn of a prop row at `at`, as the spawn menu makes one: the host's, so it reaches every player.
void* SpawnRow(const wchar_t* row, const ue_wrap::FVector& at);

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
