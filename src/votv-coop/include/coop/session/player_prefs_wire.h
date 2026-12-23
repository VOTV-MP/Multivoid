// coop/session/player_prefs_wire.h -- the exact receive check of the player-choice packets (SkinChange, NameplateChange,
// NickColorChange), of the prefs flags byte the Join and the roster row carry, and of the roster row's tail. Pure: bytes
// in, a reason out, no engine and no session, so the handlers and the boot selftest read the same rules.
//
// CONTRIBUTING rule 4: a packet is checked before it is read -- the exact payload size, the sender's slot field and every
// field with a limited range. Each check returns a short static reason, or nullptr when the bytes are good. Whether the
// slot field names the SENDER is the host handler's guard, not a byte rule; this checks that it names a slot at all.

#pragma once

#include "coop/player/slot_count.h"

#include <cstddef>
#include <cstdint>

namespace coop::player_prefs_wire {

// The prefs flags byte after the skin field of the Join and the roster row: the bit layout is the wire contract,
// extended with new bits, never re-ordered. Bit 1 rides the Join alone (the sender keeps its name out of the server list;
// set means HIDE, so a client from before the bit reads as showing its name). Bit 2 rides the row alone: the host
// muted this player, which only the host may say.
inline constexpr uint8_t kPrefNameplateVisible = 0x01;
inline constexpr uint8_t kPrefHideName = 0x02;
inline constexpr uint8_t kRowMuted = 0x04;
inline constexpr uint8_t kJoinPrefsBits = kPrefNameplateVisible | kPrefHideName;
inline constexpr uint8_t kRowPrefsBits = kPrefNameplateVisible | kRowMuted;

// A skin name's wire cap: the builders cap at it, the check refuses past it.
inline constexpr size_t kMaxSkinNameBytes = 48;

inline constexpr size_t kNameplateBytes = 2;   // [u8 slot][u8 visible]
inline constexpr size_t kNickColorBytes = 5;   // [u8 slot][u8 has][u8 r][u8 g][u8 b]

// Exact is the rule. Legacy is the old tolerance, kept for the drill's red arm alone (dev.prefs_check_legacy): a size
// at or above the minimum, any nonzero flag, no prefs-bit check. The roster row's tail has no Legacy: its reader walks
// the tail unchecked, so the row is always checked exactly.
enum class Mode : uint8_t { Exact, Legacy };

// NameplateChange: exactly two bytes, a slot below kMaxPeers, a flag of 0 or 1.
// Reasons: "size", "slot", "flag".
const char* CheckNameplate(const uint8_t* p, size_t n, Mode mode = Mode::Exact);

// NickColorChange: exactly five bytes, a slot below kMaxPeers, a `has` flag of 0 or 1.
// Reasons: "size", "slot", "flag".
const char* CheckNickColor(const uint8_t* p, size_t n, Mode mode = Mode::Exact);

// SkinChange's frame: at least two bytes, a slot below kMaxPeers, a name length of at most kMaxSkinNameBytes, and the
// payload exactly 2 + that length. The name itself is then the skin registry's to validate.
// Reasons: "size", "slot", "name length".
const char* CheckSkin(const uint8_t* p, size_t n, Mode mode = Mode::Exact);

// The Join's prefs flags byte: no bit past kJoinPrefsBits. Reason: "unknown bits".
const char* CheckJoinPrefsByte(uint8_t b, Mode mode = Mode::Exact);

// A roster row's prefs flags byte: no bit past kRowPrefsBits, always exact. Reason: "unknown bits".
const char* CheckRowPrefsByte(uint8_t b);

// The colour field's `has` byte, in the Join and the roster row (kind 88 checks its own through CheckNickColor): 0 or 1.
// Reason: "flag".
const char* CheckColorHas(uint8_t b, Mode mode = Mode::Exact);

// A roster row's tail from its nick field on: [u8 nicklen][nick][u8 skinlen][skin][u8 prefs][u8 has][r][g][b], and nothing
// after it. The row is a fixed layout its one builder always writes in full, so a short, a long or a lying length is
// refused whole, before any field is applied, and so is a prefs byte with an unknown bit or a `has` over 1.
// Reasons: "size", "unknown bits", "flag".
const char* CheckRosterTail(const uint8_t* p, size_t n);

// The boot selftest over the checks above (once per process, pinned inputs): logs `player_prefs_wire selftest: N/N PASS`
// or the first failing case. Returns the verdict.
bool RunSelftest();

}  // namespace coop::player_prefs_wire
